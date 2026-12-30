#include "settings.hpp"
#include "image_utils.hpp"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <psp2/io/devctl.h>
#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>

namespace {

const char *const kSettingsPath = "ux0:data/Bubblix/settings.cfg";
const char *const kFavoritesPath = "ux0:data/Bubblix/favorites.cfg";
const char *const kCustomDir = "ux0:data/Bubblix/custom";

std::string trimLine(const std::string &s) {
    size_t b = 0;
    while (b < s.size() && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) b++;
    size_t e = s.size();
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) e--;
    return s.substr(b, e - b);
}

std::string toLowerCopy(const std::string &s) {
    std::string r = s;
    for (char &c : r) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return r;
}

bool endsWithCi(const std::string &s, const char *suffix) {
    size_t sl = std::strlen(suffix);
    if (s.size() < sl) return false;
    return strncasecmp(s.c_str() + s.size() - sl, suffix, sl) == 0;
}

}

void AppSettings::load(AppSettingsData &out) {
    std::vector<uint8_t> raw;
    if (!ImageUtils::readFileBytes(kSettingsPath, raw)) return;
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
        if (k == "LANGUAGE") {
            int lv = std::atoi(v.c_str());
            if (lv >= 0 && lv <= 5) {
                out.language = lv;
                out.has_saved_lang = true;
            }
        } else if (k == "COVER_URL") {
            if (!v.empty()) {
                if (strcasecmp(v.c_str(), "https://raw.githubusercontent.com/ONElua/AdrenalineBubbleManager/master/Covers") == 0) {
                    out.cover_url = "https://raw.githubusercontent.com/Andiweli/HexFlow-Covers/main/Covers";
                } else {
                    out.cover_url = v;
                }
            }
        } else if (k == "FILTER_MODE") {
            int fv = std::atoi(v.c_str());
            if (fv >= 0 && fv <= 6) out.filter_mode = fv;
        } else if (k == "PART_FILTER") {
            int pv = std::atoi(v.c_str());
            if (pv >= 0 && pv <= 4) out.part_filter = pv;
        } else if (k == "SORT_MODE") {
            int sv = std::atoi(v.c_str());
            if (sv >= 0 && sv <= 5) out.sort_mode = sv;
        } else if (k == "CHECK_UPDATES") {
            out.auto_check_updates = (std::atoi(v.c_str()) != 0);
        }
    }
}

void AppSettings::save(const AppSettingsData &data) {
    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir("ux0:data/Bubblix", 0777);
    std::string content;
    content += "LANGUAGE=" + std::to_string(data.language) + "\n";
    content += "COVER_URL=" + data.cover_url + "\n";
    content += "FILTER_MODE=" + std::to_string(data.filter_mode) + "\n";
    content += "PART_FILTER=" + std::to_string(data.part_filter) + "\n";
    content += "SORT_MODE=" + std::to_string(data.sort_mode) + "\n";
    content += "CHECK_UPDATES=" + std::string(data.auto_check_updates ? "1" : "0") + "\n";
    ImageUtils::writeFileBytes(kSettingsPath, content.data(), content.size());
}

void AppSettings::loadFavorites(std::unordered_set<std::string> &out_paths) {
    out_paths.clear();
    std::vector<uint8_t> raw;
    if (!ImageUtils::readFileBytes(kFavoritesPath, raw)) return;
    std::string text(reinterpret_cast<const char *>(raw.data()), raw.size());
    size_t pos = 0;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos);
        if (nl == std::string::npos) nl = text.size();
        std::string line = trimLine(text.substr(pos, nl - pos));
        pos = nl + 1;
        if (!line.empty()) {
            out_paths.insert(toLowerCopy(line));
        }
    }
}

void AppSettings::saveFavorites(const std::vector<GameEntry> &games) {
    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir("ux0:data/Bubblix", 0777);
    std::string out;
    for (const auto &g : games) {
        if (g.favorite && !g.path.empty()) {
            out += g.path + "\n";
        }
    }
    ImageUtils::writeFileBytes(kFavoritesPath, out.data(), out.size());
}

std::vector<std::string> AppSettings::listCustomImages() {
    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir("ux0:data/Bubblix", 0777);
    sceIoMkdir(kCustomDir, 0777);
    std::vector<std::string> files;
    SceUID dfd = sceIoDopen(kCustomDir);
    if (dfd < 0) return files;
    SceIoDirent ent;
    std::memset(&ent, 0, sizeof(ent));
    while (sceIoDread(dfd, &ent) > 0) {
        if (!SCE_S_ISDIR(ent.d_stat.st_mode) && ent.d_name[0] != '.') {
            std::string name(ent.d_name);
            if (endsWithCi(name, ".png") || endsWithCi(name, ".jpg") || endsWithCi(name, ".jpeg")) {
                files.push_back(std::move(name));
            }
        }
        std::memset(&ent, 0, sizeof(ent));
    }
    sceIoDclose(dfd);
    std::sort(files.begin(), files.end(), [](const std::string &a, const std::string &b) {
        return strcasecmp(a.c_str(), b.c_str()) < 0;
    });
    return files;
}

std::vector<PartitionSpaceInfo> AppSettings::queryPartitionSpaces() {
    static const char *const kParts[4] = {"ux0:", "uma0:", "imc0:", "xmc0:"};
    std::vector<PartitionSpaceInfo> res;
    res.reserve(4);
    for (int i = 0; i < 4; i++) {
        PartitionSpaceInfo ps;
        ps.partition = kParts[i];
        SceIoDevInfo info;
        std::memset(&info, 0, sizeof(info));
        if (sceIoDevctl(kParts[i], 0x3001, nullptr, 0, &info, sizeof(info)) >= 0 && info.max_size > 0) {
            ps.mounted = true;
            ps.total_bytes = static_cast<uint64_t>(info.max_size);
            ps.free_bytes = static_cast<uint64_t>(info.free_size);
        }
        res.push_back(std::move(ps));
    }
    return res;
}
