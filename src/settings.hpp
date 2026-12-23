#pragma once

#include "types.hpp"
#include <cstdint>
#include <string>
#include <unordered_set>
#include <vector>

struct AppSettingsData {
    bool has_saved_lang = false;
    int language = 0;
    std::string cover_url = "https://raw.githubusercontent.com/ONElua/AdrenalineBubbleManager/master/Covers";
    int filter_mode = 0;
    int part_filter = 0;
    int sort_mode = 0;
    bool auto_check_updates = true;
};

struct PartitionSpaceInfo {
    std::string partition;
    bool mounted = false;
    uint64_t free_bytes = 0;
    uint64_t total_bytes = 0;
};

namespace AppSettings {
    void load(AppSettingsData &out);
    void save(const AppSettingsData &data);
    void loadFavorites(std::unordered_set<std::string> &out_paths);
    void saveFavorites(const std::vector<GameEntry> &games);
    std::vector<std::string> listCustomImages();
    std::vector<PartitionSpaceInfo> queryPartitionSpaces();
}
