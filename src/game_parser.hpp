#pragma once

#include "types.hpp"
#include <cstdint>
#include <string>
#include <vector>

enum class AssetKind {
    ICON0 = 0,
    PIC0 = 1,
    PIC1 = 2
};

namespace GameParser {
    bool parseMetadata(const std::string &path, GameType hint_type, std::string &out_title, std::string &out_game_id, GameType &out_type);
    bool extractAsset(const std::string &path, GameType type, AssetKind kind, std::vector<uint8_t> &out_bytes);
    std::string makeFallbackGameId(const std::string &path);
    std::string normalizeGameId(const std::string &raw);
    bool isSkippablePbp(const std::string &path);
}
