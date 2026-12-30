#include "game_parser.hpp"
#include "sfo_writer.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <psp2/io/fcntl.h>
#include <zlib.h>

namespace {

uint32_t readLe32(const uint8_t *p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

uint64_t readLe64(const uint8_t *p) {
    return static_cast<uint64_t>(readLe32(p)) |
           (static_cast<uint64_t>(readLe32(p + 4)) << 32);
}

bool lz4DecompressBlock(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_cap) {
    size_t ip = 0;
    size_t op = 0;
    while (ip < src_len) {
        uint8_t token = src[ip++];
        size_t lit_len = token >> 4;
        if (lit_len == 15U) {
            while (ip < src_len) {
                uint8_t s = src[ip++];
                lit_len += s;
                if (s != 255U) break;
            }
        }
        if (ip + lit_len > src_len || op + lit_len > dst_cap) return false;
        if (lit_len > 0U) {
            std::memcpy(dst + op, src + ip, lit_len);
            ip += lit_len;
            op += lit_len;
        }
        if (ip >= src_len || op == dst_cap) break;
        if (ip + 2U > src_len) return false;
        uint16_t offset = static_cast<uint16_t>(src[ip]) | (static_cast<uint16_t>(src[ip + 1]) << 8);
        ip += 2U;
        if (offset == 0U || offset > op) return false;
        size_t match_len = (token & 0x0FU) + 4U;
        if ((token & 0x0FU) == 15U) {
            while (ip < src_len) {
                uint8_t s = src[ip++];
                match_len += s;
                if (s != 255U) break;
            }
        }
        if (op + match_len > dst_cap) return false;
        size_t mp = op - offset;
        for (size_t k = 0; k < match_len; k++) {
            dst[op++] = dst[mp++];
        }
    }
    return op > 0U;
}

class DiscStream {
public:
    ~DiscStream() {
        close();
    }

    bool open(const std::string &path) {
        close();
        fd_ = sceIoOpen(path.c_str(), SCE_O_RDONLY, 0);
        if (fd_ < 0) return false;

        file_size_ = sceIoLseek(fd_, 0, SCE_SEEK_END);
        sceIoLseek(fd_, 0, SCE_SEEK_SET);
        if (file_size_ <= 0) {
            close();
            return false;
        }

        uint8_t hdr[32];
        int hdr_rd = (file_size_ >= 32) ? sceIoPread(fd_, hdr, sizeof(hdr), 0) : 0;
        if (hdr_rd == 32 && (std::memcmp(hdr, "CISO", 4) == 0 || std::memcmp(hdr, "ZISO", 4) == 0)) {
            fmt_ = (hdr[0] == 'Z') ? DiscFmt::ZSO : DiscFmt::CSO;
            total_size_ = readLe64(hdr + 8);
            block_size_ = readLe32(hdr + 16);
            version_ = hdr[20];
            align_ = hdr[21];
            if (block_size_ == 0 || block_size_ > 65536 || total_size_ == 0) {
                close();
                return false;
            }
            num_blocks_ = static_cast<uint32_t>((total_size_ + block_size_ - 1) / block_size_);
            if (num_blocks_ > 4 * 1024 * 1024) {
                close();
                return false;
            }
            index_buf_.resize(num_blocks_ + 1);
            SceSize idx_bytes = static_cast<SceSize>(index_buf_.size() * sizeof(uint32_t));
            std::vector<uint8_t> raw_idx(idx_bytes);
            if (sceIoPread(fd_, raw_idx.data(), idx_bytes, 24) != static_cast<int>(idx_bytes)) {
                close();
                return false;
            }
            for (size_t i = 0; i < index_buf_.size(); i++) {
                index_buf_[i] = readLe32(&raw_idx[i * 4]);
            }
            block_cache_.resize(block_size_);
            comp_buf_.resize(block_size_ * 2 + 64);
            cached_block_ = 0xFFFFFFFFU;
            return true;
        }

        if (hdr_rd == 32 && std::memcmp(hdr, "DAX\0", 4) == 0) {
            fmt_ = DiscFmt::DAX;
            total_size_ = readLe32(hdr + 4);
            version_ = static_cast<uint8_t>(readLe32(hdr + 8));
            uint32_t nc_areas = readLe32(hdr + 12);
            block_size_ = 8192U;
            align_ = 0U;
            if (total_size_ == 0) {
                close();
                return false;
            }
            num_blocks_ = static_cast<uint32_t>((total_size_ + block_size_ - 1) / block_size_);
            if (num_blocks_ == 0 || num_blocks_ > 1024 * 1024 || nc_areas > 65536U) {
                close();
                return false;
            }
            index_buf_.resize(num_blocks_);
            std::vector<uint8_t> raw_off(static_cast<size_t>(num_blocks_) * 4U);
            if (sceIoPread(fd_, raw_off.data(), static_cast<SceSize>(raw_off.size()), 32) != static_cast<int>(raw_off.size())) {
                close();
                return false;
            }
            for (uint32_t i = 0; i < num_blocks_; i++) {
                index_buf_[i] = readLe32(&raw_off[static_cast<size_t>(i) * 4U]);
            }
            dax_lengths_.resize(num_blocks_);
            std::vector<uint8_t> raw_len(static_cast<size_t>(num_blocks_) * 2U);
            SceOff len_off = static_cast<SceOff>(32ULL + static_cast<uint64_t>(num_blocks_) * 4ULL);
            if (sceIoPread(fd_, raw_len.data(), static_cast<SceSize>(raw_len.size()), len_off) != static_cast<int>(raw_len.size())) {
                close();
                return false;
            }
            for (uint32_t i = 0; i < num_blocks_; i++) {
                dax_lengths_[i] = static_cast<uint16_t>(raw_len[i * 2] | (raw_len[i * 2 + 1] << 8));
            }
            dax_nc_.assign(num_blocks_, 0);
            if (nc_areas > 0) {
                std::vector<uint8_t> raw_nc(static_cast<size_t>(nc_areas) * 8U);
                SceOff nc_off = len_off + static_cast<SceOff>(raw_len.size());
                if (sceIoPread(fd_, raw_nc.data(), static_cast<SceSize>(raw_nc.size()), nc_off) == static_cast<int>(raw_nc.size())) {
                    for (uint32_t a = 0; a < nc_areas; a++) {
                        uint32_t start = readLe32(&raw_nc[a * 8]);
                        uint32_t cnt = readLe32(&raw_nc[a * 8 + 4]);
                        for (uint32_t k = 0; k < cnt && start + k < num_blocks_; k++) {
                            dax_nc_[start + k] = 1;
                        }
                    }
                }
            }
            block_cache_.resize(block_size_);
            comp_buf_.resize(block_size_ * 2 + 64);
            cached_block_ = 0xFFFFFFFFU;
            return true;
        }

        fmt_ = DiscFmt::RAW_ISO;
        total_size_ = static_cast<uint64_t>(file_size_);
        return true;
    }

    void close() {
        if (fd_ >= 0) {
            sceIoClose(fd_);
            fd_ = -1;
        }
        index_buf_.clear();
        dax_lengths_.clear();
        dax_nc_.clear();
        block_cache_.clear();
        comp_buf_.clear();
        cached_block_ = 0xFFFFFFFFU;
    }

    bool readAt(uint64_t offset, void *out, size_t size) {
        if (fd_ < 0 || offset + size > total_size_) return false;
        if (fmt_ == DiscFmt::RAW_ISO) {
            size_t done = 0;
            uint8_t *dst = static_cast<uint8_t *>(out);
            while (done < size) {
                SceSize chunk = static_cast<SceSize>(std::min<size_t>(size - done, 1024 * 1024));
                int rd = sceIoPread(fd_, dst + done, chunk, static_cast<SceOff>(offset + done));
                if (rd <= 0) return false;
                done += static_cast<size_t>(rd);
            }
            return true;
        }

        size_t done = 0;
        uint8_t *dst = static_cast<uint8_t *>(out);
        while (done < size) {
            uint64_t cur = offset + done;
            uint32_t blk = static_cast<uint32_t>(cur / block_size_);
            uint32_t blk_off = static_cast<uint32_t>(cur % block_size_);
            size_t take = std::min<size_t>(size - done, block_size_ - blk_off);
            if (!loadCsoBlock(blk)) return false;
            std::memcpy(dst + done, block_cache_.data() + blk_off, take);
            done += take;
        }
        return true;
    }

private:
    enum class DiscFmt { RAW_ISO = 0, CSO, ZSO, DAX };

    bool inflateBlock(const uint8_t *src, uint32_t read_sz, bool try_zlib_wrap) {
        z_stream zs;
        std::memset(&zs, 0, sizeof(zs));
        int rc_init = try_zlib_wrap ? inflateInit(&zs) : inflateInit2(&zs, -15);
        if (rc_init != Z_OK) return false;
        zs.next_in = const_cast<Bytef *>(src);
        zs.avail_in = read_sz;
        zs.next_out = block_cache_.data();
        zs.avail_out = block_size_;
        int rc = inflate(&zs, Z_FINISH);
        inflateEnd(&zs);
        return (rc == Z_STREAM_END || rc == Z_OK);
    }

    bool loadCsoBlock(uint32_t blk) {
        if (cached_block_ == blk) return true;
        if (blk >= num_blocks_) return false;

        if (fmt_ == DiscFmt::DAX) {
            uint64_t pos = index_buf_[blk];
            uint32_t read_sz = dax_lengths_[blk];
            if (read_sz == 0 || pos + read_sz > static_cast<uint64_t>(file_size_)) return false;
            bool is_nc = (dax_nc_[blk] != 0) || (version_ >= 1 && read_sz == block_size_);
            if (is_nc) {
                size_t to_read = std::min<size_t>(read_sz, block_size_);
                if (sceIoPread(fd_, block_cache_.data(), static_cast<SceSize>(to_read), static_cast<SceOff>(pos)) != static_cast<int>(to_read)) {
                    return false;
                }
                cached_block_ = blk;
                return true;
            }
            if (read_sz > comp_buf_.size()) comp_buf_.resize(read_sz);
            if (sceIoPread(fd_, comp_buf_.data(), read_sz, static_cast<SceOff>(pos)) != static_cast<int>(read_sz)) {
                return false;
            }
            if (!inflateBlock(comp_buf_.data(), read_sz, true) && !inflateBlock(comp_buf_.data(), read_sz, false)) {
                return false;
            }
            cached_block_ = blk;
            return true;
        }

        uint32_t raw_idx = index_buf_[blk];
        uint32_t next_idx = index_buf_[blk + 1];
        bool topbit = (raw_idx & 0x80000000U) != 0;
        uint64_t pos = static_cast<uint64_t>(raw_idx & 0x7FFFFFFFU) << align_;
        uint64_t end_pos = static_cast<uint64_t>(next_idx & 0x7FFFFFFFU) << align_;
        if (end_pos <= pos) return false;
        uint32_t read_sz = static_cast<uint32_t>(end_pos - pos);

        bool is_plain = (fmt_ == DiscFmt::CSO && version_ >= 2) ? (read_sz >= block_size_) : topbit;
        if (is_plain) {
            size_t to_read = std::min<size_t>(read_sz, block_size_);
            if (sceIoPread(fd_, block_cache_.data(), static_cast<SceSize>(to_read), static_cast<SceOff>(pos)) != static_cast<int>(to_read)) {
                return false;
            }
            cached_block_ = blk;
            return true;
        }

        if (read_sz > comp_buf_.size()) comp_buf_.resize(read_sz);
        if (sceIoPread(fd_, comp_buf_.data(), read_sz, static_cast<SceOff>(pos)) != static_cast<int>(read_sz)) {
            return false;
        }

        bool ok = false;
        if (fmt_ == DiscFmt::ZSO || (fmt_ == DiscFmt::CSO && version_ >= 2 && topbit)) {
            ok = lz4DecompressBlock(comp_buf_.data(), read_sz, block_cache_.data(), block_size_);
        } else {
            ok = inflateBlock(comp_buf_.data(), read_sz, false);
        }
        if (!ok) return false;
        cached_block_ = blk;
        return true;
    }

    SceUID fd_ = -1;
    SceOff file_size_ = 0;
    uint64_t total_size_ = 0;
    DiscFmt fmt_ = DiscFmt::RAW_ISO;
    uint32_t block_size_ = 2048;
    uint32_t num_blocks_ = 0;
    uint8_t version_ = 1;
    uint8_t align_ = 0;
    std::vector<uint32_t> index_buf_;
    std::vector<uint16_t> dax_lengths_;
    std::vector<uint8_t> dax_nc_;
    std::vector<uint8_t> block_cache_;
    std::vector<uint8_t> comp_buf_;
    uint32_t cached_block_ = 0xFFFFFFFFU;
};

bool findInIsoDirectory(DiscStream &stream, uint32_t dir_lba, uint32_t dir_size, const char *name,
                        uint32_t &out_lba, uint32_t &out_size, bool &out_is_dir) {
    if (dir_size == 0 || dir_size > 4 * 1024 * 1024) return false;
    std::vector<uint8_t> dir(dir_size);
    if (!stream.readAt(static_cast<uint64_t>(dir_lba) * 2048ULL, dir.data(), dir_size)) return false;

    size_t target_len = std::strlen(name);
    size_t pos = 0;
    while (pos < dir_size) {
        uint8_t rec_len = dir[pos];
        if (rec_len == 0) {
            pos = (pos + 2048U) & ~2047ULL;
            continue;
        }
        if (pos + rec_len > dir_size || rec_len < 34) break;
        uint8_t name_len = dir[pos + 32];
        if (33U + name_len <= rec_len) {
            const char *rec_name = reinterpret_cast<const char *>(&dir[pos + 33]);
            size_t cmp_len = name_len;
            for (size_t k = 0; k < cmp_len; k++) {
                if (rec_name[k] == ';') {
                    cmp_len = k;
                    break;
                }
            }
            if (cmp_len == target_len && strncasecmp(rec_name, name, cmp_len) == 0) {
                out_lba = readLe32(&dir[pos + 2]);
                out_size = readLe32(&dir[pos + 10]);
                out_is_dir = (dir[pos + 25] & 0x02) != 0;
                return true;
            }
        }
        pos += rec_len;
    }
    return false;
}

bool readIsoFile(DiscStream &stream, const char *comp1, const char *comp2, std::vector<uint8_t> &out) {
    out.clear();
    uint8_t pvd[2048];
    if (!stream.readAt(16ULL * 2048ULL, pvd, sizeof(pvd))) return false;
    if (pvd[0] != 1 || std::memcmp(pvd + 1, "CD001", 5) != 0) return false;

    uint32_t root_lba = readLe32(pvd + 156 + 2);
    uint32_t root_size = readLe32(pvd + 156 + 10);

    uint32_t cur_lba = root_lba;
    uint32_t cur_size = root_size;
    bool is_dir = true;

    if (comp1 && comp1[0] != '\0') {
        if (!findInIsoDirectory(stream, cur_lba, cur_size, comp1, cur_lba, cur_size, is_dir)) return false;
    }
    if (comp2 && comp2[0] != '\0') {
        if (!is_dir) return false;
        if (!findInIsoDirectory(stream, cur_lba, cur_size, comp2, cur_lba, cur_size, is_dir)) return false;
    }
    if (is_dir || cur_size == 0 || cur_size > 16 * 1024 * 1024) return false;

    out.resize(cur_size);
    return stream.readAt(static_cast<uint64_t>(cur_lba) * 2048ULL, out.data(), cur_size);
}

struct PbpHeader {
    uint32_t magic;
    uint32_t version;
    uint32_t offsets[8];
};

bool readPbpHeader(SceUID fd, SceOff file_size, PbpHeader &hdr) {
    uint8_t buf[40];
    if (sceIoPread(fd, buf, sizeof(buf), 0) != sizeof(buf)) return false;
    hdr.magic = readLe32(buf);
    if (hdr.magic != 0x50425000U) return false;
    hdr.version = readLe32(buf + 4);
    for (int i = 0; i < 8; i++) {
        hdr.offsets[i] = readLe32(buf + 8 + i * 4);
        if (hdr.offsets[i] > static_cast<uint64_t>(file_size)) {
            hdr.offsets[i] = static_cast<uint32_t>(file_size);
        }
    }
    return true;
}

bool readPbpSection(SceUID fd, const PbpHeader &hdr, int idx, SceOff file_size, std::vector<uint8_t> &out) {
    out.clear();
    if (idx < 0 || idx > 7) return false;
    uint32_t start = hdr.offsets[idx];
    uint32_t end = (idx < 7) ? hdr.offsets[idx + 1] : static_cast<uint32_t>(file_size);
    if (end <= start) return false;
    uint32_t sz = end - start;
    if (sz > 16 * 1024 * 1024) return false;
    out.resize(sz);
    return sceIoPread(fd, out.data(), sz, static_cast<SceOff>(start)) == static_cast<int>(sz);
}

std::string deriveFolderTitle(const std::string &path) {
    size_t slash = path.find_last_of("/\\");
    if (slash == std::string::npos) return path;
    std::string dir = path.substr(0, slash);
    size_t slash2 = dir.find_last_of("/\\");
    std::string name = (slash2 == std::string::npos) ? dir : dir.substr(slash2 + 1);
    if (name.empty()) return "PSP Homebrew";
    return name;
}

std::string deriveFileBaseTitle(const std::string &path) {
    size_t slash = path.find_last_of("/\\");
    std::string name = (slash == std::string::npos) ? path : path.substr(slash + 1);
    size_t dot = name.find_last_of('.');
    if (dot != std::string::npos) name = name.substr(0, dot);
    return name;
}

std::string cleanDiscIdChars(const char *src, size_t n) {
    std::string out;
    out.reserve(n);
    for (size_t i = 0; i < n; i++) {
        char c = src[i];
        if (c == '\0') break;
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) {
            out.push_back(c);
        }
    }
    return out;
}

bool looksLikeValidDiscId(const std::string &id) {
    if (id.size() < 9 || id.size() > 10) return false;
    for (int i = 0; i < 4; i++) {
        if (id[i] < 'A' || id[i] > 'Z') return false;
    }
    for (int i = 4; i < 9; i++) {
        if (id[i] < '0' || id[i] > '9') return false;
    }
    return true;
}

std::string scanBufferForPs1DiscId(const uint8_t *buf, size_t len) {
    static const char *const kPrefixes[] = {
        "SLUS", "SLES", "SCUS", "SCES", "SLPS", "SLPM", "SCPS", "SIPS",
        "NPUJ", "NPUI", "NPEF", "NPJJ", "NPEG", "NPUF", "NPUG", "NPEH"
    };
    if (!buf || len < 12) return "";
    for (size_t i = 0; i + 9 <= len; i++) {
        char c = static_cast<char>(buf[i]);
        if (c != 'S' && c != 'N') continue;
        for (const char *pfx : kPrefixes) {
            if (std::memcmp(buf + i, pfx, 4) == 0) {
                std::string cleaned;
                cleaned += std::string(pfx, 4);
                size_t j = i + 4;
                while (j < len && (buf[j] == '-' || buf[j] == '_')) j++;
                int digits = 0;
                while (j < len && digits < 5 && buf[j] >= '0' && buf[j] <= '9') {
                    cleaned.push_back(static_cast<char>(buf[j]));
                    j++;
                    digits++;
                }
                if (digits == 5) return cleaned;
            }
        }
    }
    return "";
}

}

std::string GameParser::normalizeGameId(const std::string &raw) {
    std::string cleaned = cleanDiscIdChars(raw.data(), raw.size());
    return cleaned.empty() ? raw : cleaned;
}

bool GameParser::isSkippablePbp(const std::string &path) {
    SceUID fd = sceIoOpen(path.c_str(), SCE_O_RDONLY, 0);
    if (fd < 0) return false;
    SceOff fsz = sceIoLseek(fd, 0, SCE_SEEK_END);
    sceIoLseek(fd, 0, SCE_SEEK_SET);
    PbpHeader hdr;
    bool skip = false;
    if (readPbpHeader(fd, fsz, hdr)) {
        std::vector<uint8_t> sfo;
        if (readPbpSection(fd, hdr, 0, fsz, sfo)) {
            std::string cat;
            std::string did;
            ParamSfoWriter::readStringFromBuffer(sfo.data(), sfo.size(), "CATEGORY", cat);
            ParamSfoWriter::readStringFromBuffer(sfo.data(), sfo.size(), "DISC_ID", did);
            if (cat == "PG" || did == "MSTKUPDATE") {
                skip = true;
            }
        }
    }
    sceIoClose(fd);
    return skip;
}

std::string GameParser::makeFallbackGameId(const std::string &path) {
    uint32_t h = 2166136261U;
    for (unsigned char c : path) {
        h ^= c;
        h *= 16777619U;
    }
    char buf[16];
    std::snprintf(buf, sizeof(buf), "HBX%06u", h % 1000000U);
    return std::string(buf);
}

bool GameParser::parseMetadata(const std::string &path, GameType hint_type, std::string &out_title, std::string &out_game_id, GameType &out_type) {
    out_type = hint_type;
    out_title.clear();
    out_game_id.clear();

    if (hint_type == GameType::PSP_ISO || hint_type == GameType::PSP_CSO ||
        hint_type == GameType::PSP_DAX || hint_type == GameType::PSP_ZSO) {
        DiscStream stream;
        if (!stream.open(path)) {
            out_title = deriveFileBaseTitle(path);
            out_game_id = makeFallbackGameId(path);
            return false;
        }
        std::vector<uint8_t> sfo;
        if (readIsoFile(stream, "PSP_GAME", "PARAM.SFO", sfo)) {
            ParamSfoWriter::readStringFromBuffer(sfo.data(), sfo.size(), "TITLE", out_title);
            ParamSfoWriter::readStringFromBuffer(sfo.data(), sfo.size(), "DISC_ID", out_game_id);
        }
        out_game_id = normalizeGameId(out_game_id);
        if (out_title.empty()) out_title = deriveFileBaseTitle(path);
        if (out_game_id.empty()) out_game_id = makeFallbackGameId(path);
        return true;
    }

    SceUID fd = sceIoOpen(path.c_str(), SCE_O_RDONLY, 0);
    if (fd < 0) {
        out_title = deriveFolderTitle(path);
        out_game_id = makeFallbackGameId(path);
        return false;
    }
    SceOff fsz = sceIoLseek(fd, 0, SCE_SEEK_END);
    sceIoLseek(fd, 0, SCE_SEEK_SET);
    PbpHeader hdr;
    if (!readPbpHeader(fd, fsz, hdr)) {
        sceIoClose(fd);
        out_title = deriveFolderTitle(path);
        out_game_id = makeFallbackGameId(path);
        out_type = GameType::PSP_HOMEBREW;
        return false;
    }

    std::vector<uint8_t> sfo;
    std::string category;
    if (readPbpSection(fd, hdr, 0, fsz, sfo)) {
        ParamSfoWriter::readStringFromBuffer(sfo.data(), sfo.size(), "TITLE", out_title);
        ParamSfoWriter::readStringFromBuffer(sfo.data(), sfo.size(), "DISC_ID", out_game_id);
        if (out_game_id.empty()) {
            ParamSfoWriter::readStringFromBuffer(sfo.data(), sfo.size(), "TITLE_ID", out_game_id);
        }
        ParamSfoWriter::readStringFromBuffer(sfo.data(), sfo.size(), "CATEGORY", category);
    }
    out_game_id = normalizeGameId(out_game_id);

    bool is_ps1 = false;
    if (category == "ME") {
        is_ps1 = true;
    } else if (hdr.offsets[7] + 12 <= static_cast<uint64_t>(fsz)) {
        char psar_hdr[12];
        if (sceIoPread(fd, psar_hdr, sizeof(psar_hdr), static_cast<SceOff>(hdr.offsets[7])) == sizeof(psar_hdr)) {
            if (std::memcmp(psar_hdr, "PSISOIMG", 8) == 0 || std::memcmp(psar_hdr, "PSTITLEIMG", 10) == 0) {
                is_ps1 = true;
            }
        }
    }

    if (is_ps1 && !looksLikeValidDiscId(out_game_id)) {
        char raw_id[12];
        std::memset(raw_id, 0, sizeof(raw_id));
        if (fsz >= 0x13A && sceIoPread(fd, raw_id, 9, 0x130) == 9) {
            std::string cand = cleanDiscIdChars(raw_id, 9);
            if (looksLikeValidDiscId(cand)) out_game_id = cand;
        }
        if (!looksLikeValidDiscId(out_game_id) && hdr.offsets[7] + 0x600 <= static_cast<uint64_t>(fsz)) {
            uint8_t psar_probe[0x600];
            if (sceIoPread(fd, psar_probe, sizeof(psar_probe), static_cast<SceOff>(hdr.offsets[7])) == static_cast<int>(sizeof(psar_probe))) {
                std::string cand = scanBufferForPs1DiscId(psar_probe, sizeof(psar_probe));
                if (looksLikeValidDiscId(cand)) out_game_id = cand;
            }
        }
    }
    sceIoClose(fd);

    if (is_ps1) {
        out_type = GameType::PS1_PBP;
    } else if (category == "EG" || category == "UG") {
        out_type = GameType::PSP_PSN;
    } else {
        out_type = GameType::PSP_HOMEBREW;
    }

    if (out_title.empty()) out_title = deriveFolderTitle(path);
    if (out_game_id.empty()) out_game_id = makeFallbackGameId(path);
    return true;
}

bool GameParser::extractAsset(const std::string &path, GameType type, AssetKind kind, std::vector<uint8_t> &out_bytes) {
    out_bytes.clear();
    if (type == GameType::PSP_ISO || type == GameType::PSP_CSO ||
        type == GameType::PSP_DAX || type == GameType::PSP_ZSO) {
        DiscStream stream;
        if (!stream.open(path)) return false;
        const char *fname = "ICON0.PNG";
        if (kind == AssetKind::PIC0) fname = "PIC0.PNG";
        else if (kind == AssetKind::PIC1) fname = "PIC1.PNG";
        return readIsoFile(stream, "PSP_GAME", fname, out_bytes);
    }

    SceUID fd = sceIoOpen(path.c_str(), SCE_O_RDONLY, 0);
    if (fd < 0) return false;
    SceOff fsz = sceIoLseek(fd, 0, SCE_SEEK_END);
    sceIoLseek(fd, 0, SCE_SEEK_SET);
    PbpHeader hdr;
    bool ok = false;
    if (readPbpHeader(fd, fsz, hdr)) {
        int sec = 1;
        if (kind == AssetKind::PIC0) sec = 3;
        else if (kind == AssetKind::PIC1) sec = 4;
        ok = readPbpSection(fd, hdr, sec, fsz, out_bytes);
    }
    sceIoClose(fd);
    return ok;
}
