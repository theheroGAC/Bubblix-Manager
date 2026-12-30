#include "scanner.hpp"
#include "game_parser.hpp"
#include "i18n.hpp"
#include "sfo_writer.hpp"
#include <algorithm>
#include <cstring>
#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <unordered_map>

namespace {

const char *const kCachePath = "ux0:data/Bubblix/library_cache.bin";
constexpr uint32_t kCacheMagic = 0x584C4242U;
constexpr uint32_t kCacheVersion = 2U;

const char *const kPartitions[] = {"ux0:", "uma0:", "imc0:", "xmc0:"};

bool endsWithCi(const std::string &s, const char *suffix) {
    size_t sl = std::strlen(suffix);
    if (s.size() < sl) return false;
    return strncasecmp(s.c_str() + s.size() - sl, suffix, sl) == 0;
}

bool equalsCi(const std::string &a, const char *b) {
    return strcasecmp(a.c_str(), b) == 0;
}

std::string toLowerPath(const std::string &s) {
    std::string r = s;
    for (char &c : r) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return r;
}

uint32_t readBootU32(const uint8_t *p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

int64_t dateTimeToInt64(const SceDateTime &dt) {
    int64_t v = dt.year;
    v = v * 13 + dt.month;
    v = v * 32 + dt.day;
    v = v * 25 + dt.hour;
    v = v * 61 + dt.minute;
    v = v * 61 + dt.second;
    return v;
}

void writeU32(std::vector<uint8_t> &buf, uint32_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
}

void writeU64(std::vector<uint8_t> &buf, uint64_t v) {
    writeU32(buf, static_cast<uint32_t>(v & 0xFFFFFFFFULL));
    writeU32(buf, static_cast<uint32_t>((v >> 32) & 0xFFFFFFFFULL));
}

void writeStr(std::vector<uint8_t> &buf, const std::string &s) {
    uint32_t len = static_cast<uint32_t>(s.size());
    writeU32(buf, len);
    buf.insert(buf.end(), s.begin(), s.end());
}

bool readU32(const uint8_t *data, size_t size, size_t &off, uint32_t &out) {
    if (off + 4 > size) return false;
    out = static_cast<uint32_t>(data[off]) |
          (static_cast<uint32_t>(data[off + 1]) << 8) |
          (static_cast<uint32_t>(data[off + 2]) << 16) |
          (static_cast<uint32_t>(data[off + 3]) << 24);
    off += 4;
    return true;
}

bool readU64(const uint8_t *data, size_t size, size_t &off, uint64_t &out) {
    uint32_t lo = 0, hi = 0;
    if (!readU32(data, size, off, lo) || !readU32(data, size, off, hi)) return false;
    out = static_cast<uint64_t>(lo) | (static_cast<uint64_t>(hi) << 32);
    return true;
}

bool readStr(const uint8_t *data, size_t size, size_t &off, std::string &out) {
    uint32_t len = 0;
    if (!readU32(data, size, off, len)) return false;
    if (len > 4096 || off + len > size) return false;
    out.assign(reinterpret_cast<const char *>(data + off), len);
    off += len;
    return true;
}

struct DiscoveredFile {
    std::string path;
    std::string partition;
    GameType hint_type;
    uint64_t size;
    int64_t mtime;
};

void collectFilesRecursive(const std::string &dir, const std::string &partition, bool iso_mode, int depth, std::vector<DiscoveredFile> &out) {
    if (depth > 8) return;
    SceUID dfd = sceIoDopen(dir.c_str());
    if (dfd < 0) return;

    SceIoDirent ent;
    std::memset(&ent, 0, sizeof(ent));
    while (sceIoDread(dfd, &ent) > 0) {
        if (ent.d_name[0] == '.' && (ent.d_name[1] == '\0' || (ent.d_name[1] == '.' && ent.d_name[2] == '\0'))) {
            std::memset(&ent, 0, sizeof(ent));
            continue;
        }
        std::string full = dir;
        if (!full.empty() && full.back() != '/' && full.back() != ':') full += '/';
        full += ent.d_name;

        if (SCE_S_ISDIR(ent.d_stat.st_mode)) {
            collectFilesRecursive(full, partition, iso_mode, depth + 1, out);
        } else {
            std::string name(ent.d_name);
            if (iso_mode) {
                if (endsWithCi(name, ".iso")) {
                    out.push_back({full, partition, GameType::PSP_ISO, static_cast<uint64_t>(ent.d_stat.st_size), dateTimeToInt64(ent.d_stat.st_mtime)});
                } else if (endsWithCi(name, ".cso")) {
                    out.push_back({full, partition, GameType::PSP_CSO, static_cast<uint64_t>(ent.d_stat.st_size), dateTimeToInt64(ent.d_stat.st_mtime)});
                } else if (endsWithCi(name, ".dax")) {
                    out.push_back({full, partition, GameType::PSP_DAX, static_cast<uint64_t>(ent.d_stat.st_size), dateTimeToInt64(ent.d_stat.st_mtime)});
                } else if (endsWithCi(name, ".zso")) {
                    out.push_back({full, partition, GameType::PSP_ZSO, static_cast<uint64_t>(ent.d_stat.st_size), dateTimeToInt64(ent.d_stat.st_mtime)});
                }
            } else {
                if (!equalsCi(name, "PBOOT.PBP") && endsWithCi(name, ".pbp")) {
                    out.push_back({full, partition, GameType::PSP_HOMEBREW, static_cast<uint64_t>(ent.d_stat.st_size), dateTimeToInt64(ent.d_stat.st_mtime)});
                }
            }
        }
        std::memset(&ent, 0, sizeof(ent));
    }
    sceIoDclose(dfd);
}

std::string trimLine(const std::string &s) {
    size_t b = 0;
    while (b < s.size() && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) b++;
    size_t e = s.size();
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) e--;
    return s.substr(b, e - b);
}

bool parseBubbleCfgFile(const std::string &path, BubbleConfig &cfg) {
    SceUID fd = sceIoOpen(path.c_str(), SCE_O_RDONLY, 0);
    if (fd < 0) return false;
    char buf[2048];
    int rd = static_cast<int>(sceIoRead(fd, buf, sizeof(buf) - 1));
    sceIoClose(fd);
    if (rd <= 0) return false;
    buf[rd] = '\0';

    std::string text(buf, static_cast<size_t>(rd));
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
        if (k == "TITLE_ID") cfg.title_id = v;
        else if (k == "GAME_ID") cfg.game_id = v;
        else if (k == "TITLE") cfg.title = v;
        else if (k == "PATH") cfg.game_path = v;
        else if (k == "TYPE") cfg.game_type = static_cast<GameType>(std::atoi(v.c_str()));
        else if (k == "UMD_DRIVER") cfg.umd_driver = std::atoi(v.c_str());
        else if (k == "BOOT_MODE") cfg.boot_mode = std::atoi(v.c_str());
        else if (k == "PLUGINS_GAME") cfg.plugins_game = (std::atoi(v.c_str()) != 0);
        else if (k == "PLUGINS_POPS") cfg.plugins_pops = (std::atoi(v.c_str()) != 0);
        else if (k == "CUSTOM_STARTDAT") cfg.custom_startdat = (std::atoi(v.c_str()) != 0);
        else if (k == "AUTO_SAVESTATE") cfg.auto_savestate = (std::atoi(v.c_str()) != 0);
        else if (k == "SAVESTATE_SLOT") cfg.savestate_slot = std::atoi(v.c_str());
        else if (k == "TEMPLATE_STYLE") cfg.template_style = std::atoi(v.c_str());
        else if (k == "BG_COLOR") cfg.bg_color = std::atoi(v.c_str());
        else if (k == "PSBUTTON_MODE") cfg.psbutton_mode = std::atoi(v.c_str());
        else if (k == "SUSPEND_THREADS") cfg.suspend_threads = (std::atoi(v.c_str()) != 0);
        else if (k == "CPU_SPEED") cfg.cpu_speed = std::atoi(v.c_str());
        else if (k == "HIGH_MEMORY") cfg.high_memory = (std::atoi(v.c_str()) != 0);
        else if (k == "NONPDRM_PLUGIN") cfg.nonpdrm_plugin = (std::atoi(v.c_str()) != 0);
        else if (k == "ICON_FRAME") cfg.icon_frame = std::atoi(v.c_str());
        else if (k == "GFX_FILTER") cfg.gfx_filter = std::atoi(v.c_str());
        else if (k == "SMOOTH_GFX") cfg.smooth_gfx = std::atoi(v.c_str());
        else if (k == "PS1_SCREEN") cfg.ps1_screen_mode = std::atoi(v.c_str());
        else if (k == "SKIP_LOGO") cfg.skip_logo = std::atoi(v.c_str());
        else if (k == "CUSTOM_ICON") cfg.custom_icon_path = v;
        else if (k == "CUSTOM_BG") cfg.custom_bg_path = v;
        else if (k == "CUSTOM_STARTUP") cfg.custom_startup_path = v;
    }
    return !cfg.title_id.empty() && !cfg.game_path.empty();
}

}

LibraryScanner::LibraryScanner() {
    mutex_ = sceKernelCreateMutex("bubblix_scan_mtx", 0, 0, nullptr);
}

LibraryScanner::~LibraryScanner() {
    if (thread_ >= 0) {
        sceKernelWaitThreadEnd(thread_, nullptr, nullptr);
        sceKernelDeleteThread(thread_);
        thread_ = -1;
    }
    if (mutex_ >= 0) {
        sceKernelDeleteMutex(mutex_);
        mutex_ = -1;
    }
}

bool LibraryScanner::loadCache(std::vector<GameEntry> &out_games) {
    out_games.clear();
    SceUID fd = sceIoOpen(kCachePath, SCE_O_RDONLY, 0);
    if (fd < 0) return false;
    SceOff sz = sceIoLseek(fd, 0, SCE_SEEK_END);
    sceIoLseek(fd, 0, SCE_SEEK_SET);
    if (sz < 12 || sz > 16 * 1024 * 1024) {
        sceIoClose(fd);
        return false;
    }
    std::vector<uint8_t> data(static_cast<size_t>(sz));
    if (sceIoRead(fd, data.data(), static_cast<SceSize>(sz)) != static_cast<SceSSize>(sz)) {
        sceIoClose(fd);
        return false;
    }
    sceIoClose(fd);

    size_t off = 0;
    uint32_t magic = 0, ver = 0, count = 0;
    if (!readU32(data.data(), data.size(), off, magic) ||
        !readU32(data.data(), data.size(), off, ver) ||
        !readU32(data.data(), data.size(), off, count)) {
        return false;
    }
    if (magic != kCacheMagic || ver != kCacheVersion || count > 20000) return false;

    out_games.reserve(count);
    for (uint32_t i = 0; i < count; i++) {
        GameEntry g;
        uint32_t t = 0;
        uint64_t mt = 0;
        if (!readStr(data.data(), data.size(), off, g.path) ||
            !readStr(data.data(), data.size(), off, g.partition) ||
            !readStr(data.data(), data.size(), off, g.title) ||
            !readStr(data.data(), data.size(), off, g.game_id) ||
            !readU32(data.data(), data.size(), off, t) ||
            !readU64(data.data(), data.size(), off, g.size) ||
            !readU64(data.data(), data.size(), off, mt)) {
            out_games.clear();
            return false;
        }
        g.uid = static_cast<int>(i + 1);
        g.type = static_cast<GameType>(t);
        g.mtime = static_cast<int64_t>(mt);
        out_games.push_back(std::move(g));
    }
    linkExistingBubbles(out_games);
    return true;
}

bool LibraryScanner::saveCache(const std::vector<GameEntry> &games) {
    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir("ux0:data/Bubblix", 0777);

    uint32_t real_count = 0;
    for (const auto &g : games) {
        if (!g.is_orphan) real_count++;
    }

    std::vector<uint8_t> buf;
    buf.reserve(real_count * 128 + 16);
    writeU32(buf, kCacheMagic);
    writeU32(buf, kCacheVersion);
    writeU32(buf, real_count);

    for (const auto &g : games) {
        if (g.is_orphan) continue;
        writeStr(buf, g.path);
        writeStr(buf, g.partition);
        writeStr(buf, g.title);
        writeStr(buf, g.game_id);
        writeU32(buf, static_cast<uint32_t>(g.type));
        writeU64(buf, g.size);
        writeU64(buf, static_cast<uint64_t>(g.mtime));
    }

    SceUID fd = sceIoOpen(kCachePath, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fd < 0) return false;
    SceSSize wr = sceIoWrite(fd, buf.data(), static_cast<SceSize>(buf.size()));
    sceIoClose(fd);
    return wr == static_cast<SceSSize>(buf.size());
}

void LibraryScanner::linkExistingBubbles(std::vector<GameEntry> &games) {
    games.erase(std::remove_if(games.begin(), games.end(), [](const GameEntry &g) {
        return g.is_orphan;
    }), games.end());

    std::vector<BubbleConfig> all_bubbles;
    std::unordered_map<std::string, size_t> tid_idx;
    std::unordered_map<std::string, std::vector<size_t>> by_path;

    auto addBubble = [&](const BubbleConfig &cfg) {
        std::string ltid = toLowerPath(cfg.title_id);
        if (tid_idx.find(ltid) != tid_idx.end()) return;
        size_t idx = all_bubbles.size();
        tid_idx[ltid] = idx;
        all_bubbles.push_back(cfg);
        if (!cfg.game_path.empty()) {
            by_path[toLowerPath(cfg.game_path)].push_back(idx);
        }
    };

    SceUID dfd = sceIoDopen("ux0:data/Bubblix/bubbles");
    if (dfd >= 0) {
        SceIoDirent ent;
        std::memset(&ent, 0, sizeof(ent));
        while (sceIoDread(dfd, &ent) > 0) {
            if (!SCE_S_ISDIR(ent.d_stat.st_mode) && endsWithCi(ent.d_name, ".cfg")) {
                std::string cfg_path = std::string("ux0:data/Bubblix/bubbles/") + ent.d_name;
                BubbleConfig cfg;
                if (parseBubbleCfgFile(cfg_path, cfg)) {
                    std::string app_dir = std::string("ux0:app/") + cfg.title_id;
                    SceIoStat st;
                    if (sceIoGetstat(app_dir.c_str(), &st) >= 0) {
                        addBubble(cfg);
                    }
                }
            }
            std::memset(&ent, 0, sizeof(ent));
        }
        sceIoDclose(dfd);
    }

    SceUID app_dfd = sceIoDopen("ux0:app");
    if (app_dfd >= 0) {
        SceIoDirent ent;
        std::memset(&ent, 0, sizeof(ent));
        while (sceIoDread(app_dfd, &ent) > 0) {
            if (SCE_S_ISDIR(ent.d_stat.st_mode) && ent.d_name[0] != '.') {
                std::string tid(ent.d_name);
                if (strcasecmp(tid.c_str(), "PSPEMUCFW") != 0 &&
                    strcasecmp(tid.c_str(), "BBLX00000") != 0 &&
                    strcasecmp(tid.c_str(), "RETROLNCR") != 0 &&
                    tid_idx.find(toLowerPath(tid)) == tid_idx.end()) {
                    std::string boot_p = "ux0:app/" + tid + "/data/boot.bin";
                    SceUID bfd = sceIoOpen(boot_p.c_str(), SCE_O_RDONLY, 0);
                    if (bfd >= 0) {
                        uint8_t bbuf[0x140];
                        std::memset(bbuf, 0, sizeof(bbuf));
                        int rd = static_cast<int>(sceIoRead(bfd, bbuf, sizeof(bbuf)));
                        sceIoClose(bfd);
                        if (rd >= 0x120 && readBootU32(bbuf) == 0x00424241U) {
                            size_t path_off = (rd >= 0x140) ? 0x40U : 0x20U;
                            size_t path_max = 256U;
                            size_t plen = 0;
                            while (plen < path_max && path_off + plen < static_cast<size_t>(rd) && bbuf[path_off + plen] != 0) {
                                plen++;
                            }
                            if (plen > 0) {
                                std::string gpath(reinterpret_cast<const char *>(bbuf + path_off), plen);
                                BubbleConfig cfg;
                                cfg.title_id = tid;
                                cfg.game_path = gpath;
                                if (endsWithCi(gpath, ".cso")) cfg.game_type = GameType::PSP_CSO;
                                else if (endsWithCi(gpath, ".dax")) cfg.game_type = GameType::PSP_DAX;
                                else if (endsWithCi(gpath, ".zso")) cfg.game_type = GameType::PSP_ZSO;
                                else if (endsWithCi(gpath, ".pbp")) {
                                    std::string pt, pid;
                                    GameType ptype = GameType::PSP_HOMEBREW;
                                    GameParser::parseMetadata(gpath, GameType::PSP_HOMEBREW, pt, pid, ptype);
                                    cfg.game_type = ptype;
                                    if (cfg.game_id.empty()) cfg.game_id = pid;
                                } else {
                                    cfg.game_type = GameType::PSP_ISO;
                                }
                                uint32_t drv = readBootU32(bbuf + 0x04);
                                cfg.umd_driver = (drv == 1U) ? 2 : ((drv == 2U) ? 3 : 1);
                                uint32_t exec = readBootU32(bbuf + 0x08);
                                cfg.boot_mode = (exec <= 2U) ? static_cast<int>(exec) : 0;
                                uint32_t lstate = readBootU32(bbuf + 0x10);
                                if (lstate >= 1U && lstate <= 10U) {
                                    cfg.auto_savestate = true;
                                    cfg.savestate_slot = static_cast<int>(lstate - 1U);
                                }
                                uint32_t psb = readBootU32(bbuf + 0x14);
                                cfg.psbutton_mode = (psb <= 2U) ? static_cast<int>(psb) : 0;
                                cfg.suspend_threads = (readBootU32(bbuf + 0x18) == 0U);
                                if (rd >= 0x140) {
                                    uint32_t cpu = readBootU32(bbuf + 0x1C);
                                    cfg.cpu_speed = (cpu <= 14U) ? static_cast<int>(cpu) : 0;
                                    uint32_t plug = readBootU32(bbuf + 0x20);
                                    if (plug == 2U) {
                                        cfg.plugins_game = false;
                                        cfg.plugins_pops = false;
                                    }
                                    cfg.nonpdrm_plugin = (readBootU32(bbuf + 0x24) == 1U);
                                    cfg.high_memory = (readBootU32(bbuf + 0x28) == 1U);
                                }
                                std::string sfo_p = "ux0:app/" + tid + "/sce_sys/param.sfo";
                                SceUID sfd = sceIoOpen(sfo_p.c_str(), SCE_O_RDONLY, 0);
                                if (sfd >= 0) {
                                    SceOff ssz = sceIoLseek(sfd, 0, SCE_SEEK_END);
                                    sceIoLseek(sfd, 0, SCE_SEEK_SET);
                                    if (ssz > 0 && ssz < 65536) {
                                        std::vector<uint8_t> sbuf(static_cast<size_t>(ssz));
                                        if (sceIoRead(sfd, sbuf.data(), static_cast<SceSize>(ssz)) == static_cast<int>(ssz)) {
                                            if (!ParamSfoWriter::readStringFromBuffer(sbuf.data(), sbuf.size(), "TITLE", cfg.title)) {
                                                ParamSfoWriter::readStringFromBuffer(sbuf.data(), sbuf.size(), "STITLE", cfg.title);
                                            }
                                        }
                                    }
                                    sceIoClose(sfd);
                                }
                                addBubble(cfg);
                            }
                        }
                    }
                }
            }
            std::memset(&ent, 0, sizeof(ent));
        }
        sceIoDclose(app_dfd);
    }

    std::vector<bool> matched(all_bubbles.size(), false);
    int max_uid = 0;
    for (auto &g : games) {
        if (g.uid > max_uid) max_uid = g.uid;
        auto it = by_path.find(toLowerPath(g.path));
        if (it != by_path.end() && !it->second.empty()) {
            size_t chosen = it->second[0];
            for (size_t cand : it->second) {
                if (!matched[cand]) {
                    chosen = cand;
                    break;
                }
            }
            matched[chosen] = true;
            g.has_bubble = true;
            g.bubble_title_id = all_bubbles[chosen].title_id;
            g.bubble_cfg = all_bubbles[chosen];
            if (g.bubble_cfg.title.empty()) g.bubble_cfg.title = g.title;
            if (g.bubble_cfg.game_id.empty()) g.bubble_cfg.game_id = g.game_id;
            g.bubble_cfg.game_type = g.type;
        } else {
            g.has_bubble = false;
            g.bubble_title_id.clear();
            g.bubble_cfg = BubbleConfig{};
            g.bubble_cfg.game_id = g.game_id;
            g.bubble_cfg.title = g.title;
            g.bubble_cfg.game_path = g.path;
            g.bubble_cfg.game_type = g.type;
        }
    }

    for (size_t i = 0; i < all_bubbles.size(); i++) {
        if (matched[i]) continue;
        const auto &b = all_bubbles[i];
        SceIoStat st;
        bool missing = b.game_path.empty() || (sceIoGetstat(b.game_path.c_str(), &st) < 0);
        GameEntry og;
        og.uid = ++max_uid;
        og.path = b.game_path;
        size_t col = b.game_path.find(':');
        og.partition = (col != std::string::npos) ? b.game_path.substr(0, col + 1) : "ux0:";
        og.title = !b.title.empty() ? b.title : b.title_id;
        og.game_id = !b.game_id.empty() ? b.game_id : b.title_id;
        og.type = b.game_type;
        og.size = missing ? 0 : static_cast<uint64_t>(st.st_size);
        og.mtime = missing ? 0 : dateTimeToInt64(st.st_mtime);
        og.has_bubble = true;
        og.is_orphan = missing;
        og.bubble_title_id = b.title_id;
        og.bubble_cfg = b;
        if (og.bubble_cfg.title.empty()) og.bubble_cfg.title = og.title;
        if (og.bubble_cfg.game_id.empty()) og.bubble_cfg.game_id = og.game_id;
        games.push_back(std::move(og));
    }
}

void LibraryScanner::startAsyncScan(bool full_rescan, OperationProgress *progress, bool show_modal) {
    if (isScanning()) return;
    if (thread_ >= 0) {
        sceKernelWaitThreadEnd(thread_, nullptr, nullptr);
        sceKernelDeleteThread(thread_);
        thread_ = -1;
    }
    full_rescan_ = full_rescan;
    progress_ = progress;
    if (progress_) {
        progress_->show_modal = show_modal;
        progress_->active = true;
        progress_->finished = false;
        progress_->success = true;
        progress_->current = 0;
        progress_->total = 0;
        progress_->fraction = 0.0f;
        progress_->op_title = I18n::tr(StrKey::OP_SCANNING);
        progress_->current_item.clear();
        progress_->status_msg.clear();
    }
    LibraryScanner *self = this;
    thread_ = sceKernelCreateThread("bubblix_scanner", scanThreadEntry, 0x10000100, 0x20000, 0, 0, nullptr);
    if (thread_ >= 0) {
        sceKernelStartThread(thread_, sizeof(self), &self);
    } else if (progress_) {
        progress_->active = false;
        progress_->finished = progress_->show_modal.load();
        progress_->success = false;
    }
}

bool LibraryScanner::pollScanResult(std::vector<GameEntry> &out_games) {
    bool ready = false;
    sceKernelLockMutex(mutex_, 1, nullptr);
    if (has_result_) {
        out_games = std::move(pending_games_);
        pending_games_.clear();
        has_result_ = false;
        ready = true;
    }
    sceKernelUnlockMutex(mutex_, 1);
    return ready;
}

bool LibraryScanner::isScanning() const {
    return progress_ && progress_->active.load();
}

int LibraryScanner::scanThreadEntry(SceSize, void *argp) {
    LibraryScanner *self = *static_cast<LibraryScanner **>(argp);
    self->runScan();
    return 0;
}

void LibraryScanner::runScan() {
    std::unordered_map<std::string, GameEntry> cached_map;
    if (!full_rescan_) {
        std::vector<GameEntry> old_cache;
        if (loadCache(old_cache)) {
            for (auto &g : old_cache) {
                cached_map[g.path] = std::move(g);
            }
        }
    }

    std::vector<DiscoveredFile> files;
    for (const char *part : kPartitions) {
        std::string iso_dir = std::string(part) + "pspemu/ISO";
        std::string game_dir = std::string(part) + "pspemu/PSP/GAME";
        SceIoStat st;
        if (sceIoGetstat(iso_dir.c_str(), &st) >= 0) {
            collectFilesRecursive(iso_dir, part, true, 0, files);
        }
        if (sceIoGetstat(game_dir.c_str(), &st) >= 0) {
            collectFilesRecursive(game_dir, part, false, 0, files);
        }
    }

    int total = static_cast<int>(files.size());
    if (progress_) {
        progress_->total = total;
    }

    std::vector<GameEntry> scanned;
    scanned.reserve(files.size());

    for (int i = 0; i < total; i++) {
        const auto &f = files[i];
        if (progress_) {
            progress_->current = i + 1;
            progress_->fraction = total > 0 ? static_cast<float>(i + 1) / static_cast<float>(total) : 1.0f;
            sceKernelLockMutex(mutex_, 1, nullptr);
            progress_->current_item = f.path;
            sceKernelUnlockMutex(mutex_, 1);
        }

        auto it = cached_map.find(f.path);
        if (!full_rescan_ && it != cached_map.end() && it->second.size == f.size && it->second.mtime == f.mtime) {
            GameEntry g = it->second;
            g.uid = static_cast<int>(scanned.size() + 1);
            scanned.push_back(std::move(g));
            continue;
        }

        if (f.hint_type == GameType::PSP_HOMEBREW && GameParser::isSkippablePbp(f.path)) {
            continue;
        }

        GameEntry g;
        g.uid = static_cast<int>(scanned.size() + 1);
        g.path = f.path;
        g.partition = f.partition;
        g.size = f.size;
        g.mtime = f.mtime;
        GameParser::parseMetadata(f.path, f.hint_type, g.title, g.game_id, g.type);
        scanned.push_back(std::move(g));
    }

    std::sort(scanned.begin(), scanned.end(), [](const GameEntry &a, const GameEntry &b) {
        return strcasecmp(a.title.c_str(), b.title.c_str()) < 0;
    });
    for (size_t i = 0; i < scanned.size(); i++) {
        scanned[i].uid = static_cast<int>(i + 1);
    }

    saveCache(scanned);
    linkExistingBubbles(scanned);

    sceKernelLockMutex(mutex_, 1, nullptr);
    pending_games_ = std::move(scanned);
    has_result_ = true;
    if (progress_) {
        progress_->current = total;
        progress_->fraction = 1.0f;
        progress_->active = false;
        progress_->finished = progress_->show_modal.load();
        progress_->success = true;
        progress_->status_msg = I18n::tr(StrKey::OP_DONE);
    }
    sceKernelUnlockMutex(mutex_, 1);
}
