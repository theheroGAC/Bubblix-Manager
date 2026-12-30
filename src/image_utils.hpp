#pragma once

#include "types.hpp"
#include <cstdint>
#include <string>
#include <vector>

struct RgbaImage {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> pixels;
};

namespace ImageUtils {
    bool readFileBytes(const std::string &path, std::vector<uint8_t> &out);
    bool writeFileBytes(const std::string &path, const void *data, size_t size);
    bool decodeImageFromMemory(const uint8_t *data, size_t size, RgbaImage &out);
    bool decodeImageFromFile(const std::string &path, RgbaImage &out);
    RgbaImage resizeRgba(const RgbaImage &src, int dst_w, int dst_h, bool cover_crop);
    int getBgColorCount();
    void getBgColorRgb(int color_idx, uint8_t &r, uint8_t &g, uint8_t &b);
    RgbaImage generateColorfulArt(const std::string &seed, GameType type, int width, int height, bool is_icon, int color_idx = 0);
    RgbaImage composeStartupCard(const std::string &seed, GameType type, const uint8_t *icon_data, size_t icon_size, int dst_w, int dst_h, int color_idx = 0);
    bool encodeIndexedPng8(const RgbaImage &src, std::vector<uint8_t> &out_png);
    bool writeIndexedPng8(const std::string &path, const RgbaImage &src);
    bool convertAndSaveLiveAreaAsset(const uint8_t *data, size_t size, const std::string &dst_path, int target_w, int target_h, bool cover_crop);
    bool convertBoxartToIcon(const uint8_t *data, size_t size, const std::string &dst_path);
    void applyIconFrame(RgbaImage &img, int frame_style);
}
