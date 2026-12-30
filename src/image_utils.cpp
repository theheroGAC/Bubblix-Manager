#include "image_utils.hpp"
#include <algorithm>
#include <cmath>
#include <csetjmp>
#include <cstdio>
#include <cstring>
#include <jpeglib.h>
#include <png.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <unordered_map>

namespace {

struct PngMemReader {
    const uint8_t *data = nullptr;
    size_t size = 0;
    size_t offset = 0;
};

void pngMemReadCb(png_structp png_ptr, png_bytep out, png_size_t count) {
    auto *r = static_cast<PngMemReader *>(png_get_io_ptr(png_ptr));
    if (!r || r->offset + count > r->size) {
        png_error(png_ptr, "EOF");
        return;
    }
    std::memcpy(out, r->data + r->offset, count);
    r->offset += count;
}

void pngMemWriteCb(png_structp png_ptr, png_bytep data, png_size_t length) {
    auto *vec = static_cast<std::vector<uint8_t> *>(png_get_io_ptr(png_ptr));
    vec->insert(vec->end(), data, data + length);
}

void pngMemFlushCb(png_structp) {}

struct JpegErrMgr {
    jpeg_error_mgr pub;
    jmp_buf setjmp_buf;
};

void jpegErrExit(j_common_ptr cinfo) {
    auto *err = reinterpret_cast<JpegErrMgr *>(cinfo->err);
    longjmp(err->setjmp_buf, 1);
}

uint8_t clampByte(int v) {
    if (v < 0) return 0;
    if (v > 255) return 255;
    return static_cast<uint8_t>(v);
}

struct ColorBucket {
    uint8_t r;
    uint8_t g;
    uint8_t b;
    uint8_t a;
    uint32_t count;
};

struct ColorBox {
    size_t start;
    size_t end;
    uint8_t rmin, rmax;
    uint8_t gmin, gmax;
    uint8_t bmin, bmax;
    uint8_t amin, amax;
    int max_span;
    int split_axis;
};

void updateBoxBounds(ColorBox &box, const std::vector<ColorBucket> &buckets) {
    box.rmin = box.gmin = box.bmin = box.amin = 255;
    box.rmax = box.gmax = box.bmax = box.amax = 0;
    for (size_t i = box.start; i < box.end; i++) {
        const auto &c = buckets[i];
        if (c.r < box.rmin) box.rmin = c.r;
        if (c.r > box.rmax) box.rmax = c.r;
        if (c.g < box.gmin) box.gmin = c.g;
        if (c.g > box.gmax) box.gmax = c.g;
        if (c.b < box.bmin) box.bmin = c.b;
        if (c.b > box.bmax) box.bmax = c.b;
        if (c.a < box.amin) box.amin = c.a;
        if (c.a > box.amax) box.amax = c.a;
    }
    int rs = box.rmax - box.rmin;
    int gs = box.gmax - box.gmin;
    int bs = box.bmax - box.bmin;
    int as = box.amax - box.amin;
    box.max_span = rs;
    box.split_axis = 0;
    if (gs > box.max_span) { box.max_span = gs; box.split_axis = 1; }
    if (bs > box.max_span) { box.max_span = bs; box.split_axis = 2; }
    if (as > box.max_span) { box.max_span = as; box.split_axis = 3; }
}

bool decodePng(const uint8_t *data, size_t size, RgbaImage &out) {
    if (size < 8 || png_sig_cmp(const_cast<png_bytep>(data), 0, 8) != 0) {
        return false;
    }
    png_structp png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    if (!png_ptr) return false;
    png_infop info_ptr = png_create_info_struct(png_ptr);
    if (!info_ptr) {
        png_destroy_read_struct(&png_ptr, nullptr, nullptr);
        return false;
    }
    std::vector<png_bytep> rows;
    if (setjmp(png_jmpbuf(png_ptr))) {
        png_destroy_read_struct(&png_ptr, &info_ptr, nullptr);
        return false;
    }

    PngMemReader reader{data, size, 0};
    png_set_read_fn(png_ptr, &reader, pngMemReadCb);
    png_read_info(png_ptr, info_ptr);

    png_uint_32 w = png_get_image_width(png_ptr, info_ptr);
    png_uint_32 h = png_get_image_height(png_ptr, info_ptr);
    int bit_depth = png_get_bit_depth(png_ptr, info_ptr);
    int color_type = png_get_color_type(png_ptr, info_ptr);

    if (w == 0 || h == 0 || w > 4096 || h > 4096) {
        png_destroy_read_struct(&png_ptr, &info_ptr, nullptr);
        return false;
    }
    if (bit_depth == 16) png_set_strip_16(png_ptr);
    if (color_type == PNG_COLOR_TYPE_PALETTE) png_set_palette_to_rgb(png_ptr);
    if (color_type == PNG_COLOR_TYPE_GRAY && bit_depth < 8) png_set_expand_gray_1_2_4_to_8(png_ptr);
    if (png_get_valid(png_ptr, info_ptr, PNG_INFO_tRNS)) png_set_tRNS_to_alpha(png_ptr);
    if (color_type == PNG_COLOR_TYPE_RGB || color_type == PNG_COLOR_TYPE_GRAY || color_type == PNG_COLOR_TYPE_PALETTE) {
        png_set_filler(png_ptr, 0xFF, PNG_FILLER_AFTER);
    }
    if (color_type == PNG_COLOR_TYPE_GRAY || color_type == PNG_COLOR_TYPE_GRAY_ALPHA) {
        png_set_gray_to_rgb(png_ptr);
    }
    png_read_update_info(png_ptr, info_ptr);

    out.width = static_cast<int>(w);
    out.height = static_cast<int>(h);
    out.pixels.resize(static_cast<size_t>(w) * h * 4);
    rows.resize(h);
    for (png_uint_32 y = 0; y < h; y++) {
        rows[y] = out.pixels.data() + static_cast<size_t>(y) * w * 4;
    }
    png_read_image(png_ptr, rows.data());
    png_destroy_read_struct(&png_ptr, &info_ptr, nullptr);
    return true;
}

bool decodeJpeg(const uint8_t *data, size_t size, RgbaImage &out) {
    if (size < 4 || data[0] != 0xFF || data[1] != 0xD8) {
        return false;
    }
    jpeg_decompress_struct cinfo;
    JpegErrMgr jerr;
    cinfo.err = jpeg_std_error(&jerr.pub);
    jerr.pub.error_exit = jpegErrExit;
    std::vector<uint8_t> row_buf;

    if (setjmp(jerr.setjmp_buf)) {
        jpeg_destroy_decompress(&cinfo);
        return false;
    }
    jpeg_create_decompress(&cinfo);
    jpeg_mem_src(&cinfo, data, static_cast<unsigned long>(size));
    if (jpeg_read_header(&cinfo, TRUE) != JPEG_HEADER_OK) {
        jpeg_destroy_decompress(&cinfo);
        return false;
    }
    cinfo.out_color_space = JCS_RGB;
    jpeg_start_decompress(&cinfo);
    if (cinfo.output_width == 0 || cinfo.output_height == 0 || cinfo.output_width > 4096 || cinfo.output_height > 4096) {
        jpeg_destroy_decompress(&cinfo);
        return false;
    }
    out.width = static_cast<int>(cinfo.output_width);
    out.height = static_cast<int>(cinfo.output_height);
    out.pixels.resize(static_cast<size_t>(out.width) * out.height * 4);
    row_buf.resize(static_cast<size_t>(out.width) * cinfo.output_components);
    uint8_t *rp = row_buf.data();

    while (cinfo.output_scanline < cinfo.output_height) {
        int y = static_cast<int>(cinfo.output_scanline);
        jpeg_read_scanlines(&cinfo, &rp, 1);
        uint8_t *dst = out.pixels.data() + static_cast<size_t>(y) * out.width * 4;
        for (int x = 0; x < out.width; x++) {
            dst[x * 4 + 0] = row_buf[x * 3 + 0];
            dst[x * 4 + 1] = row_buf[x * 3 + 1];
            dst[x * 4 + 2] = row_buf[x * 3 + 2];
            dst[x * 4 + 3] = 255;
        }
    }
    jpeg_finish_decompress(&cinfo);
    jpeg_destroy_decompress(&cinfo);
    return true;
}

}

bool ImageUtils::readFileBytes(const std::string &path, std::vector<uint8_t> &out) {
    out.clear();
    SceUID fd = sceIoOpen(path.c_str(), SCE_O_RDONLY, 0);
    if (fd < 0) return false;
    SceOff sz = sceIoLseek(fd, 0, SCE_SEEK_END);
    sceIoLseek(fd, 0, SCE_SEEK_SET);
    if (sz <= 0 || sz > 32 * 1024 * 1024) {
        sceIoClose(fd);
        return false;
    }
    out.resize(static_cast<size_t>(sz));
    size_t total = 0;
    while (total < out.size()) {
        SceSSize rd = sceIoRead(fd, out.data() + total, static_cast<SceSize>(out.size() - total));
        if (rd <= 0) break;
        total += static_cast<size_t>(rd);
    }
    sceIoClose(fd);
    return total == out.size();
}

bool ImageUtils::writeFileBytes(const std::string &path, const void *data, size_t size) {
    SceUID fd = sceIoOpen(path.c_str(), SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fd < 0) return false;
    size_t total = 0;
    const uint8_t *ptr = static_cast<const uint8_t *>(data);
    while (total < size) {
        SceSSize wr = sceIoWrite(fd, ptr + total, static_cast<SceSize>(size - total));
        if (wr <= 0) {
            sceIoClose(fd);
            return false;
        }
        total += static_cast<size_t>(wr);
    }
    sceIoClose(fd);
    return true;
}

bool ImageUtils::decodeImageFromMemory(const uint8_t *data, size_t size, RgbaImage &out) {
    if (!data || size < 8) return false;
    if (decodePng(data, size, out)) return true;
    return decodeJpeg(data, size, out);
}

bool ImageUtils::decodeImageFromFile(const std::string &path, RgbaImage &out) {
    std::vector<uint8_t> raw;
    if (!readFileBytes(path, raw)) return false;
    return decodeImageFromMemory(raw.data(), raw.size(), out);
}

RgbaImage ImageUtils::resizeRgba(const RgbaImage &src, int dst_w, int dst_h, bool cover_crop) {
    RgbaImage dst;
    if (src.width <= 0 || src.height <= 0 || dst_w <= 0 || dst_h <= 0) return dst;
    dst.width = dst_w;
    dst.height = dst_h;
    dst.pixels.resize(static_cast<size_t>(dst_w) * dst_h * 4);

    if (src.width == dst_w && src.height == dst_h) {
        dst.pixels = src.pixels;
        return dst;
    }

    float src_aspect = static_cast<float>(src.width) / static_cast<float>(src.height);
    float dst_aspect = static_cast<float>(dst_w) / static_cast<float>(dst_h);

    float crop_x = 0.0f;
    float crop_y = 0.0f;
    float crop_w = static_cast<float>(src.width);
    float crop_h = static_cast<float>(src.height);

    if (cover_crop) {
        if (src_aspect > dst_aspect) {
            crop_w = crop_h * dst_aspect;
            crop_x = (static_cast<float>(src.width) - crop_w) * 0.5f;
        } else if (src_aspect < dst_aspect) {
            crop_h = crop_w / dst_aspect;
            crop_y = (static_cast<float>(src.height) - crop_h) * 0.5f;
        }
    }

    for (int y = 0; y < dst_h; y++) {
        float sy = crop_y + ((static_cast<float>(y) + 0.5f) / static_cast<float>(dst_h)) * crop_h - 0.5f;
        if (sy < 0.0f) sy = 0.0f;
        if (sy > static_cast<float>(src.height - 1)) sy = static_cast<float>(src.height - 1);
        int y0 = static_cast<int>(sy);
        int y1 = std::min(y0 + 1, src.height - 1);
        float fy = sy - static_cast<float>(y0);

        for (int x = 0; x < dst_w; x++) {
            float sx = crop_x + ((static_cast<float>(x) + 0.5f) / static_cast<float>(dst_w)) * crop_w - 0.5f;
            if (sx < 0.0f) sx = 0.0f;
            if (sx > static_cast<float>(src.width - 1)) sx = static_cast<float>(src.width - 1);
            int x0 = static_cast<int>(sx);
            int x1 = std::min(x0 + 1, src.width - 1);
            float fx = sx - static_cast<float>(x0);

            const uint8_t *p00 = &src.pixels[(y0 * src.width + x0) * 4];
            const uint8_t *p10 = &src.pixels[(y0 * src.width + x1) * 4];
            const uint8_t *p01 = &src.pixels[(y1 * src.width + x0) * 4];
            const uint8_t *p11 = &src.pixels[(y1 * src.width + x1) * 4];

            float w00 = (1.0f - fx) * (1.0f - fy);
            float w10 = fx * (1.0f - fy);
            float w01 = (1.0f - fx) * fy;
            float w11 = fx * fy;

            uint8_t *out_p = &dst.pixels[(y * dst_w + x) * 4];
            for (int c = 0; c < 4; c++) {
                float val = p00[c] * w00 + p10[c] * w10 + p01[c] * w01 + p11[c] * w11 + 0.5f;
                out_p[c] = clampByte(static_cast<int>(val));
            }
        }
    }
    return dst;
}

bool ImageUtils::encodeIndexedPng8(const RgbaImage &src, std::vector<uint8_t> &out_png) {
    out_png.clear();
    if (src.width <= 0 || src.height <= 0 || src.pixels.size() < static_cast<size_t>(src.width) * src.height * 4) {
        return false;
    }

    size_t total_px = static_cast<size_t>(src.width) * src.height;
    std::unordered_map<uint32_t, uint32_t> hist;
    hist.reserve(4096);
    size_t step = total_px > 120000 ? 2 : 1;

    for (size_t i = 0; i < total_px; i += step) {
        const uint8_t *p = &src.pixels[i * 4];
        uint32_t key;
        if (p[3] < 12) {
            key = 0;
        } else {
            uint8_t r = p[0] & 0xF8;
            uint8_t g = p[1] & 0xF8;
            uint8_t b = p[2] & 0xF8;
            uint8_t a = p[3] & 0xF0;
            key = (static_cast<uint32_t>(r) << 24) | (static_cast<uint32_t>(g) << 16) |
                  (static_cast<uint32_t>(b) << 8) | static_cast<uint32_t>(a);
        }
        hist[key]++;
    }

    std::vector<ColorBucket> buckets;
    buckets.reserve(hist.size());
    for (const auto &kv : hist) {
        ColorBucket b;
        b.r = static_cast<uint8_t>((kv.first >> 24) & 0xFF);
        b.g = static_cast<uint8_t>((kv.first >> 16) & 0xFF);
        b.b = static_cast<uint8_t>((kv.first >> 8) & 0xFF);
        b.a = static_cast<uint8_t>(kv.first & 0xFF);
        b.count = kv.second;
        buckets.push_back(b);
    }

    struct PalRgba { uint8_t r, g, b, a; };
    std::vector<PalRgba> palette;

    if (buckets.empty()) {
        palette.push_back({0, 0, 0, 255});
    } else if (buckets.size() <= 256) {
        for (const auto &b : buckets) {
            palette.push_back({b.r, b.g, b.b, b.a});
        }
    } else {
        std::vector<ColorBox> boxes;
        ColorBox root{0, buckets.size(), 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        updateBoxBounds(root, buckets);
        boxes.push_back(root);

        while (boxes.size() < 256) {
            int best = -1;
            int best_span = 0;
            for (size_t i = 0; i < boxes.size(); i++) {
                if (boxes[i].end - boxes[i].start > 1 && boxes[i].max_span > best_span) {
                    best_span = boxes[i].max_span;
                    best = static_cast<int>(i);
                }
            }
            if (best < 0 || best_span == 0) break;

            ColorBox cur = boxes[best];
            boxes[best] = boxes.back();
            boxes.pop_back();

            int axis = cur.split_axis;
            std::sort(buckets.begin() + cur.start, buckets.begin() + cur.end,
                      [axis](const ColorBucket &x, const ColorBucket &y) {
                          if (axis == 0) return x.r < y.r;
                          if (axis == 1) return x.g < y.g;
                          if (axis == 2) return x.b < y.b;
                          return x.a < y.a;
                      });
            size_t mid = cur.start + (cur.end - cur.start) / 2;
            ColorBox b1{cur.start, mid, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
            ColorBox b2{mid, cur.end, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
            updateBoxBounds(b1, buckets);
            updateBoxBounds(b2, buckets);
            boxes.push_back(b1);
            boxes.push_back(b2);
        }

        for (const auto &box : boxes) {
            uint64_t sr = 0, sg = 0, sb = 0, sa = 0, wt = 0;
            for (size_t i = box.start; i < box.end; i++) {
                uint64_t w = buckets[i].count;
                sr += buckets[i].r * w;
                sg += buckets[i].g * w;
                sb += buckets[i].b * w;
                sa += buckets[i].a * w;
                wt += w;
            }
            if (wt == 0) wt = 1;
            palette.push_back({
                clampByte(static_cast<int>(sr / wt)),
                clampByte(static_cast<int>(sg / wt)),
                clampByte(static_cast<int>(sb / wt)),
                clampByte(static_cast<int>(sa / wt))
            });
        }
    }

    std::unordered_map<uint32_t, uint8_t> lut;
    lut.reserve(4096);
    std::vector<uint8_t> indices(total_px);

    for (size_t i = 0; i < total_px; i++) {
        const uint8_t *p = &src.pixels[i * 4];
        uint32_t key = (static_cast<uint32_t>(p[0] >> 3) << 15) |
                       (static_cast<uint32_t>(p[1] >> 3) << 10) |
                       (static_cast<uint32_t>(p[2] >> 3) << 5) |
                       static_cast<uint32_t>(p[3] >> 4);
        auto it = lut.find(key);
        if (it != lut.end()) {
            indices[i] = it->second;
            continue;
        }
        int best_d = 0x7FFFFFFF;
        uint8_t best_idx = 0;
        for (size_t j = 0; j < palette.size(); j++) {
            int dr = static_cast<int>(p[0]) - static_cast<int>(palette[j].r);
            int dg = static_cast<int>(p[1]) - static_cast<int>(palette[j].g);
            int db = static_cast<int>(p[2]) - static_cast<int>(palette[j].b);
            int da = static_cast<int>(p[3]) - static_cast<int>(palette[j].a);
            int d = dr * dr + dg * dg + db * db + da * da * 2;
            if (d < best_d) {
                best_d = d;
                best_idx = static_cast<uint8_t>(j);
                if (d == 0) break;
            }
        }
        lut[key] = best_idx;
        indices[i] = best_idx;
    }

    png_structp png_ptr = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    if (!png_ptr) return false;
    png_infop info_ptr = png_create_info_struct(png_ptr);
    if (!info_ptr) {
        png_destroy_write_struct(&png_ptr, nullptr);
        return false;
    }
    if (setjmp(png_jmpbuf(png_ptr))) {
        png_destroy_write_struct(&png_ptr, &info_ptr);
        return false;
    }

    png_set_write_fn(png_ptr, &out_png, pngMemWriteCb, pngMemFlushCb);
    png_set_IHDR(png_ptr, info_ptr, static_cast<png_uint_32>(src.width), static_cast<png_uint_32>(src.height),
                 8, PNG_COLOR_TYPE_PALETTE, PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);

    std::vector<png_color> plte(palette.size());
    std::vector<png_byte> trns(palette.size());
    bool has_alpha = false;
    for (size_t i = 0; i < palette.size(); i++) {
        plte[i].red = palette[i].r;
        plte[i].green = palette[i].g;
        plte[i].blue = palette[i].b;
        trns[i] = palette[i].a;
        if (palette[i].a < 255) has_alpha = true;
    }
    png_set_PLTE(png_ptr, info_ptr, plte.data(), static_cast<int>(plte.size()));
    if (has_alpha) {
        png_set_tRNS(png_ptr, info_ptr, trns.data(), static_cast<int>(trns.size()), nullptr);
    }
    png_write_info(png_ptr, info_ptr);

    std::vector<png_bytep> row_ptrs(src.height);
    for (int y = 0; y < src.height; y++) {
        row_ptrs[y] = indices.data() + static_cast<size_t>(y) * src.width;
    }
    png_write_image(png_ptr, row_ptrs.data());
    png_write_end(png_ptr, nullptr);
    png_destroy_write_struct(&png_ptr, &info_ptr);
    return !out_png.empty();
}

bool ImageUtils::writeIndexedPng8(const std::string &path, const RgbaImage &src) {
    std::vector<uint8_t> png;
    if (!encodeIndexedPng8(src, png)) return false;
    return writeFileBytes(path, png.data(), png.size());
}

bool ImageUtils::convertAndSaveLiveAreaAsset(const uint8_t *data, size_t size, const std::string &dst_path, int target_w, int target_h, bool cover_crop) {
    RgbaImage decoded;
    if (!decodeImageFromMemory(data, size, decoded)) return false;
    RgbaImage resized = resizeRgba(decoded, target_w, target_h, cover_crop);
    if (resized.pixels.empty()) return false;
    return writeIndexedPng8(dst_path, resized);
}

namespace {

uint32_t fnv1aHash(const std::string &s) {
    uint32_t h = 2166136261U;
    for (unsigned char c : s) {
        h ^= c;
        h *= 16777619U;
    }
    return h;
}

void hsvToRgb(float h_deg, float s, float v, uint8_t &or_c, uint8_t &og_c, uint8_t &ob_c) {
    float h = std::fmod(h_deg, 360.0f);
    if (h < 0.0f) h += 360.0f;
    float c = v * s;
    float x = c * (1.0f - std::fabs(std::fmod(h / 60.0f, 2.0f) - 1.0f));
    float m = v - c;
    float r = 0.0f, g = 0.0f, b = 0.0f;
    if (h < 60.0f) { r = c; g = x; }
    else if (h < 120.0f) { r = x; g = c; }
    else if (h < 180.0f) { g = c; b = x; }
    else if (h < 240.0f) { g = x; b = c; }
    else if (h < 300.0f) { r = x; b = c; }
    else { r = c; b = x; }
    or_c = clampByte(static_cast<int>((r + m) * 255.0f));
    og_c = clampByte(static_cast<int>((g + m) * 255.0f));
    ob_c = clampByte(static_cast<int>((b + m) * 255.0f));
}

inline void blendPixelRgba(RgbaImage &img, int x, int y, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (x < 0 || y < 0 || x >= img.width || y >= img.height || a == 0) return;
    size_t off = (static_cast<size_t>(y) * img.width + x) * 4;
    float al = static_cast<float>(a) / 255.0f;
    float inv = 1.0f - al;
    img.pixels[off + 0] = clampByte(static_cast<int>(img.pixels[off + 0] * inv + r * al));
    img.pixels[off + 1] = clampByte(static_cast<int>(img.pixels[off + 1] * inv + g * al));
    img.pixels[off + 2] = clampByte(static_cast<int>(img.pixels[off + 2] * inv + b * al));
    img.pixels[off + 3] = 255;
}

void drawGlossOrb(RgbaImage &img, float cx, float cy, float rad, uint8_t cr, uint8_t cg, uint8_t cb, float intensity) {
    int x0 = std::max(0, static_cast<int>(cx - rad - 2.0f));
    int x1 = std::min(img.width - 1, static_cast<int>(cx + rad + 2.0f));
    int y0 = std::max(0, static_cast<int>(cy - rad - 2.0f));
    int y1 = std::min(img.height - 1, static_cast<int>(cy + rad + 2.0f));
    float rad2 = rad * rad;
    for (int y = y0; y <= y1; y++) {
        float dy = static_cast<float>(y) - cy;
        float dy2 = dy * dy;
        for (int x = x0; x <= x1; x++) {
            float dx = static_cast<float>(x) - cx;
            float d2 = dx * dx + dy2;
            if (d2 <= rad2) {
                float dist = std::sqrt(d2);
                float t = dist / rad;
                float rim = t * t * t * 0.85f;
                float core = (1.0f - t) * 0.28f;
                float sdx = (static_cast<float>(x) - (cx - rad * 0.34f)) / (rad * 0.36f);
                float sdy = (static_cast<float>(y) - (cy - rad * 0.34f)) / (rad * 0.26f);
                float sp = std::max(0.0f, 1.0f - (sdx * sdx + sdy * sdy));
                sp = sp * sp;
                float aa = std::min(1.0f, std::max(0.0f, (rad - dist) * 0.75f));
                uint8_t al = clampByte(static_cast<int>((rim + core + sp * 0.65f) * intensity * aa * 255.0f));
                uint8_t pr = clampByte(static_cast<int>(cr + sp * (255.0f - cr)));
                uint8_t pg = clampByte(static_cast<int>(cg + sp * (255.0f - cg)));
                uint8_t pb = clampByte(static_cast<int>(cb + sp * (255.0f - cb)));
                blendPixelRgba(img, x, y, pr, pg, pb, al);
            }
        }
    }
}

struct SwatchRgb {
    uint8_t r;
    uint8_t g;
    uint8_t b;
};

constexpr int kBgSwatchCount = 20;

const SwatchRgb kBgSwatches[kBgSwatchCount] = {
    {  0, 210, 255},
    { 32, 118, 255},
    { 88,  76, 255},
    {156,  68, 255},
    {232,  58, 214},
    {238,  48,  82},
    {255, 102,  48},
    {255, 178,  32},
    {146, 228,  42},
    { 26, 216, 126},
    { 18, 208, 198},
    { 92, 192, 255},
    {255, 108, 168},
    {255, 152,  84},
    {  0, 236, 208},
    {202, 124, 255},
    { 96, 242, 176},
    {164, 184, 212},
    { 64,  78, 104},
    {235, 212, 164}
};

}

int ImageUtils::getBgColorCount() {
    return kBgSwatchCount;
}

void ImageUtils::getBgColorRgb(int color_idx, uint8_t &r, uint8_t &g, uint8_t &b) {
    if (color_idx >= 1 && color_idx <= kBgSwatchCount) {
        r = kBgSwatches[color_idx - 1].r;
        g = kBgSwatches[color_idx - 1].g;
        b = kBgSwatches[color_idx - 1].b;
    } else {
        r = 0;
        g = 210;
        b = 255;
    }
}

RgbaImage ImageUtils::generateColorfulArt(const std::string &seed, GameType type, int width, int height, bool is_icon, int color_idx) {
    RgbaImage img;
    if (width <= 0 || height <= 0) return img;
    img.width = width;
    img.height = height;
    img.pixels.resize(static_cast<size_t>(width) * height * 4);

    uint32_t h = fnv1aHash(seed.empty() ? "BUBBLIX" : seed);
    bool custom_col = (color_idx >= 1 && color_idx <= kBgSwatchCount);

    uint8_t c1r, c1g, c1b, c2r, c2g, c2b, c3r, c3g, c3b;
    float base_hue = 195.0f + static_cast<float>(h % 60U);
    if (custom_col) {
        const SwatchRgb &sw = kBgSwatches[color_idx - 1];
        c1r = clampByte(static_cast<int>(sw.r * 0.22f + 10.0f));
        c1g = clampByte(static_cast<int>(sw.g * 0.22f + 12.0f));
        c1b = clampByte(static_cast<int>(sw.b * 0.22f + 18.0f));
        c2r = clampByte(static_cast<int>(sw.r * 0.56f + 14.0f));
        c2g = clampByte(static_cast<int>(sw.g * 0.56f + 16.0f));
        c2b = clampByte(static_cast<int>(sw.b * 0.56f + 22.0f));
        c3r = clampByte(static_cast<int>(sw.r * 0.85f + 38.0f));
        c3g = clampByte(static_cast<int>(sw.g * 0.85f + 38.0f));
        c3b = clampByte(static_cast<int>(sw.b * 0.85f + 38.0f));
    } else {
        if (type == GameType::PS1_PBP) {
            base_hue = 335.0f + static_cast<float>(h % 65U);
        } else if (type == GameType::PSP_HOMEBREW) {
            base_hue = 258.0f + static_cast<float>(h % 62U);
        } else if (type == GameType::PSP_PSN) {
            base_hue = 160.0f + static_cast<float>(h % 55U);
        }
        float hue2 = base_hue + 48.0f + static_cast<float>((h >> 8) % 35U);
        float hue3 = base_hue + 115.0f + static_cast<float>((h >> 16) % 40U);
        hsvToRgb(base_hue, 0.78f, 0.42f, c1r, c1g, c1b);
        hsvToRgb(hue2, 0.85f, 0.52f, c2r, c2g, c2b);
        hsvToRgb(hue3, 0.82f, 0.88f, c3r, c3g, c3b);
    }

    float inv_w = 1.0f / static_cast<float>(std::max(1, width - 1));
    float inv_h = 1.0f / static_cast<float>(std::max(1, height - 1));

    for (int y = 0; y < height; y++) {
        float ny = static_cast<float>(y) * inv_h;
        for (int x = 0; x < width; x++) {
            float nx = static_cast<float>(x) * inv_w;
            float mix_t = nx * 0.55f + ny * 0.45f;
            float dx = nx - 0.5f;
            float dy = ny - 0.5f;
            float vig = std::max(0.62f, 1.05f - (dx * dx + dy * dy) * 0.65f);
            float rr = (c1r * (1.0f - mix_t) + c2r * mix_t) * vig;
            float gg = (c1g * (1.0f - mix_t) + c2g * mix_t) * vig;
            float bb = (c1b * (1.0f - mix_t) + c2b * mix_t) * vig;
            size_t off = (static_cast<size_t>(y) * width + x) * 4;
            img.pixels[off + 0] = clampByte(static_cast<int>(rr));
            img.pixels[off + 1] = clampByte(static_cast<int>(gg));
            img.pixels[off + 2] = clampByte(static_cast<int>(bb));
            img.pixels[off + 3] = 255;
        }
    }

    float min_dim = static_cast<float>(std::min(width, height));
    if (is_icon) {
        uint8_t orb_r = c3r, orb_g = c3g, orb_b = c3b;
        if (!custom_col) {
            hsvToRgb(base_hue + 15.0f, 0.80f, 0.96f, orb_r, orb_g, orb_b);
        }
        drawGlossOrb(img, width * 0.5f, height * 0.5f, min_dim * 0.40f, orb_r, orb_g, orb_b, 0.90f);
        drawGlossOrb(img, width * 0.28f, height * 0.26f, min_dim * 0.18f, c3r, c3g, c3b, 0.50f);
        for (int y = 0; y < height; y++) {
            float dy = static_cast<float>(y) - height * 0.5f;
            for (int x = 0; x < width; x++) {
                float dx = static_cast<float>(x) - width * 0.5f;
                float d = std::sqrt(dx * dx + dy * dy);
                float ring_r = min_dim * 0.42f;
                if (std::fabs(d - ring_r) <= 2.2f) {
                    float aa = 1.0f - std::fabs(d - ring_r) / 2.2f;
                    blendPixelRgba(img, x, y, 220, 248, 255, clampByte(static_cast<int>(aa * 185.0f)));
                }
            }
        }
    } else {
        for (int i = 0; i < 4; i++) {
            uint32_t oh = fnv1aHash(seed + std::to_string(i));
            float cx = width * (0.12f + static_cast<float>(oh % 76U) * 0.01f);
            float cy = height * (0.16f + static_cast<float>((oh >> 8) % 68U) * 0.01f);
            float rad = min_dim * (0.16f + static_cast<float>((oh >> 16) % 22U) * 0.01f);
            uint8_t or_c, og_c, ob_c;
            if (custom_col) {
                const SwatchRgb &sw = kBgSwatches[color_idx - 1];
                float boost = 0.78f + 0.08f * static_cast<float>(i);
                or_c = clampByte(static_cast<int>(sw.r * boost + 28.0f * (i % 2)));
                og_c = clampByte(static_cast<int>(sw.g * boost + 28.0f * (i % 2)));
                ob_c = clampByte(static_cast<int>(sw.b * boost + 28.0f * (i % 2)));
            } else {
                hsvToRgb(base_hue + i * 32.0f, 0.85f, 0.95f, or_c, og_c, ob_c);
            }
            drawGlossOrb(img, cx, cy, rad, or_c, og_c, ob_c, 0.48f);
        }
    }

    return img;
}

RgbaImage ImageUtils::composeStartupCard(const std::string &seed, GameType type, const uint8_t *icon_data, size_t icon_size, int dst_w, int dst_h, int color_idx) {
    RgbaImage card = generateColorfulArt(seed, type, dst_w, dst_h, false, color_idx);
    if (card.pixels.empty()) return card;

    uint8_t br = 190, bg = 240, bb = 255;
    if (color_idx >= 1 && color_idx <= kBgSwatchCount) {
        getBgColorRgb(color_idx, br, bg, bb);
        br = clampByte(static_cast<int>(br * 0.75f + 64.0f));
        bg = clampByte(static_cast<int>(bg * 0.75f + 64.0f));
        bb = clampByte(static_cast<int>(bb * 0.75f + 64.0f));
    }

    for (int y = 0; y < dst_h; y++) {
        for (int x = 0; x < dst_w; x++) {
            if (x < 3 || x >= dst_w - 3 || y < 3 || y >= dst_h - 3) {
                blendPixelRgba(card, x, y, br, bg, bb, 180);
            }
        }
    }

    RgbaImage icon_dec;
    if (icon_data && icon_size >= 8 && decodeImageFromMemory(icon_data, icon_size, icon_dec)) {
        float max_w = dst_w * 0.78f;
        float max_h = dst_h * 0.74f;
        float sx = max_w / static_cast<float>(icon_dec.width);
        float sy = max_h / static_cast<float>(icon_dec.height);
        float sc = std::min(sx, sy);
        int iw = std::max(16, static_cast<int>(icon_dec.width * sc));
        int ih = std::max(16, static_cast<int>(icon_dec.height * sc));
        RgbaImage icon_scaled = resizeRgba(icon_dec, iw, ih, false);
        int ox = (dst_w - iw) / 2;
        int oy = (dst_h - ih) / 2;

        for (int y = std::max(0, oy - 3); y < std::min(dst_h, oy + ih + 6); y++) {
            for (int x = std::max(0, ox - 3); x < std::min(dst_w, ox + iw + 6); x++) {
                if (x >= ox + 3 && x < ox + iw + 3 && y >= oy + 3 && y < oy + ih + 3) {
                    blendPixelRgba(card, x, y, 4, 8, 16, 110);
                }
            }
        }

        for (int y = 0; y < ih; y++) {
            for (int x = 0; x < iw; x++) {
                const uint8_t *sp = &icon_scaled.pixels[(static_cast<size_t>(y) * iw + x) * 4];
                blendPixelRgba(card, ox + x, oy + y, sp[0], sp[1], sp[2], sp[3]);
            }
        }
    }

    return card;
}

void ImageUtils::applyIconFrame(RgbaImage &img, int frame_style) {
    if (frame_style <= 0 || img.width <= 0 || img.height <= 0 || img.pixels.empty()) return;
    int w = img.width;
    int h = img.height;
    float cx = static_cast<float>(w) * 0.5f;
    float cy = static_cast<float>(h) * 0.5f;
    float outer_r = static_cast<float>(std::min(w, h)) * 0.495f;
    float border_w = static_cast<float>(std::min(w, h)) * 0.055f;
    uint8_t r1 = 0, g1 = 215, b1 = 255;
    uint8_t r2 = 24, g2 = 110, b2 = 220;
    if (frame_style == 2) {
        r1 = 255; g1 = 212; b1 = 78;
        r2 = 212; g2 = 138; b2 = 24;
    } else if (frame_style == 3) {
        r1 = 70; g1 = 192; b1 = 255;
        r2 = 18; g2 = 64; b2 = 185;
    } else if (frame_style == 4) {
        r1 = 255; g1 = 160; b1 = 56;
        r2 = 210; g2 = 58; b2 = 44;
    }

    if (frame_style == 3 || frame_style == 4) {
        for (int y = 0; y < h; y++) {
            float fy = static_cast<float>(y) / static_cast<float>(std::max(1, h - 1));
            for (int x = 0; x < w; x++) {
                float fx = static_cast<float>(x) / static_cast<float>(std::max(1, w - 1));
                float t = fx * 0.5f + fy * 0.5f;
                int edge = std::min(std::min(x, w - 1 - x), std::min(y, h - 1 - y));
                if (edge < 6) {
                    uint8_t cr = clampByte(static_cast<int>(r1 * (1.0f - t) + r2 * t));
                    uint8_t cg = clampByte(static_cast<int>(g1 * (1.0f - t) + g2 * t));
                    uint8_t cb = clampByte(static_cast<int>(b1 * (1.0f - t) + b2 * t));
                    uint8_t a = (edge < 4) ? 238 : 140;
                    blendPixelRgba(img, x, y, cr, cg, cb, a);
                }
            }
        }
        int bar_h = std::max(16, h / 6);
        for (int y = h - bar_h; y < h; y++) {
            uint8_t a = static_cast<uint8_t>(165 - ((h - y) * 35 / bar_h));
            for (int x = 0; x < w; x++) {
                blendPixelRgba(img, x, y, 8, 14, 26, a);
            }
        }
        return;
    }

    for (int y = 0; y < h; y++) {
        float dy = static_cast<float>(y) + 0.5f - cy;
        for (int x = 0; x < w; x++) {
            float dx = static_cast<float>(x) + 0.5f - cx;
            float d = std::sqrt(dx * dx + dy * dy);
            float dist_in = outer_r - d;
            if (dist_in >= 0.0f && dist_in <= border_w + 1.5f) {
                float t = (static_cast<float>(x) / static_cast<float>(std::max(1, w)) +
                           static_cast<float>(y) / static_cast<float>(std::max(1, h))) * 0.5f;
                uint8_t cr = clampByte(static_cast<int>(r1 * (1.0f - t) + r2 * t));
                uint8_t cg = clampByte(static_cast<int>(g1 * (1.0f - t) + g2 * t));
                uint8_t cb = clampByte(static_cast<int>(b1 * (1.0f - t) + b2 * t));
                float alpha = 1.0f;
                if (dist_in < 1.5f) alpha = dist_in / 1.5f;
                else if (dist_in > border_w) alpha = std::max(0.0f, 1.0f - (dist_in - border_w) / 1.5f);
                blendPixelRgba(img, x, y, cr, cg, cb, clampByte(static_cast<int>(alpha * 240.0f)));
            }
        }
    }
}

bool ImageUtils::convertBoxartToIcon(const uint8_t *data, size_t size, const std::string &dst_path) {
    RgbaImage dec;
    if (!decodeImageFromMemory(data, size, dec)) return false;
    float aspect = static_cast<float>(dec.width) / static_cast<float>(std::max(1, dec.height));
    if (aspect >= 0.80f && aspect <= 1.25f) {
        RgbaImage r = resizeRgba(dec, 128, 128, true);
        return writeIndexedPng8(dst_path, r);
    }

    RgbaImage bg = resizeRgba(dec, 128, 128, true);
    for (size_t i = 0; i < bg.pixels.size(); i += 4) {
        bg.pixels[i + 0] = clampByte(static_cast<int>(bg.pixels[i + 0] * 0.28f + 6));
        bg.pixels[i + 1] = clampByte(static_cast<int>(bg.pixels[i + 1] * 0.28f + 10));
        bg.pixels[i + 2] = clampByte(static_cast<int>(bg.pixels[i + 2] * 0.28f + 18));
        bg.pixels[i + 3] = 255;
    }

    float s = std::min(118.0f / static_cast<float>(dec.width), 118.0f / static_cast<float>(dec.height));
    int fw = std::max(16, static_cast<int>(dec.width * s + 0.5f));
    int fh = std::max(16, static_cast<int>(dec.height * s + 0.5f));
    RgbaImage fg = resizeRgba(dec, fw, fh, false);
    int ox = (128 - fw) / 2;
    int oy = (128 - fh) / 2;
    for (int y = 0; y < fh; y++) {
        for (int x = 0; x < fw; x++) {
            const uint8_t *sp = &fg.pixels[(static_cast<size_t>(y) * fw + x) * 4];
            blendPixelRgba(bg, ox + x, oy + y, sp[0], sp[1], sp[2], sp[3]);
        }
    }
    return writeIndexedPng8(dst_path, bg);
}
