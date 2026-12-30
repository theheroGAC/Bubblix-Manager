#include "bubble_manager.hpp"
#include "game_parser.hpp"
#include "i18n.hpp"
#include "image_utils.hpp"
#include "sfo_writer.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <psp2/appmgr.h>
#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/promoterutil.h>
#include <psp2/sysmodule.h>

namespace {

const char *const kStageDir = "ux0:data/Bubblix/tmp_pkg";
const char *const kBubblesDir = "ux0:data/Bubblix/bubbles";
const char *const kAssetsDir = "ux0:data/Bubblix/assets";
const char *const kHdCacheDir = "ux0:data/Bubblix/hd_cache";
const char *const kBackupDir = "ux0:data/Bubblix/backup";

struct Sha1Ctx {
    uint8_t data[64];
    uint32_t datalen;
    uint64_t bitlen;
    uint32_t state[5];
    uint32_t k[4];
};

inline uint32_t rotl32(uint32_t v, int bits) {
    return (v << bits) | (v >> (32 - bits));
}

void sha1Transform(Sha1Ctx *ctx, const uint8_t data[64]) {
    uint32_t m[80];
    for (int i = 0, j = 0; i < 16; i++, j += 4) {
        m[i] = (static_cast<uint32_t>(data[j]) << 24) |
               (static_cast<uint32_t>(data[j + 1]) << 16) |
               (static_cast<uint32_t>(data[j + 2]) << 8) |
               static_cast<uint32_t>(data[j + 3]);
    }
    for (int i = 16; i < 80; i++) {
        uint32_t x = m[i - 3] ^ m[i - 8] ^ m[i - 14] ^ m[i - 16];
        m[i] = rotl32(x, 1);
    }

    uint32_t a = ctx->state[0];
    uint32_t b = ctx->state[1];
    uint32_t c = ctx->state[2];
    uint32_t d = ctx->state[3];
    uint32_t e = ctx->state[4];

    for (int i = 0; i < 80; i++) {
        uint32_t f = 0;
        uint32_t kv = 0;
        if (i < 20) {
            f = (b & c) ^ ((~b) & d);
            kv = ctx->k[0];
        } else if (i < 40) {
            f = b ^ c ^ d;
            kv = ctx->k[1];
        } else if (i < 60) {
            f = (b & c) ^ (b & d) ^ (c & d);
            kv = ctx->k[2];
        } else {
            f = b ^ c ^ d;
            kv = ctx->k[3];
        }
        uint32_t t = rotl32(a, 5) + f + e + kv + m[i];
        e = d;
        d = c;
        c = rotl32(b, 30);
        b = a;
        a = t;
    }

    ctx->state[0] += a;
    ctx->state[1] += b;
    ctx->state[2] += c;
    ctx->state[3] += d;
    ctx->state[4] += e;
}

void sha1Init(Sha1Ctx *ctx) {
    ctx->datalen = 0;
    ctx->bitlen = 0;
    ctx->state[0] = 0x67452301U;
    ctx->state[1] = 0xEFCDAB89U;
    ctx->state[2] = 0x98BADCFEU;
    ctx->state[3] = 0x10325476U;
    ctx->state[4] = 0xC3D2E1F0U;
    ctx->k[0] = 0x5A827999U;
    ctx->k[1] = 0x6ED9EBA1U;
    ctx->k[2] = 0x8F1BBCDCU;
    ctx->k[3] = 0xCA62C1D6U;
}

void sha1Update(Sha1Ctx *ctx, const uint8_t *data, size_t len) {
    for (size_t i = 0; i < len; i++) {
        ctx->data[ctx->datalen++] = data[i];
        if (ctx->datalen == 64) {
            sha1Transform(ctx, ctx->data);
            ctx->bitlen += 512ULL;
            ctx->datalen = 0;
        }
    }
}

void sha1Final(Sha1Ctx *ctx, uint8_t hash[20]) {
    uint32_t i = ctx->datalen;
    if (ctx->datalen < 56) {
        ctx->data[i++] = 0x80;
        while (i < 56) ctx->data[i++] = 0x00;
    } else {
        ctx->data[i++] = 0x80;
        while (i < 64) ctx->data[i++] = 0x00;
        sha1Transform(ctx, ctx->data);
        std::memset(ctx->data, 0, 56);
    }
    ctx->bitlen += static_cast<uint64_t>(ctx->datalen) * 8ULL;
    ctx->data[63] = static_cast<uint8_t>(ctx->bitlen);
    ctx->data[62] = static_cast<uint8_t>(ctx->bitlen >> 8);
    ctx->data[61] = static_cast<uint8_t>(ctx->bitlen >> 16);
    ctx->data[60] = static_cast<uint8_t>(ctx->bitlen >> 24);
    ctx->data[59] = static_cast<uint8_t>(ctx->bitlen >> 32);
    ctx->data[58] = static_cast<uint8_t>(ctx->bitlen >> 40);
    ctx->data[57] = static_cast<uint8_t>(ctx->bitlen >> 48);
    ctx->data[56] = static_cast<uint8_t>(ctx->bitlen >> 56);
    sha1Transform(ctx, ctx->data);

    for (uint32_t j = 0; j < 4; j++) {
        hash[j] = static_cast<uint8_t>((ctx->state[0] >> (24 - j * 8)) & 0xFFU);
        hash[j + 4] = static_cast<uint8_t>((ctx->state[1] >> (24 - j * 8)) & 0xFFU);
        hash[j + 8] = static_cast<uint8_t>((ctx->state[2] >> (24 - j * 8)) & 0xFFU);
        hash[j + 12] = static_cast<uint8_t>((ctx->state[3] >> (24 - j * 8)) & 0xFFU);
        hash[j + 16] = static_cast<uint8_t>((ctx->state[4] >> (24 - j * 8)) & 0xFFU);
    }
}

void fpkgHmac(const uint8_t *data, size_t len, uint8_t hmac[16]) {
    Sha1Ctx ctx;
    uint8_t digest[20];
    uint8_t buf[64];

    sha1Init(&ctx);
    sha1Update(&ctx, data, len);
    sha1Final(&ctx, digest);

    std::memset(buf, 0, sizeof(buf));
    std::memcpy(&buf[0], &digest[4], 8);
    std::memcpy(&buf[8], &digest[4], 8);
    std::memcpy(&buf[16], &digest[12], 4);
    buf[20] = digest[16];
    buf[21] = digest[1];
    buf[22] = digest[2];
    buf[23] = digest[3];
    std::memcpy(&buf[24], &buf[16], 8);

    sha1Init(&ctx);
    sha1Update(&ctx, buf, sizeof(buf));
    sha1Final(&ctx, digest);
    std::memcpy(hmac, digest, 16);
}

uint32_t readBe32(const uint8_t *p) {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}

const uint8_t kHeadBinTemplate[1072] = {
    0x7f, 0x50, 0x4b, 0x47, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x02, 0x80, 0x00, 0x00, 0x00, 0x0b,
    0x00, 0x00, 0x01, 0x90, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x90, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0a, 0x90, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x10,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xa6, 0x89, 0x94, 0x38, 0x19, 0xf2, 0xdd, 0x05, 0x87, 0x94, 0xb0, 0xb6, 0x7f, 0xc9, 0x30, 0x76,
    0xdc, 0x2f, 0x22, 0xf2, 0x25, 0x40, 0xc6, 0xdf, 0x94, 0xcb, 0xb7, 0x78, 0xf8, 0xa2, 0x54, 0x95,
    0x8c, 0xe6, 0xfd, 0x74, 0x81, 0x0c, 0xf7, 0x9d, 0x47, 0xb2, 0x86, 0x60, 0x3c, 0x2e, 0x00, 0xbb,
    0xa2, 0x07, 0x59, 0x51, 0xe7, 0x95, 0xa4, 0xed, 0x83, 0x50, 0x35, 0xbc, 0x65, 0x63, 0xfe, 0x70,
    0x8b, 0xab, 0x0c, 0x49, 0x73, 0x9d, 0xa3, 0xc9, 0x1f, 0x74, 0x48, 0x22, 0x70, 0x93, 0xfc, 0xe9,
    0x40, 0xca, 0x74, 0x97, 0xba, 0xf1, 0xde, 0x1c, 0xaa, 0x67, 0xb7, 0x41, 0x78, 0xd7, 0x15, 0x68,
    0x7f, 0x65, 0x78, 0x74, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x40, 0x00, 0x00, 0x01, 0x80,
    0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x04, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0d, 0xe0,
    0x00, 0x00, 0x00, 0x00, 0xc0, 0x00, 0x00, 0x02, 0x00, 0x00, 0x04, 0x20, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0x0a, 0xa2, 0xcb, 0x21, 0x8b, 0x37, 0x06, 0x2d, 0x3e, 0x05, 0xfa, 0x11, 0x72, 0x72, 0x88, 0x85,
    0xc9, 0x7b, 0x03, 0x99, 0xa0, 0x70, 0x9c, 0xf8, 0xcf, 0x9d, 0x41, 0x01, 0xd6, 0x17, 0x9f, 0xd3,
    0x57, 0x79, 0x67, 0xf9, 0xb6, 0xf8, 0x56, 0x3d, 0xca, 0xfc, 0xa1, 0x98, 0xe2, 0xc7, 0xcf, 0xd6,
    0x2e, 0x1b, 0xd6, 0x1b, 0xbe, 0x6f, 0xc1, 0x92, 0xbe, 0xe0, 0xb3, 0xc2, 0xe5, 0x65, 0x5a, 0x45,
    0xd9, 0x88, 0xb4, 0x97, 0x5e, 0x16, 0x31, 0x3d, 0xa2, 0x3e, 0x16, 0xae, 0xd4, 0xb7, 0xd5, 0x36,
    0xe3, 0xac, 0x80, 0x8f, 0x18, 0xfe, 0xad, 0x1a, 0x85, 0x20, 0xce, 0xee, 0xda, 0x5d, 0xb7, 0x95,
    0x46, 0x34, 0xcc, 0x49, 0x52, 0x09, 0xf6, 0xeb, 0xa5, 0x0a, 0xe5, 0x7c, 0xb5, 0x7f, 0xaf, 0x6f,
    0x4c, 0x06, 0x8c, 0xe4, 0xd8, 0x5a, 0x03, 0xaf, 0x92, 0x4e, 0x95, 0x5b, 0xbc, 0xe0, 0xc2, 0xac,
    0xff, 0x12, 0x95, 0x31, 0x92, 0xad, 0x06, 0xe8, 0x17, 0x2c, 0xb1, 0xdc, 0x36, 0xa4, 0xc3, 0x9b,
    0xe2, 0x3e, 0x2b, 0xec, 0x65, 0x53, 0xeb, 0x58, 0x84, 0x49, 0x09, 0x0b, 0xf4, 0xc6, 0xb4, 0x02,
    0x70, 0xf3, 0x64, 0x58, 0x75, 0x14, 0x00, 0xf8, 0x68, 0x88, 0x46, 0x7e, 0x5c, 0xbc, 0xbe, 0x8b,
    0x5f, 0xac, 0xe0, 0xe4, 0xa6, 0xf5, 0x77, 0xdd, 0xd9, 0xe5, 0xaf, 0x05, 0xf0, 0x5d, 0xae, 0x22,
    0x7f, 0xb4, 0xd1, 0x1c, 0x7f, 0xcc, 0x3e, 0x98, 0x55, 0xb9, 0x69, 0xd2, 0xd2, 0x10, 0x55, 0x45,
    0x4b, 0x3c, 0x95, 0x70, 0xb7, 0xc3, 0xdb, 0xfe, 0x23, 0xaf, 0xcd, 0x27, 0xa2, 0xd3, 0xac, 0x8c,
    0x11, 0x09, 0xbf, 0xf6, 0xb2, 0x01, 0x62, 0x09, 0xc1, 0xda, 0xfd, 0xa7, 0x47, 0xa9, 0x48, 0xf4,
    0x46, 0x26, 0x06, 0xf2, 0x76, 0x4d, 0xfe, 0x6f, 0x3f, 0x10, 0xb0, 0x1c, 0x1a, 0xde, 0x73, 0x8b,
    0x14, 0x73, 0x3c, 0x39, 0xb6, 0xc6, 0x1b, 0xa1, 0x65, 0x99, 0xb8, 0x33, 0xac, 0xb8, 0x16, 0xb4,
    0xe6, 0xa5, 0xec, 0x02, 0x0b, 0x5b, 0x70, 0x23, 0xeb, 0x24, 0x1a, 0xf7, 0x8c, 0xda, 0x55, 0x96,
    0xdd, 0x4b, 0x1c, 0x85, 0x83, 0x49, 0x01, 0xb2, 0x39, 0xbc, 0x31, 0x3b, 0xe8, 0xf1, 0x5a, 0x49,
    0xcc, 0xcf, 0x0f, 0x85, 0x5f, 0x54, 0x79, 0xe8, 0x31, 0x8d, 0x57, 0x1b, 0xb1, 0xc2, 0x93, 0x87,
    0xe2, 0xe6, 0x56, 0xcf, 0x92, 0x51, 0xfc, 0x49, 0x94, 0xcd, 0xb5, 0x04, 0x1b, 0x04, 0x47, 0xf7,
    0xb4, 0xd2, 0x67, 0x31, 0x54, 0xf0, 0xad, 0x3a, 0xd4, 0x25, 0x8c, 0xed, 0xe9, 0x9b, 0x12, 0xfc,
    0x47, 0x1c, 0xfc, 0x6e, 0x81, 0x29, 0x8b, 0x39, 0xab, 0xbb, 0xf0, 0x35, 0x00, 0x87, 0x88, 0x87,
    0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x02,
    0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x15, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x04,
    0x00, 0x00, 0x00, 0x0e, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x01, 0x90, 0x00, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00, 0x04, 0x19, 0x67, 0x01, 0x00,
    0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x09, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x24, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x0d, 0x00, 0x00, 0x00, 0x28, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xb0,
    0x1a, 0x92, 0x07, 0x04, 0x61, 0x0c, 0x9d, 0x14, 0x55, 0x8e, 0x17, 0x74, 0xb6, 0x44, 0xd2, 0x5c,
    0x93, 0xf3, 0xc1, 0x58, 0x0f, 0x91, 0x22, 0x2f, 0xfd, 0xb4, 0x42, 0xaa, 0x64, 0xfc, 0x8a, 0xd0,
    0x00, 0x00, 0x00, 0x0f, 0x00, 0x00, 0x00, 0x48, 0x00, 0x00, 0x05, 0x90, 0x00, 0x00, 0x03, 0x20,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x01, 0x01,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xbe, 0x9a, 0x07, 0x26, 0x1a, 0x91, 0xd6, 0x35, 0x93, 0xcd, 0x59, 0xf4, 0x13, 0x23, 0x34, 0x05,
    0x5b, 0xc4, 0xf5, 0xc3, 0x31, 0xf3, 0xf9, 0xf1, 0x7e, 0xdb, 0x7f, 0x53, 0x0f, 0x1a, 0x0a, 0x79,
    0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x38, 0x00, 0x00, 0x0a, 0x30, 0x00, 0x00, 0x00, 0x60,
    0xc2, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xc3, 0x2a, 0xa0, 0xf7, 0x3a, 0x41, 0x84, 0x7c, 0xb8, 0x66, 0x43, 0x7b, 0xca, 0xcd, 0x68, 0x5e,
    0x44, 0xab, 0xd9, 0x85, 0xc9, 0x6b, 0xad, 0x33, 0xa9, 0xbc, 0x88, 0xc6, 0x75, 0xc5, 0x23, 0x9e,
    0x00, 0x00, 0x00, 0x11, 0x00, 0x00, 0x00, 0x28, 0x01, 0x72, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x7a, 0xfe, 0xf5, 0x79, 0x30, 0xaf, 0x76, 0xe0, 0x46, 0xfc, 0x75, 0xdf, 0x08, 0x4e, 0xb8, 0x45,
    0x3d, 0x4f, 0xcb, 0xf4, 0x3d, 0x9b, 0xfa, 0x5f, 0x61, 0x99, 0x6a, 0xde, 0x9c, 0x2e, 0x1a, 0x9c,
    0x19, 0x15, 0x10, 0x1d, 0x71, 0xe6, 0xc0, 0x5a, 0x84, 0x3d, 0x20, 0xe8, 0xae, 0x1e, 0x1c, 0x71,
    0x94, 0xee, 0xbc, 0x73, 0x4d, 0x2c, 0x46, 0xbf, 0x3c, 0xf3, 0x5b, 0x30, 0x3a, 0xc3, 0x18, 0x20,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff
};

void mkdirRecursive(const std::string &path) {
    std::string cur;
    for (size_t i = 0; i < path.size(); i++) {
        cur.push_back(path[i]);
        if (path[i] == '/' || i + 1 == path.size()) {
            if (!cur.empty() && cur.back() != ':') {
                sceIoMkdir(cur.c_str(), 0777);
            }
        }
    }
}

void removeDirRecursive(const std::string &dir) {
    SceUID dfd = sceIoDopen(dir.c_str());
    if (dfd < 0) return;
    SceIoDirent ent;
    std::memset(&ent, 0, sizeof(ent));
    while (sceIoDread(dfd, &ent) > 0) {
        if (ent.d_name[0] == '.' && (ent.d_name[1] == '\0' || (ent.d_name[1] == '.' && ent.d_name[2] == '\0'))) {
            std::memset(&ent, 0, sizeof(ent));
            continue;
        }
        std::string full = dir + "/" + ent.d_name;
        if (SCE_S_ISDIR(ent.d_stat.st_mode)) {
            removeDirRecursive(full);
        } else {
            sceIoRemove(full.c_str());
        }
        std::memset(&ent, 0, sizeof(ent));
    }
    sceIoDclose(dfd);
    sceIoRmdir(dir.c_str());
}

bool copyFile(const std::string &src, const std::string &dst) {
    std::vector<uint8_t> data;
    if (!ImageUtils::readFileBytes(src, data)) return false;
    return ImageUtils::writeFileBytes(dst, data.data(), data.size());
}

void copyDirRecursive(const std::string &src, const std::string &dst) {
    mkdirRecursive(dst);
    SceUID dfd = sceIoDopen(src.c_str());
    if (dfd < 0) return;
    SceIoDirent ent;
    std::memset(&ent, 0, sizeof(ent));
    while (sceIoDread(dfd, &ent) > 0) {
        if (ent.d_name[0] == '.' && (ent.d_name[1] == '\0' || (ent.d_name[1] == '.' && ent.d_name[2] == '\0'))) {
            std::memset(&ent, 0, sizeof(ent));
            continue;
        }
        std::string s_path = src + "/" + ent.d_name;
        std::string d_path = dst + "/" + ent.d_name;
        if (SCE_S_ISDIR(ent.d_stat.st_mode)) {
            copyDirRecursive(s_path, d_path);
        } else {
            copyFile(s_path, d_path);
        }
        std::memset(&ent, 0, sizeof(ent));
    }
    sceIoDclose(dfd);
}

bool fileExists(const std::string &path) {
    SceIoStat st;
    return sceIoGetstat(path.c_str(), &st) >= 0;
}

const char *templateStyleName(int style) {
    switch (style) {
        case 1: return "a2";
        case 2: return "a3";
        case 3: return "a4";
        case 4: return "a5";
        case 5: return "psmobile";
        case 6: return "pspemu";
        case 7: return "ps1emu";
        default: return "a1";
    }
}

std::string normalizeBootPath(const std::string &path) {
    size_t col = path.find(':');
    if (col == std::string::npos) return path;
    std::string out = path.substr(0, col + 1);
    size_t rest = col + 1;
    while (rest < path.size() && (path[rest] == '/' || path[rest] == '\\')) rest++;
    out += path.substr(rest);
    return out;
}

uint8_t resolveMsLocationCode(const std::string &path) {
    if (strncasecmp(path.c_str(), "ur0:", 4) == 0) return 1;
    if (strncasecmp(path.c_str(), "imc0:", 5) == 0) return 2;
    if (strncasecmp(path.c_str(), "xmc0:", 5) == 0) return 3;
    if (strncasecmp(path.c_str(), "uma0:", 5) == 0) return 4;
    return 0;
}

bool isAdrenalineV8Active() {
    SceIoStat st;
    if (sceIoGetstat("ux0:data/PSPEMUCFW/adrenaline.bin", &st) >= 0) return true;
    std::vector<uint8_t> ubytes;
    if (ImageUtils::readFileBytes("ux0:app/PSPEMUCFW/sce_module/adrenaline_user.suprx", ubytes)) {
        if (ubytes.size() >= 290000) return true;
    }
    return false;
}

bool isV8MagicBytes(const std::vector<uint8_t> &b) {
    static const uint8_t kV8Magic[8] = {0x43, 0x39, 0x48, 0x31, 0x0B, 0x86, 0x51, 0x84};
    return b.size() == 36U && std::memcmp(b.data(), kV8Magic, 8) == 0;
}

void buildDefaultV8Config(std::vector<uint8_t> &out) {
    static const uint8_t kV8Magic[8] = {0x43, 0x39, 0x48, 0x31, 0x0B, 0x86, 0x51, 0x84};
    out.assign(36U, 0);
    std::memcpy(out.data(), kV8Magic, 8);
    float s2 = 2.0f;
    float s1 = 1.0f;
    std::memcpy(out.data() + 0x10, &s2, 4);
    std::memcpy(out.data() + 0x14, &s2, 4);
    std::memcpy(out.data() + 0x18, &s1, 4);
    std::memcpy(out.data() + 0x1C, &s1, 4);
}

std::string buildTemplateXml(int style, const std::string &title) {
    std::string esc;
    for (char c : title) {
        if (c == '&') esc += "&amp;";
        else if (c == '<') esc += "&lt;";
        else if (c == '>') esc += "&gt;";
        else if (c == '"') esc += "&quot;";
        else esc.push_back(c);
    }
    std::string xml = "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n";
    xml += "<livearea style=\"";
    xml += templateStyleName(style);
    xml += "\" format-ver=\"01.00\" content-rev=\"1\">\n";
    xml += "  <livearea-background>\n";
    xml += "    <image>bg.png</image>\n";
    xml += "  </livearea-background>\n";
    xml += "  <gate>\n";
    xml += "    <startup-image>startup.png</startup-image>\n";
    xml += "  </gate>\n";
    if (style == 5) {
        xml += "  <frame id=\"frame1\">\n";
        xml += "    <liveitem>\n";
        xml += "      <text valign=\"top\" align=\"left\" text-align=\"left\" text-valign=\"top\" ellipsis=\"on\">\n";
        xml += "        <str size=\"22\" bold=\"on\" shadow=\"on\">" + esc + "</str>\n";
        xml += "      </text>\n";
        xml += "    </liveitem>\n";
        xml += "  </frame>\n";
    }
    xml += "</livearea>\n";
    return xml;
}

std::string trimLine(const std::string &s) {
    size_t b = 0;
    while (b < s.size() && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) b++;
    size_t e = s.size();
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) e--;
    return s.substr(b, e - b);
}

bool endsWithCi(const std::string &s, const char *suffix) {
    size_t sl = std::strlen(suffix);
    if (s.size() < sl) return false;
    return strncasecmp(s.c_str() + s.size() - sl, suffix, sl) == 0;
}

}

BubbleManager::BubbleManager() {
    mutex_ = sceKernelCreateMutex("bubblix_bm_mtx", 0, 0, nullptr);
}

BubbleManager::~BubbleManager() {
    if (thread_ >= 0) {
        sceKernelWaitThreadEnd(thread_, nullptr, nullptr);
        sceKernelDeleteThread(thread_);
        thread_ = -1;
    }
    shutdownPromoter();
    if (mutex_ >= 0) {
        sceKernelDeleteMutex(mutex_);
        mutex_ = -1;
    }
}

void BubbleManager::setLastError(const char *stage, int code) {
    char buf[64];
    if (code != 0) {
        std::snprintf(buf, sizeof(buf), "%s:0x%08X", stage, static_cast<unsigned int>(code));
    } else {
        std::snprintf(buf, sizeof(buf), "%s", stage);
    }
    last_error_ = buf;
}

bool BubbleManager::initPromoter() {
    if (promoter_inited_) return true;

    if (!paf_loaded_) {
        static uint32_t paf_argp[] = {0x180000U, 0xFFFFFFFFU, 0xFFFFFFFFU, 1U, 0xFFFFFFFFU, 0xFFFFFFFFU};
        int paf_res = -1;
        SceSysmoduleOpt paf_opt{};
        paf_opt.flags = static_cast<int>(sizeof(paf_opt));
        paf_opt.result = &paf_res;
        paf_opt.unused[0] = -1;
        paf_opt.unused[1] = -1;
        int rc_paf = sceSysmoduleLoadModuleInternalWithArg(SCE_SYSMODULE_INTERNAL_PAF, sizeof(paf_argp), paf_argp, &paf_opt);
        if (rc_paf < 0 && rc_paf != static_cast<int>(SCE_SYSMODULE_LOADED)) {
            setLastError("PAF", rc_paf);
            return false;
        }
        paf_loaded_ = true;
    }

    if (!promoter_loaded_) {
        int rc_mod = sceSysmoduleLoadModuleInternal(SCE_SYSMODULE_INTERNAL_PROMOTER_UTIL);
        if (rc_mod < 0 && rc_mod != static_cast<int>(SCE_SYSMODULE_LOADED)) {
            setLastError("MOD", rc_mod);
            return false;
        }
        promoter_loaded_ = true;
    }

    int rc = scePromoterUtilityInit();
    if (rc < 0) {
        setLastError("INIT", rc);
        return false;
    }
    promoter_inited_ = true;
    return true;
}

void BubbleManager::shutdownPromoter() {
    if (promoter_inited_) {
        scePromoterUtilityExit();
        promoter_inited_ = false;
    }
    if (promoter_loaded_) {
        sceSysmoduleUnloadModuleInternal(SCE_SYSMODULE_INTERNAL_PROMOTER_UTIL);
        promoter_loaded_ = false;
    }
    if (paf_loaded_) {
        SceSysmoduleOpt opt{};
        sceSysmoduleUnloadModuleInternalWithArg(SCE_SYSMODULE_INTERNAL_PAF, 0, nullptr, &opt);
        paf_loaded_ = false;
    }
}

bool BubbleManager::writeBootBinFile(const std::string &path, const BubbleConfig &cfg) {
    uint8_t buf[0x140];
    std::memset(buf, 0, sizeof(buf));

    auto writeU32 = [&](size_t off, uint32_t v) {
        buf[off + 0] = static_cast<uint8_t>(v & 0xFFU);
        buf[off + 1] = static_cast<uint8_t>((v >> 8) & 0xFFU);
        buf[off + 2] = static_cast<uint8_t>((v >> 16) & 0xFFU);
        buf[off + 3] = static_cast<uint8_t>((v >> 24) & 0xFFU);
    };

    uint32_t drv = 0U;
    if (cfg.game_type != GameType::PS1_PBP) {
        if (cfg.umd_driver == 2) drv = 1U;
        else if (cfg.umd_driver == 3) drv = 2U;
    }

    uint32_t exec_mode = static_cast<uint32_t>(cfg.boot_mode);
    if (exec_mode > 2U) exec_mode = 0U;

    uint32_t load_state = 0U;
    if (cfg.auto_savestate) {
        int slot = cfg.savestate_slot;
        if (slot < 0 || slot > 9) slot = 0;
        load_state = static_cast<uint32_t>(slot + 1);
    }

    bool disable_plugins = (cfg.game_type == GameType::PS1_PBP) ? !cfg.plugins_pops : !cfg.plugins_game;
    uint32_t plugins_val = disable_plugins ? 2U : 0U;
    uint32_t psb = (cfg.psbutton_mode >= 0 && cfg.psbutton_mode <= 2) ? static_cast<uint32_t>(cfg.psbutton_mode) : 0U;
    uint32_t susp = cfg.suspend_threads ? 0U : 1U;
    uint32_t cpu = (cfg.cpu_speed >= 0 && cfg.cpu_speed <= 14) ? static_cast<uint32_t>(cfg.cpu_speed) : 0U;
    uint32_t nonpdrm = cfg.nonpdrm_plugin ? 1U : 0U;
    uint32_t himem = cfg.high_memory ? 1U : 0U;

    writeU32(0x00, 0x00424241U);
    writeU32(0x04, drv);
    writeU32(0x08, exec_mode);
    writeU32(0x0C, 1U);
    writeU32(0x10, load_state);
    writeU32(0x14, psb);
    writeU32(0x18, susp);
    writeU32(0x1C, cpu);
    writeU32(0x20, plugins_val);
    writeU32(0x24, nonpdrm);
    writeU32(0x28, himem);
    writeU32(0x2C, 0x31444242U);

    if (!cfg.game_path.empty()) {
        std::string norm = normalizeBootPath(cfg.game_path);
        size_t n = norm.size();
        if (n > 255U) n = 255U;
        std::memcpy(buf + 0x40, norm.data(), n);
    }

    return ImageUtils::writeFileBytes(path, buf, sizeof(buf));
}

bool BubbleManager::writeBubbleDataDirectory(const GameEntry &game, const BubbleConfig &cfg, const std::string &app_root_dir) {
    std::string data_dir = app_root_dir + "/data";
    mkdirRecursive(data_dir);

    if (!writeBootBinFile(data_dir + "/boot.bin", cfg)) {
        setLastError("BOOTB", 0);
        return false;
    }

    if (!fileExists(app_root_dir + "/menucolor.bin")) {
        copyFile("app0:assets/menucolor.bin", app_root_dir + "/menucolor.bin");
    }

    std::string dst_cfg = data_dir + "/config.bin";
    bool v8_mode = isAdrenalineV8Active();
    std::vector<uint8_t> cfg_bytes;
    bool have_existing = ImageUtils::readFileBytes(dst_cfg, cfg_bytes);
    bool valid_existing = have_existing && (v8_mode ? isV8MagicBytes(cfg_bytes) : (cfg_bytes.size() >= 60));
    if (!valid_existing) {
        cfg_bytes.clear();
        if (v8_mode) {
            std::vector<uint8_t> tmp;
            if (ImageUtils::readFileBytes("ux0:data/PSPEMUCFW/adrenaline.bin", tmp) && isV8MagicBytes(tmp)) {
                cfg_bytes = std::move(tmp);
            } else if (ImageUtils::readFileBytes("ux0:app/PSPEMUCFW/adrenaline.bin", tmp) && isV8MagicBytes(tmp)) {
                cfg_bytes = std::move(tmp);
            } else {
                buildDefaultV8Config(cfg_bytes);
            }
        } else {
            if (!ImageUtils::readFileBytes("ux0:app/PSPEMUCFW/adrenaline.bin", cfg_bytes) || cfg_bytes.size() < 60) {
                if (!ImageUtils::readFileBytes("app0:assets/adrenaline.bin", cfg_bytes) || cfg_bytes.size() < 60) {
                    cfg_bytes.assign(64, 0);
                    std::memcpy(cfg_bytes.data(), "C9H13NO3", 8);
                }
            }
        }
    }

    uint8_t ms_loc = resolveMsLocationCode(cfg.game_path);
    if (v8_mode && isV8MagicBytes(cfg_bytes)) {
        cfg_bytes[0x0B] = ms_loc;
        if (cfg.gfx_filter >= 0 && cfg.gfx_filter <= 5) {
            cfg_bytes[0x08] = static_cast<uint8_t>(cfg.gfx_filter);
        }
        if (cfg.smooth_gfx >= 0 && cfg.smooth_gfx <= 1) {
            cfg_bytes[0x09] = static_cast<uint8_t>(cfg.smooth_gfx == 0 ? 1 : 0);
        }
        if (cfg.skip_logo >= 0 && cfg.skip_logo <= 1) {
            cfg_bytes[0x0D] = static_cast<uint8_t>(cfg.skip_logo);
        }
        if (cfg.ps1_screen_mode >= 1 && cfg.ps1_screen_mode <= 3) {
            float sx = 1.0f;
            float sy = 1.0f;
            if (cfg.ps1_screen_mode == 1) { sx = 1.15f; sy = 1.15f; }
            else if (cfg.ps1_screen_mode == 2) { sx = 1.28f; sy = 1.28f; }
            else if (cfg.ps1_screen_mode == 3) { sx = 1.68f; sy = 1.28f; }
            std::memcpy(cfg_bytes.data() + 0x18, &sx, 4);
            std::memcpy(cfg_bytes.data() + 0x1C, &sy, 4);
        }
    } else if (cfg_bytes.size() >= 64) {
        uint32_t loc32 = ms_loc;
        std::memcpy(cfg_bytes.data() + 0x18, &loc32, 4);
        if (cfg.gfx_filter >= 0 && cfg.gfx_filter <= 5) {
            uint32_t gf = static_cast<uint32_t>(cfg.gfx_filter);
            std::memcpy(cfg_bytes.data() + 0x08, &gf, 4);
        }
        if (cfg.smooth_gfx >= 0 && cfg.smooth_gfx <= 1) {
            uint32_t ns = (cfg.smooth_gfx == 0) ? 1U : 0U;
            std::memcpy(cfg_bytes.data() + 0x0C, &ns, 4);
        }
        if (cfg.skip_logo >= 0 && cfg.skip_logo <= 1) {
            uint32_t sl = static_cast<uint32_t>(cfg.skip_logo);
            std::memcpy(cfg_bytes.data() + 0x24, &sl, 4);
        }
        if (cfg.ps1_screen_mode >= 1 && cfg.ps1_screen_mode <= 3) {
            float sx = 1.0f;
            float sy = 1.0f;
            if (cfg.ps1_screen_mode == 1) { sx = 1.15f; sy = 1.15f; }
            else if (cfg.ps1_screen_mode == 2) { sx = 1.28f; sy = 1.28f; }
            else if (cfg.ps1_screen_mode == 3) { sx = 1.68f; sy = 1.28f; }
            std::memcpy(cfg_bytes.data() + 0x34, &sx, 4);
            std::memcpy(cfg_bytes.data() + 0x38, &sy, 4);
        }
    }

    bool custom_cfg_opts = (cfg.gfx_filter >= 0 || cfg.smooth_gfx >= 0 || cfg.skip_logo >= 0 || cfg.ps1_screen_mode > 0);
    if (!valid_existing || custom_cfg_opts) {
        ImageUtils::writeFileBytes(dst_cfg, cfg_bytes.data(), cfg_bytes.size());
    }

    std::string dst_boot_png = data_dir + "/boot.png";
    if (cfg.custom_startdat) {
        std::string custom_logo = std::string(kAssetsDir) + "/" + cfg.title_id + "/bootlogo.png";
        if (!copyFile(custom_logo, dst_boot_png)) {
            std::string hd_dir = std::string(kHdCacheDir) + "/" + game.game_id;
            std::vector<uint8_t> raw;
            if (ImageUtils::readFileBytes(hd_dir + "/startup.png", raw) &&
                ImageUtils::convertAndSaveLiveAreaAsset(raw.data(), raw.size(), dst_boot_png, 480, 272, true)) {
            } else if (GameParser::extractAsset(game.path, game.type, AssetKind::PIC0, raw) &&
                       ImageUtils::convertAndSaveLiveAreaAsset(raw.data(), raw.size(), dst_boot_png, 480, 272, true)) {
            } else {
                copyFile("app0:assets/fallback_bootlogo.png", dst_boot_png);
            }
        }
    } else {
        sceIoRemove(dst_boot_png.c_str());
    }

    return true;
}

bool BubbleManager::writeBubbleConfigFile(const BubbleConfig &cfg) {
    mkdirRecursive(kBubblesDir);
    std::string content;
    content += "TITLE_ID=" + cfg.title_id + "\n";
    content += "GAME_ID=" + cfg.game_id + "\n";
    content += "TITLE=" + cfg.title + "\n";
    content += "PATH=" + cfg.game_path + "\n";
    content += "TYPE=" + std::to_string(static_cast<int>(cfg.game_type)) + "\n";
    content += "UMD_DRIVER=" + std::to_string(cfg.umd_driver) + "\n";
    content += "BOOT_MODE=" + std::to_string(cfg.boot_mode) + "\n";
    content += "PLUGINS_GAME=" + std::string(cfg.plugins_game ? "1" : "0") + "\n";
    content += "PLUGINS_POPS=" + std::string(cfg.plugins_pops ? "1" : "0") + "\n";
    content += "CUSTOM_STARTDAT=" + std::string(cfg.custom_startdat ? "1" : "0") + "\n";
    content += "AUTO_SAVESTATE=" + std::string(cfg.auto_savestate ? "1" : "0") + "\n";
    content += "SAVESTATE_SLOT=" + std::to_string(cfg.savestate_slot) + "\n";
    content += "TEMPLATE_STYLE=" + std::to_string(cfg.template_style) + "\n";
    content += "BG_COLOR=" + std::to_string(cfg.bg_color) + "\n";
    content += "PSBUTTON_MODE=" + std::to_string(cfg.psbutton_mode) + "\n";
    content += "SUSPEND_THREADS=" + std::string(cfg.suspend_threads ? "1" : "0") + "\n";
    content += "CPU_SPEED=" + std::to_string(cfg.cpu_speed) + "\n";
    content += "HIGH_MEMORY=" + std::string(cfg.high_memory ? "1" : "0") + "\n";
    content += "NONPDRM_PLUGIN=" + std::string(cfg.nonpdrm_plugin ? "1" : "0") + "\n";
    content += "ICON_FRAME=" + std::to_string(cfg.icon_frame) + "\n";
    content += "GFX_FILTER=" + std::to_string(cfg.gfx_filter) + "\n";
    content += "SMOOTH_GFX=" + std::to_string(cfg.smooth_gfx) + "\n";
    content += "PS1_SCREEN=" + std::to_string(cfg.ps1_screen_mode) + "\n";
    content += "SKIP_LOGO=" + std::to_string(cfg.skip_logo) + "\n";
    content += "CUSTOM_ICON=" + cfg.custom_icon_path + "\n";
    content += "CUSTOM_BG=" + cfg.custom_bg_path + "\n";
    content += "CUSTOM_STARTUP=" + cfg.custom_startup_path + "\n";

    std::string path = std::string(kBubblesDir) + "/" + cfg.title_id + ".cfg";
    return ImageUtils::writeFileBytes(path, content.data(), content.size());
}

bool BubbleManager::readBubbleConfigFile(const std::string &path, BubbleConfig &out_cfg) {
    std::vector<uint8_t> raw;
    if (!ImageUtils::readFileBytes(path, raw)) return false;
    std::string text(reinterpret_cast<const char *>(raw.data()), raw.size());
    size_t pos = 0;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos);
        if (nl == std::string::npos) nl = text.size();
        std::string line = trimLine(text.substr(pos, nl - pos));
        pos = nl + 1;
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = trimLine(line.substr(0, eq));
        std::string v = trimLine(line.substr(eq + 1));
        if (k == "TITLE_ID") out_cfg.title_id = v;
        else if (k == "GAME_ID") out_cfg.game_id = v;
        else if (k == "TITLE") out_cfg.title = v;
        else if (k == "PATH") out_cfg.game_path = v;
        else if (k == "TYPE") out_cfg.game_type = static_cast<GameType>(std::atoi(v.c_str()));
        else if (k == "UMD_DRIVER") out_cfg.umd_driver = std::atoi(v.c_str());
        else if (k == "BOOT_MODE") out_cfg.boot_mode = std::atoi(v.c_str());
        else if (k == "PLUGINS_GAME") out_cfg.plugins_game = (std::atoi(v.c_str()) != 0);
        else if (k == "PLUGINS_POPS") out_cfg.plugins_pops = (std::atoi(v.c_str()) != 0);
        else if (k == "CUSTOM_STARTDAT") out_cfg.custom_startdat = (std::atoi(v.c_str()) != 0);
        else if (k == "AUTO_SAVESTATE") out_cfg.auto_savestate = (std::atoi(v.c_str()) != 0);
        else if (k == "SAVESTATE_SLOT") out_cfg.savestate_slot = std::atoi(v.c_str());
        else if (k == "TEMPLATE_STYLE") out_cfg.template_style = std::atoi(v.c_str());
        else if (k == "BG_COLOR") out_cfg.bg_color = std::atoi(v.c_str());
        else if (k == "PSBUTTON_MODE") out_cfg.psbutton_mode = std::atoi(v.c_str());
        else if (k == "SUSPEND_THREADS") out_cfg.suspend_threads = (std::atoi(v.c_str()) != 0);
        else if (k == "CPU_SPEED") out_cfg.cpu_speed = std::atoi(v.c_str());
        else if (k == "HIGH_MEMORY") out_cfg.high_memory = (std::atoi(v.c_str()) != 0);
        else if (k == "NONPDRM_PLUGIN") out_cfg.nonpdrm_plugin = (std::atoi(v.c_str()) != 0);
        else if (k == "ICON_FRAME") out_cfg.icon_frame = std::atoi(v.c_str());
        else if (k == "GFX_FILTER") out_cfg.gfx_filter = std::atoi(v.c_str());
        else if (k == "SMOOTH_GFX") out_cfg.smooth_gfx = std::atoi(v.c_str());
        else if (k == "PS1_SCREEN") out_cfg.ps1_screen_mode = std::atoi(v.c_str());
        else if (k == "SKIP_LOGO") out_cfg.skip_logo = std::atoi(v.c_str());
        else if (k == "CUSTOM_ICON") out_cfg.custom_icon_path = v;
        else if (k == "CUSTOM_BG") out_cfg.custom_bg_path = v;
        else if (k == "CUSTOM_STARTUP") out_cfg.custom_startup_path = v;
    }
    return !out_cfg.title_id.empty();
}

bool BubbleManager::launchBubble(const std::string &title_id) {
    if (title_id.empty()) return false;
    int rc = sceAppMgrLaunchAppByName(0x60000, title_id.c_str(), nullptr);
    if (rc < 0) {
        rc = sceAppMgrLaunchAppByName2(title_id.c_str(), nullptr, nullptr);
    }
    return rc >= 0;
}

void BubbleManager::startCreateOrUpdate(const GameEntry &game, const BubbleConfig &cfg, OperationProgress *progress) {
    if (isBusy()) return;
    if (thread_ >= 0) {
        sceKernelWaitThreadEnd(thread_, nullptr, nullptr);
        sceKernelDeleteThread(thread_);
        thread_ = -1;
    }
    job_type_ = JobType::CREATE_ONE;
    single_game_ = game;
    single_cfg_ = cfg;
    progress_ = progress;
    if (progress_) {
        progress_->show_modal = true;
        progress_->active = true;
        progress_->finished = false;
        progress_->success = true;
        progress_->current = 0;
        progress_->total = 1;
        progress_->fraction = 0.0f;
        progress_->op_title = game.has_bubble ? I18n::tr(StrKey::OP_UPDATING_BUBBLE) : I18n::tr(StrKey::OP_CREATING_BUBBLE);
        progress_->current_item = cfg.title;
        progress_->status_msg.clear();
    }
    BubbleManager *self = this;
    thread_ = sceKernelCreateThread("bubblix_bm", workerEntry, 0x10000100, 0x40000, 0, 0, nullptr);
    if (thread_ >= 0) sceKernelStartThread(thread_, sizeof(self), &self);
}

void BubbleManager::startBatchCreate(const std::vector<GameEntry> &targets, OperationProgress *progress) {
    if (isBusy() || targets.empty()) return;
    if (thread_ >= 0) {
        sceKernelWaitThreadEnd(thread_, nullptr, nullptr);
        sceKernelDeleteThread(thread_);
        thread_ = -1;
    }
    job_type_ = JobType::BATCH_CREATE;
    batch_games_ = targets;
    progress_ = progress;
    if (progress_) {
        progress_->show_modal = true;
        progress_->active = true;
        progress_->finished = false;
        progress_->success = true;
        progress_->current = 0;
        progress_->total = static_cast<int>(targets.size());
        progress_->fraction = 0.0f;
        progress_->op_title = I18n::tr(StrKey::OP_BATCH_CREATING);
        progress_->current_item.clear();
        progress_->status_msg.clear();
    }
    BubbleManager *self = this;
    thread_ = sceKernelCreateThread("bubblix_bm", workerEntry, 0x10000100, 0x40000, 0, 0, nullptr);
    if (thread_ >= 0) sceKernelStartThread(thread_, sizeof(self), &self);
}

void BubbleManager::startUninstall(const std::string &title_id, OperationProgress *progress) {
    if (isBusy() || title_id.empty()) return;
    if (thread_ >= 0) {
        sceKernelWaitThreadEnd(thread_, nullptr, nullptr);
        sceKernelDeleteThread(thread_);
        thread_ = -1;
    }
    job_type_ = JobType::UNINSTALL;
    target_title_id_ = title_id;
    progress_ = progress;
    if (progress_) {
        progress_->show_modal = true;
        progress_->active = true;
        progress_->finished = false;
        progress_->success = true;
        progress_->current = 0;
        progress_->total = 1;
        progress_->fraction = 0.0f;
        progress_->op_title = I18n::tr(StrKey::OP_DELETING_BUBBLE);
        progress_->current_item = title_id;
        progress_->status_msg.clear();
    }
    BubbleManager *self = this;
    thread_ = sceKernelCreateThread("bubblix_bm", workerEntry, 0x10000100, 0x20000, 0, 0, nullptr);
    if (thread_ >= 0) sceKernelStartThread(thread_, sizeof(self), &self);
}

void BubbleManager::startBackup(OperationProgress *progress) {
    if (isBusy()) return;
    if (thread_ >= 0) {
        sceKernelWaitThreadEnd(thread_, nullptr, nullptr);
        sceKernelDeleteThread(thread_);
        thread_ = -1;
    }
    job_type_ = JobType::BACKUP;
    progress_ = progress;
    if (progress_) {
        progress_->show_modal = true;
        progress_->active = true;
        progress_->finished = false;
        progress_->success = true;
        progress_->current = 0;
        progress_->total = 1;
        progress_->fraction = 0.0f;
        progress_->op_title = I18n::tr(StrKey::OP_BACKING_UP);
        progress_->current_item.clear();
        progress_->status_msg.clear();
    }
    BubbleManager *self = this;
    thread_ = sceKernelCreateThread("bubblix_bm", workerEntry, 0x10000100, 0x20000, 0, 0, nullptr);
    if (thread_ >= 0) sceKernelStartThread(thread_, sizeof(self), &self);
}

void BubbleManager::startRestore(OperationProgress *progress) {
    if (isBusy()) return;
    if (thread_ >= 0) {
        sceKernelWaitThreadEnd(thread_, nullptr, nullptr);
        sceKernelDeleteThread(thread_);
        thread_ = -1;
    }
    job_type_ = JobType::RESTORE;
    progress_ = progress;
    if (progress_) {
        progress_->show_modal = true;
        progress_->active = true;
        progress_->finished = false;
        progress_->success = true;
        progress_->current = 0;
        progress_->total = 1;
        progress_->fraction = 0.0f;
        progress_->op_title = I18n::tr(StrKey::OP_RESTORING);
        progress_->current_item.clear();
        progress_->status_msg.clear();
    }
    BubbleManager *self = this;
    thread_ = sceKernelCreateThread("bubblix_bm", workerEntry, 0x10000100, 0x40000, 0, 0, nullptr);
    if (thread_ >= 0) sceKernelStartThread(thread_, sizeof(self), &self);
}

bool BubbleManager::pollFinished(bool &out_changed) {
    bool done = false;
    sceKernelLockMutex(mutex_, 1, nullptr);
    if (done_flag_) {
        done = true;
        out_changed = changed_flag_;
        done_flag_ = false;
        changed_flag_ = false;
    }
    sceKernelUnlockMutex(mutex_, 1);
    return done;
}

bool BubbleManager::isBusy() const {
    return progress_ && progress_->active.load();
}

int BubbleManager::workerEntry(SceSize, void *argp) {
    BubbleManager *self = *static_cast<BubbleManager **>(argp);
    self->runWorker();
    return 0;
}

std::string BubbleManager::allocateNextTitleId() {
    bool has_prom = initPromoter();
    for (int num = 1; num <= 99999; num++) {
        char id[16];
        std::snprintf(id, sizeof(id), "BBLX%05d", num);
        std::string app_path = std::string("ux0:app/") + id;
        std::string cfg_path = std::string(kBubblesDir) + "/" + id + ".cfg";
        int res = 0;
        if (!fileExists(app_path) && !fileExists(cfg_path) && (!has_prom || scePromoterUtilityCheckExist(id, &res) < 0)) {
            return std::string(id);
        }
    }
    return "BBLX99999";
}

bool BubbleManager::prepareAssetsDirectory(const GameEntry &game, const BubbleConfig &cfg, const std::string &sce_sys_dir) {
    std::string livearea_dir = sce_sys_dir + "/livearea/contents";
    mkdirRecursive(sce_sys_dir);
    mkdirRecursive(livearea_dir);

    std::string hd_dir = std::string(kHdCacheDir) + "/" + game.game_id;
    std::string custom_dir = std::string(kAssetsDir) + "/" + cfg.title_id;
    mkdirRecursive(custom_dir);

    std::string art_seed = !game.game_id.empty() ? game.game_id : (!cfg.title.empty() ? cfg.title : game.path);

    auto resolveCustomPath = [](const std::string &p) -> std::string {
        if (p.find(':') != std::string::npos) return p;
        return std::string("ux0:data/Bubblix/custom/") + p;
    };

    std::vector<uint8_t> icon_bytes;
    bool has_icon_bytes = false;
    RgbaImage icon_img;
    if (!cfg.custom_icon_path.empty() &&
        ImageUtils::readFileBytes(resolveCustomPath(cfg.custom_icon_path), icon_bytes) &&
        ImageUtils::decodeImageFromMemory(icon_bytes.data(), icon_bytes.size(), icon_img)) {
        has_icon_bytes = true;
    } else if (ImageUtils::readFileBytes(hd_dir + "/icon0.png", icon_bytes) &&
               ImageUtils::decodeImageFromMemory(icon_bytes.data(), icon_bytes.size(), icon_img)) {
        has_icon_bytes = true;
    } else if (GameParser::extractAsset(game.path, game.type, AssetKind::ICON0, icon_bytes) &&
               ImageUtils::decodeImageFromMemory(icon_bytes.data(), icon_bytes.size(), icon_img)) {
        has_icon_bytes = true;
    } else {
        icon_bytes.clear();
        icon_img = ImageUtils::generateColorfulArt(art_seed, game.type, 128, 128, true, cfg.bg_color);
    }
    if (icon_img.width != 128 || icon_img.height != 128) {
        icon_img = ImageUtils::resizeRgba(icon_img, 128, 128, true);
    }
    ImageUtils::applyIconFrame(icon_img, cfg.icon_frame);
    if (!ImageUtils::writeIndexedPng8(sce_sys_dir + "/icon0.png", icon_img)) {
        copyFile("app0:assets/fallback_icon0.png", sce_sys_dir + "/icon0.png");
    }

    bool force_color_bg = (cfg.bg_color >= 1 && cfg.bg_color <= ImageUtils::getBgColorCount());
    std::vector<uint8_t> bg_bytes;
    bool has_pic1 = false;
    bool has_custom_bg = false;
    if (!cfg.custom_bg_path.empty() &&
        ImageUtils::readFileBytes(resolveCustomPath(cfg.custom_bg_path), bg_bytes) &&
        ImageUtils::convertAndSaveLiveAreaAsset(bg_bytes.data(), bg_bytes.size(), livearea_dir + "/bg.png", 840, 500, true)) {
        has_pic1 = true;
        has_custom_bg = true;
    } else if (force_color_bg) {
        RgbaImage gen_bg = ImageUtils::generateColorfulArt(art_seed, game.type, 840, 500, false, cfg.bg_color);
        if (!ImageUtils::writeIndexedPng8(livearea_dir + "/bg.png", gen_bg)) {
            copyFile("app0:assets/fallback_bg.png", livearea_dir + "/bg.png");
        }
    } else if (ImageUtils::readFileBytes(hd_dir + "/bg.png", bg_bytes) &&
               ImageUtils::convertAndSaveLiveAreaAsset(bg_bytes.data(), bg_bytes.size(), livearea_dir + "/bg.png", 840, 500, true)) {
        has_pic1 = true;
    } else if (GameParser::extractAsset(game.path, game.type, AssetKind::PIC1, bg_bytes) &&
               ImageUtils::convertAndSaveLiveAreaAsset(bg_bytes.data(), bg_bytes.size(), livearea_dir + "/bg.png", 840, 500, true)) {
        has_pic1 = true;
    } else {
        RgbaImage gen_bg = ImageUtils::generateColorfulArt(art_seed, game.type, 840, 500, false, 0);
        if (!ImageUtils::writeIndexedPng8(livearea_dir + "/bg.png", gen_bg)) {
            copyFile("app0:assets/fallback_bg.png", livearea_dir + "/bg.png");
        }
    }

    bool startup_done = false;
    std::vector<uint8_t> startup_bytes;
    if (cfg.custom_startup_path == "@BG") {
        if (ImageUtils::readFileBytes(livearea_dir + "/bg.png", startup_bytes) &&
            ImageUtils::convertAndSaveLiveAreaAsset(startup_bytes.data(), startup_bytes.size(), livearea_dir + "/startup.png", 280, 158, true)) {
            startup_done = true;
            if (cfg.custom_startdat) {
                if (!ImageUtils::convertAndSaveLiveAreaAsset(startup_bytes.data(), startup_bytes.size(), custom_dir + "/bootlogo.png", 480, 272, true)) {
                    copyFile("app0:assets/fallback_bootlogo.png", custom_dir + "/bootlogo.png");
                }
            }
        }
    } else if (!cfg.custom_startup_path.empty() &&
               ImageUtils::readFileBytes(resolveCustomPath(cfg.custom_startup_path), startup_bytes) &&
               ImageUtils::convertAndSaveLiveAreaAsset(startup_bytes.data(), startup_bytes.size(), livearea_dir + "/startup.png", 280, 158, true)) {
        startup_done = true;
        if (cfg.custom_startdat) {
            if (!ImageUtils::convertAndSaveLiveAreaAsset(startup_bytes.data(), startup_bytes.size(), custom_dir + "/bootlogo.png", 480, 272, true)) {
                copyFile("app0:assets/fallback_bootlogo.png", custom_dir + "/bootlogo.png");
            }
        }
    } else if (!force_color_bg && !has_custom_bg && ImageUtils::readFileBytes(hd_dir + "/startup.png", startup_bytes) &&
               ImageUtils::convertAndSaveLiveAreaAsset(startup_bytes.data(), startup_bytes.size(), livearea_dir + "/startup.png", 280, 158, true)) {
        startup_done = true;
        if (cfg.custom_startdat) {
            if (!ImageUtils::convertAndSaveLiveAreaAsset(startup_bytes.data(), startup_bytes.size(), custom_dir + "/bootlogo.png", 480, 272, true)) {
                copyFile("app0:assets/fallback_bootlogo.png", custom_dir + "/bootlogo.png");
            }
        }
    }
    if (!startup_done) {
        RgbaImage st_card = ImageUtils::composeStartupCard(
            art_seed, game.type,
            has_icon_bytes ? icon_bytes.data() : nullptr,
            has_icon_bytes ? icon_bytes.size() : 0,
            280, 158, has_custom_bg ? 0 : cfg.bg_color);
        if (!ImageUtils::writeIndexedPng8(livearea_dir + "/startup.png", st_card)) {
            copyFile("app0:assets/fallback_startup.png", livearea_dir + "/startup.png");
        }
        if (cfg.custom_startdat) {
            if ((has_custom_bg || (!force_color_bg && has_pic1)) &&
                ImageUtils::convertAndSaveLiveAreaAsset(bg_bytes.data(), bg_bytes.size(), custom_dir + "/bootlogo.png", 480, 272, true)) {
            } else {
                RgbaImage bl_card = ImageUtils::composeStartupCard(
                    art_seed, game.type,
                    has_icon_bytes ? icon_bytes.data() : nullptr,
                    has_icon_bytes ? icon_bytes.size() : 0,
                    480, 272, cfg.bg_color);
                if (!ImageUtils::writeIndexedPng8(custom_dir + "/bootlogo.png", bl_card)) {
                    copyFile("app0:assets/fallback_bootlogo.png", custom_dir + "/bootlogo.png");
                }
            }
        }
    }

    std::string xml = buildTemplateXml(cfg.template_style, cfg.title);
    if (!ImageUtils::writeFileBytes(livearea_dir + "/template.xml", xml.data(), xml.size())) {
        setLastError("XML", 0);
        return false;
    }

    std::vector<uint8_t> sfo = ParamSfoWriter::buildBubbleSfo(cfg.title_id, cfg.title, cfg.title, "01.00");
    if (!ImageUtils::writeFileBytes(sce_sys_dir + "/param.sfo", sfo.data(), sfo.size())) {
        setLastError("SFO", 0);
        return false;
    }
    return true;
}

bool BubbleManager::makeHeadBin(const std::string &stage_dir, const std::string &title_id) {
    if (title_id.size() != 9) {
        setLastError("TID", 0);
        return false;
    }
    std::string upper_id = title_id;
    for (char &ch : upper_id) {
        if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
    }

    std::vector<uint8_t> head(kHeadBinTemplate, kHeadBinTemplate + sizeof(kHeadBinTemplate));
    std::memset(&head[0x30], 0, 48);
    std::snprintf(reinterpret_cast<char *>(&head[0x30]), 48, "EP9000-%s_00-0000000000000000", upper_id.c_str());

    uint8_t hmac[16];
    uint32_t hdr_len = readBe32(&head[0xD0]);
    if (hdr_len + 16 > head.size()) {
        setLastError("HEAD1", 0);
        return false;
    }
    fpkgHmac(&head[0], hdr_len, hmac);
    std::memcpy(&head[hdr_len], hmac, 16);

    uint32_t info_off = readBe32(&head[0x08]);
    uint32_t info_len = readBe32(&head[0x10]);
    uint32_t info_out = readBe32(&head[0xD4]);
    if (info_len < 64 || info_off + info_len - 64 > head.size() || info_out + 16 > head.size()) {
        setLastError("HEAD2", 0);
        return false;
    }
    fpkgHmac(&head[info_off], info_len - 64, hmac);
    std::memcpy(&head[info_out], hmac, 16);

    uint32_t all_len = readBe32(&head[0xE8]);
    if (all_len + 16 > head.size()) {
        setLastError("HEAD3", 0);
        return false;
    }
    fpkgHmac(&head[0], all_len, hmac);
    std::memcpy(&head[all_len], hmac, 16);

    std::string pkg_dir = stage_dir + "/sce_sys/package";
    mkdirRecursive(pkg_dir);
    if (!ImageUtils::writeFileBytes(pkg_dir + "/head.bin", head.data(), head.size())) {
        setLastError("HEADW", 0);
        return false;
    }
    return true;
}

bool BubbleManager::promotePackageDir(const std::string &stage_dir, const std::string &title_id) {
    if (!initPromoter()) return false;
    if (!makeHeadBin(stage_dir, title_id)) return false;

    int rc = scePromoterUtilityPromotePkgWithRif(stage_dir.c_str(), 1);
    if (rc < 0) {
        setLastError("RIF", rc);
        return false;
    }
    return true;
}

bool BubbleManager::updateLiveAreaAssets(const BubbleConfig &cfg, const GameEntry &game) {
    if (!initPromoter()) return false;
    std::string la_stage = "ux0:data/Bubblix/tmp_la";
    removeDirRecursive(la_stage);
    mkdirRecursive(la_stage);

    std::string app_sfo_dir = std::string("ux0:app/") + cfg.title_id + "/sce_sys";
    if (!prepareAssetsDirectory(game, cfg, la_stage)) {
        removeDirRecursive(la_stage);
        return false;
    }

    std::vector<uint8_t> sfo;
    if (ImageUtils::readFileBytes(la_stage + "/param.sfo", sfo)) {
        ImageUtils::writeFileBytes(app_sfo_dir + "/param.sfo", sfo.data(), sfo.size());
    }

    copyFile(la_stage + "/icon0.png", la_stage + "/livearea/contents/icon0.png");

    ScePromoterUtilityLAUpdate args;
    std::memset(&args, 0, sizeof(args));
    std::snprintf(args.titleid, sizeof(args.titleid), "%s", cfg.title_id.c_str());
    std::snprintf(args.path, sizeof(args.path), "%s/livearea/contents", la_stage.c_str());
    int rc = scePromoterUtilityUpdateLiveArea(&args);
    if (rc < 0) {
        setLastError("LA", rc);
    }

    copyFile(la_stage + "/icon0.png", app_sfo_dir + "/icon0.png");
    copyDirRecursive(la_stage + "/livearea", app_sfo_dir + "/livearea");

    removeDirRecursive(la_stage);
    return rc >= 0;
}

bool BubbleManager::buildAndPromoteBubble(const GameEntry &game, BubbleConfig &cfg, bool is_update) {
    if (cfg.title_id.empty()) {
        cfg.title_id = allocateNextTitleId();
    }
    if (cfg.title.empty()) {
        cfg.title = game.title;
    }
    if (cfg.game_id.empty()) {
        cfg.game_id = game.game_id;
    }
    if (cfg.game_path.empty()) {
        cfg.game_path = game.path;
    }
    cfg.game_type = game.type;

    if (is_update && fileExists(std::string("ux0:app/") + cfg.title_id + "/eboot.bin")) {
        std::string app_root = std::string("ux0:app/") + cfg.title_id;
        copyFile("app0:bubble_stub.bin", app_root + "/eboot.bin");
        bool la_ok = updateLiveAreaAssets(cfg, game);
        if (!writeBubbleDataDirectory(game, cfg, app_root)) {
            return false;
        }
        writeBubbleConfigFile(cfg);
        return la_ok;
    }

    removeDirRecursive(kStageDir);
    mkdirRecursive(kStageDir);

    std::string stub_dst = std::string(kStageDir) + "/eboot.bin";
    if (!copyFile("app0:bubble_stub.bin", stub_dst)) {
        if (!copyFile("ux0:data/Bubblix/bubble_stub.bin", stub_dst)) {
            setLastError("STUB", 0);
            removeDirRecursive(kStageDir);
            return false;
        }
    }

    std::string sce_sys_dir = std::string(kStageDir) + "/sce_sys";
    if (!prepareAssetsDirectory(game, cfg, sce_sys_dir)) {
        removeDirRecursive(kStageDir);
        return false;
    }

    if (!writeBubbleDataDirectory(game, cfg, kStageDir)) {
        removeDirRecursive(kStageDir);
        return false;
    }

    bool ok = promotePackageDir(kStageDir, cfg.title_id);
    removeDirRecursive(kStageDir);
    if (ok) {
        std::string app_root = std::string("ux0:app/") + cfg.title_id;
        if (!fileExists(app_root + "/data/boot.bin")) {
            writeBubbleDataDirectory(game, cfg, app_root);
        }
        writeBubbleConfigFile(cfg);
    }
    return ok;
}

bool BubbleManager::deletePackage(const std::string &title_id) {
    sceAppMgrDestroyOtherApp();
    if (!initPromoter()) return false;
    int rc = scePromoterUtilityDeletePkg(title_id.c_str());
    if (rc < 0) {
        setLastError("DEL", rc);
    }
    sceIoRemove((std::string(kBubblesDir) + "/" + title_id + ".cfg").c_str());
    removeDirRecursive(std::string(kAssetsDir) + "/" + title_id);
    return rc >= 0;
}

void BubbleManager::runWorker() {
    last_error_.clear();
    bool overall_ok = true;
    bool changed = false;

    if (job_type_ == JobType::CREATE_ONE) {
        overall_ok = buildAndPromoteBubble(single_game_, single_cfg_, single_game_.has_bubble);
        changed = overall_ok;
        if (progress_) {
            progress_->current = 1;
            progress_->fraction = 1.0f;
        }
    } else if (job_type_ == JobType::BATCH_CREATE) {
        int total = static_cast<int>(batch_games_.size());
        for (int i = 0; i < total; i++) {
            const auto &g = batch_games_[i];
            if (progress_) {
                sceKernelLockMutex(mutex_, 1, nullptr);
                progress_->current = i + 1;
                progress_->fraction = static_cast<float>(i + 1) / static_cast<float>(total);
                progress_->current_item = g.title;
                sceKernelUnlockMutex(mutex_, 1);
            }
            BubbleConfig cfg = g.bubble_cfg;
            if (g.has_bubble && !g.bubble_title_id.empty()) {
                cfg.title_id = g.bubble_title_id;
            } else {
                cfg.title_id.clear();
            }
            bool ok = buildAndPromoteBubble(g, cfg, g.has_bubble);
            if (ok) changed = true;
            else overall_ok = false;
        }
    } else if (job_type_ == JobType::UNINSTALL) {
        overall_ok = deletePackage(target_title_id_);
        changed = true;
        if (progress_) {
            progress_->current = 1;
            progress_->fraction = 1.0f;
        }
    } else if (job_type_ == JobType::BACKUP) {
        mkdirRecursive(kBackupDir);
        std::vector<std::string> cfgs;
        SceUID dfd = sceIoDopen(kBubblesDir);
        if (dfd >= 0) {
            SceIoDirent ent;
            std::memset(&ent, 0, sizeof(ent));
            while (sceIoDread(dfd, &ent) > 0) {
                if (!SCE_S_ISDIR(ent.d_stat.st_mode) && endsWithCi(ent.d_name, ".cfg")) {
                    cfgs.emplace_back(ent.d_name);
                }
                std::memset(&ent, 0, sizeof(ent));
            }
            sceIoDclose(dfd);
        }
        int total = static_cast<int>(cfgs.size());
        if (progress_) progress_->total = total > 0 ? total : 1;
        for (int i = 0; i < total; i++) {
            std::string tid = cfgs[i].substr(0, cfgs[i].size() - 4);
            if (progress_) {
                sceKernelLockMutex(mutex_, 1, nullptr);
                progress_->current = i + 1;
                progress_->fraction = static_cast<float>(i + 1) / static_cast<float>(total);
                progress_->current_item = tid;
                sceKernelUnlockMutex(mutex_, 1);
            }
            std::string dst_b = std::string(kBackupDir) + "/" + tid;
            mkdirRecursive(dst_b);
            copyFile(std::string(kBubblesDir) + "/" + cfgs[i], dst_b + "/bubble.cfg");
            std::string app_sys = std::string("ux0:app/") + tid + "/sce_sys";
            if (fileExists(app_sys)) {
                copyDirRecursive(app_sys, dst_b + "/sce_sys");
            }
            std::string custom_a = std::string(kAssetsDir) + "/" + tid;
            if (fileExists(custom_a)) {
                copyDirRecursive(custom_a, dst_b + "/assets");
            }
            std::string app_data = std::string("ux0:app/") + tid + "/data";
            if (fileExists(app_data)) {
                copyDirRecursive(app_data, dst_b + "/data");
            }
            std::string app_mc = std::string("ux0:app/") + tid + "/menucolor.bin";
            if (fileExists(app_mc)) {
                copyFile(app_mc, dst_b + "/menucolor.bin");
            }
        }
        overall_ok = true;
    } else if (job_type_ == JobType::RESTORE) {
        std::vector<std::string> tids;
        SceUID dfd = sceIoDopen(kBackupDir);
        if (dfd >= 0) {
            SceIoDirent ent;
            std::memset(&ent, 0, sizeof(ent));
            while (sceIoDread(dfd, &ent) > 0) {
                if (SCE_S_ISDIR(ent.d_stat.st_mode) && ent.d_name[0] != '.') {
                    tids.emplace_back(ent.d_name);
                }
                std::memset(&ent, 0, sizeof(ent));
            }
            sceIoDclose(dfd);
        }
        int total = static_cast<int>(tids.size());
        if (progress_) progress_->total = total > 0 ? total : 1;
        for (int i = 0; i < total; i++) {
            const std::string &tid = tids[i];
            if (progress_) {
                sceKernelLockMutex(mutex_, 1, nullptr);
                progress_->current = i + 1;
                progress_->fraction = static_cast<float>(i + 1) / static_cast<float>(total);
                progress_->current_item = tid;
                sceKernelUnlockMutex(mutex_, 1);
            }
            std::string bdir = std::string(kBackupDir) + "/" + tid;
            BubbleConfig cfg;
            if (!readBubbleConfigFile(bdir + "/bubble.cfg", cfg)) {
                overall_ok = false;
                continue;
            }
            if (fileExists(bdir + "/assets")) {
                copyDirRecursive(bdir + "/assets", std::string(kAssetsDir) + "/" + tid);
            }
            if (!fileExists(std::string("ux0:app/") + tid + "/eboot.bin")) {
                removeDirRecursive(kStageDir);
                mkdirRecursive(kStageDir);
                if (copyFile("ux0:data/Bubblix/bubble_stub.bin", std::string(kStageDir) + "/eboot.bin") ||
                    copyFile("app0:bubble_stub.bin", std::string(kStageDir) + "/eboot.bin")) {
                    copyDirRecursive(bdir + "/sce_sys", std::string(kStageDir) + "/sce_sys");
                    if (fileExists(bdir + "/data")) {
                        copyDirRecursive(bdir + "/data", std::string(kStageDir) + "/data");
                    } else {
                        GameEntry dummy;
                        dummy.title = cfg.title;
                        dummy.game_id = cfg.game_id;
                        dummy.path = cfg.game_path;
                        dummy.type = cfg.game_type;
                        writeBubbleDataDirectory(dummy, cfg, kStageDir);
                    }
                    if (fileExists(bdir + "/menucolor.bin")) {
                        copyFile(bdir + "/menucolor.bin", std::string(kStageDir) + "/menucolor.bin");
                    }
                    if (promotePackageDir(kStageDir, tid)) {
                        writeBubbleConfigFile(cfg);
                        changed = true;
                    } else {
                        overall_ok = false;
                    }
                } else {
                    overall_ok = false;
                }
                removeDirRecursive(kStageDir);
            } else {
                std::string app_root = std::string("ux0:app/") + tid;
                copyFile("app0:bubble_stub.bin", app_root + "/eboot.bin");
                if (fileExists(bdir + "/data")) {
                    copyDirRecursive(bdir + "/data", app_root + "/data");
                }
                writeBubbleConfigFile(cfg);
                changed = true;
            }
        }
    }

    sceKernelLockMutex(mutex_, 1, nullptr);
    done_flag_ = true;
    changed_flag_ = changed;
    if (progress_) {
        progress_->active = false;
        progress_->finished = true;
        progress_->success = overall_ok;
        progress_->fraction = 1.0f;
        if (overall_ok) {
            progress_->status_msg = I18n::tr(StrKey::OP_DONE);
        } else if (!last_error_.empty()) {
            progress_->status_msg = std::string(I18n::tr(StrKey::OP_FAILED)) + " (" + last_error_ + ")";
        } else {
            progress_->status_msg = I18n::tr(StrKey::OP_FAILED);
        }
    }
    sceKernelUnlockMutex(mutex_, 1);
}
