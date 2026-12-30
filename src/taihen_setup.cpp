#include "taihen_setup.hpp"
#include "image_utils.hpp"
#include <cstring>
#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <vector>

namespace {

bool fileExists(const char *path) {
    SceIoStat st;
    return sceIoGetstat(path, &st) >= 0;
}

std::string toLowerCopy(const std::string &s) {
    std::string r = s;
    for (char &c : r) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return r;
}

std::string trimCopy(const std::string &s) {
    size_t b = 0;
    while (b < s.size() && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) b++;
    size_t e = s.size();
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) e--;
    return s.substr(b, e - b);
}

bool containsLineCi(const std::string &haystack, const std::string &needle_sub) {
    return toLowerCopy(haystack).find(toLowerCopy(needle_sub)) != std::string::npos;
}

uint32_t crc32Bytes(const uint8_t *data, size_t len) {
    uint32_t crc = 0xFFFFFFFFU;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            uint32_t mask = (crc & 1U) ? 0xEDB88320U : 0U;
            crc = (crc >> 1) ^ mask;
        }
    }
    return crc ^ 0xFFFFFFFFU;
}

bool fileCrc32(const std::string &path, uint32_t &out_crc, size_t &out_size) {
    std::vector<uint8_t> bytes;
    if (!ImageUtils::readFileBytes(path, bytes)) {
        return false;
    }
    out_size = bytes.size();
    out_crc = crc32Bytes(bytes.data(), bytes.size());
    return true;
}

bool bytesContainAscii(const std::vector<uint8_t> &buf, const char *needle) {
    size_t nl = std::strlen(needle);
    if (nl == 0 || buf.size() < nl) return false;
    for (size_t i = 0; i + nl <= buf.size(); i++) {
        if (std::memcmp(buf.data() + i, needle, nl) == 0) return true;
    }
    return false;
}

bool inList(uint32_t val, const uint32_t *arr, size_t cnt) {
    for (size_t i = 0; i < cnt; i++) {
        if (arr[i] == val) return true;
    }
    return false;
}

bool isAbmV7Installed(const std::string &sce_mod_dir) {
    struct ModCrc { const char *name; uint32_t crc; };
    static const ModCrc v7[5] = {
        {"adrbubblebooter.suprx", 0x039095FDU},
        {"adrenaline_kernel.skprx", 0x21BD6D72U},
        {"adrenaline_user.suprx", 0x2C6FB429U},
        {"adrenaline_vsh.suprx", 0x485293A1U},
        {"bootconv.suprx", 0xD072FE17U}
    };
    for (int i = 0; i < 5; i++) {
        uint32_t crc = 0;
        size_t sz = 0;
        if (!fileCrc32(sce_mod_dir + "/" + v7[i].name, crc, sz) || crc != v7[i].crc) {
            return false;
        }
    }
    return true;
}

bool isAbmV8Installed(const std::string &sce_mod_dir) {
    struct ModCrc { const char *name; uint32_t crc; };
    static const ModCrc v8[5] = {
        {"adrbubblebooter.suprx", 0x02C3104EU},
        {"adrenaline_kernel.skprx", 0x373BD9D6U},
        {"adrenaline_user.suprx", 0x6C4B9257U},
        {"adrenaline_vsh.suprx", 0x2A23114DU},
        {"bootconv.suprx", 0x84BF1418U}
    };
    for (int i = 0; i < 5; i++) {
        uint32_t crc = 0;
        size_t sz = 0;
        if (!fileCrc32(sce_mod_dir + "/" + v8[i].name, crc, sz) || crc != v8[i].crc) {
            return false;
        }
    }
    return true;
}

bool isAbmV81Installed(const std::string &sce_mod_dir) {
    struct ModCrc { const char *name; uint32_t crc; };
    static const ModCrc v81[5] = {
        {"adrbubblebooter.suprx", 0x02C3104EU},
        {"adrenaline_kernel.skprx", 0xC8DAA6B7U},
        {"adrenaline_user.suprx", 0xBA868A8BU},
        {"adrenaline_vsh.suprx", 0x00E238ABU},
        {"bootconv.suprx", 0x84BF1418U}
    };
    for (int i = 0; i < 5; i++) {
        uint32_t crc = 0;
        size_t sz = 0;
        if (!fileCrc32(sce_mod_dir + "/" + v81[i].name, crc, sz) || crc != v81[i].crc) {
            return false;
        }
    }
    return true;
}

bool isStockV81(const std::string &sce_mod_dir) {
    struct ModCrc { const char *name; uint32_t crc; };
    static const ModCrc v81[3] = {
        {"adrenaline_kernel.skprx", 0xA075DC96U},
        {"adrenaline_user.suprx", 0x440F05DFU},
        {"adrenaline_vsh.suprx", 0x0C0F9DD8U}
    };
    for (int i = 0; i < 3; i++) {
        uint32_t crc = 0;
        size_t sz = 0;
        if (!fileCrc32(sce_mod_dir + "/" + v81[i].name, crc, sz) || crc != v81[i].crc) {
            return false;
        }
    }
    return true;
}

bool dirHasCrc(const std::string &dir, const char *name, const uint32_t *list, size_t cnt) {
    uint32_t crc = 0;
    size_t sz = 0;
    return fileCrc32(dir + "/" + name, crc, sz) && inList(crc, list, cnt);
}

bool hasV81Module(const std::string &dir) {
    static const uint32_t v81_k[] = {0xC8DAA6B7U};
    static const uint32_t v81_u[] = {0x0DF659C7U, 0xBA868A8BU};
    static const uint32_t v81_v[] = {0x00E238ABU};
    return dirHasCrc(dir, "adrenaline_kernel.skprx", v81_k, 1) ||
           dirHasCrc(dir, "adrenaline_user.suprx", v81_u, 2) ||
           dirHasCrc(dir, "adrenaline_vsh.suprx", v81_v, 1);
}

bool hasStock81Module(const std::string &dir) {
    static const uint32_t s81_k[] = {0xA075DC96U};
    static const uint32_t s81_u[] = {0x440F05DFU};
    static const uint32_t s81_v[] = {0x0C0F9DD8U};
    return dirHasCrc(dir, "adrenaline_kernel.skprx", s81_k, 1) ||
           dirHasCrc(dir, "adrenaline_user.suprx", s81_u, 1) ||
           dirHasCrc(dir, "adrenaline_vsh.suprx", s81_v, 1);
}

bool isAdr81Layout(const std::string &sce_mod_dir, const std::string &backup_dir) {
    if (isStockV81(sce_mod_dir) || isAbmV81Installed(sce_mod_dir)) {
        return true;
    }
    if (hasV81Module(sce_mod_dir) || hasStock81Module(sce_mod_dir)) {
        return true;
    }
    if (isStockV81(backup_dir) || isAbmV81Installed(backup_dir) ||
        hasV81Module(backup_dir) || hasStock81Module(backup_dir)) {
        return true;
    }
    if (fileExists("ux0:data/PSPEMUCFW/adrenaline.bin")) {
        return true;
    }
    std::vector<uint8_t> ubytes;
    if (ImageUtils::readFileBytes(sce_mod_dir + "/adrenaline_user.suprx", ubytes)) {
        if (bytesContainAscii(ubytes, "ux0:data/PSPEMUCFW/adrenaline.bin")) {
            return true;
        }
    }
    return false;
}

AdrenalineFamily detectInstalledFamily(const std::string &sce_mod_dir) {
    static const uint32_t v7_k[] = {0x20F7C5CDU, 0xC9F84053U, 0x21BD6D72U};
    static const uint32_t v7_u[] = {0x5487A9C3U, 0xF5116106U, 0x9E1B321AU, 0x2C6FB429U};
    static const uint32_t v7_v[] = {0xFA85CD74U, 0x485293A1U};
    static const uint32_t v8_k[] = {0x3B998F83U, 0xA075DC96U, 0x373BD9D6U, 0xC8DAA6B7U};
    static const uint32_t v8_u[] = {0xEDDF100EU, 0x440F05DFU, 0xCB75A035U, 0x6C4B9257U, 0x0DF659C7U, 0xBA868A8BU};
    static const uint32_t v8_v[] = {0xCAE14C01U, 0x0C0F9DD8U, 0x2A23114DU, 0x00E238ABU};

    uint32_t kc = 0, uc = 0, vc = 0;
    size_t ks = 0, us = 0, vs = 0;
    bool has_k = fileCrc32(sce_mod_dir + "/adrenaline_kernel.skprx", kc, ks);
    bool has_u = fileCrc32(sce_mod_dir + "/adrenaline_user.suprx", uc, us);
    bool has_v = fileCrc32(sce_mod_dir + "/adrenaline_vsh.suprx", vc, vs);

    if ((has_k && inList(kc, v8_k, 4)) || (has_u && inList(uc, v8_u, 6)) || (has_v && inList(vc, v8_v, 4))) {
        return AdrenalineFamily::ISAGE_V8;
    }
    if ((has_k && inList(kc, v7_k, 3)) || (has_u && inList(uc, v7_u, 4)) || (has_v && inList(vc, v7_v, 2))) {
        return AdrenalineFamily::THEFLOW_V7;
    }

    std::vector<uint8_t> ubytes;
    if (ImageUtils::readFileBytes(sce_mod_dir + "/adrenaline_user.suprx", ubytes)) {
        if (ubytes.size() >= 290000 || bytesContainAscii(ubytes, "EPIplugins.txt") || bytesContainAscii(ubytes, "pentazemin")) {
            return AdrenalineFamily::ISAGE_V8;
        }
        return AdrenalineFamily::THEFLOW_V7;
    }
    return AdrenalineFamily::UNKNOWN;
}

bool installFileIfDifferent(const std::string &src_path, const std::string &dst_path, bool &out_changed) {
    std::vector<uint8_t> src_bytes;
    if (!ImageUtils::readFileBytes(src_path, src_bytes)) {
        return false;
    }
    std::vector<uint8_t> dst_bytes;
    if (ImageUtils::readFileBytes(dst_path, dst_bytes) &&
        dst_bytes.size() == src_bytes.size() &&
        std::memcmp(dst_bytes.data(), src_bytes.data(), src_bytes.size()) == 0) {
        return true;
    }
    if (ImageUtils::writeFileBytes(dst_path, src_bytes.data(), src_bytes.size())) {
        out_changed = true;
        return true;
    }
    return false;
}

void backupDirectoryFiles(const std::string &src_dir, const std::string &dst_dir) {
    sceIoMkdir(dst_dir.c_str(), 0777);
    SceUID dfd = sceIoDopen(src_dir.c_str());
    if (dfd < 0) return;
    SceIoDirent ent;
    std::memset(&ent, 0, sizeof(ent));
    while (sceIoDread(dfd, &ent) > 0) {
        if (!SCE_S_ISDIR(ent.d_stat.st_mode)) {
            std::vector<uint8_t> data;
            if (ImageUtils::readFileBytes(src_dir + "/" + ent.d_name, data)) {
                ImageUtils::writeFileBytes(dst_dir + "/" + ent.d_name, data.data(), data.size());
            }
        }
        std::memset(&ent, 0, sizeof(ent));
    }
    sceIoDclose(dfd);
}

bool copyDirectoryFilesIfDifferent(const std::string &src_dir, const std::string &dst_dir) {
    sceIoMkdir(dst_dir.c_str(), 0777);
    bool changed = false;
    SceUID dfd = sceIoDopen(src_dir.c_str());
    if (dfd < 0) return false;
    SceIoDirent ent;
    std::memset(&ent, 0, sizeof(ent));
    while (sceIoDread(dfd, &ent) > 0) {
        if (!SCE_S_ISDIR(ent.d_stat.st_mode)) {
            installFileIfDifferent(src_dir + "/" + ent.d_name, dst_dir + "/" + ent.d_name, changed);
        }
        std::memset(&ent, 0, sizeof(ent));
    }
    sceIoDclose(dfd);
    return changed;
}

bool isValidV8Config(const std::vector<uint8_t> &b) {
    static const uint8_t kV8Magic[8] = {0x43, 0x39, 0x48, 0x31, 0x0B, 0x86, 0x51, 0x84};
    return b.size() == 36U && std::memcmp(b.data(), kV8Magic, 8) == 0;
}

void writeDefaultV8Config(std::vector<uint8_t> &out) {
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

void ensureAdrenalineConfigFiles(AdrenalineFamily fam, const std::string &adr_dir) {
    std::string app_cfg_path = adr_dir + "/adrenaline.bin";
    std::string data_cfg_path = "ux0:data/PSPEMUCFW/adrenaline.bin";
    if (fam == AdrenalineFamily::ISAGE_V8) {
        std::vector<uint8_t> data_cfg;
        std::vector<uint8_t> app_cfg;
        bool has_data = ImageUtils::readFileBytes(data_cfg_path, data_cfg) && isValidV8Config(data_cfg);
        bool has_app = ImageUtils::readFileBytes(app_cfg_path, app_cfg) && isValidV8Config(app_cfg);
        if (has_data && !has_app) {
            ImageUtils::writeFileBytes(app_cfg_path, data_cfg.data(), data_cfg.size());
        } else if (!has_data && !has_app) {
            std::vector<uint8_t> def_cfg;
            writeDefaultV8Config(def_cfg);
            if (!fileExists(app_cfg_path.c_str()) || (!app_cfg.empty() && !isValidV8Config(app_cfg))) {
                ImageUtils::writeFileBytes(app_cfg_path, def_cfg.data(), def_cfg.size());
            }
        }
    } else {
        if (!fileExists(app_cfg_path.c_str())) {
            bool tmp_chg = false;
            installFileIfDifferent("app0:assets/adrenaline.bin", app_cfg_path, tmp_chg);
        }
    }
}

bool installPackToAdrenaline(AdrenalineFamily fam, bool use_v81, const std::string &sce_mod_dir, bool &out_changed) {
    sceIoMkdir(sce_mod_dir.c_str(), 0777);
    if (fam == AdrenalineFamily::ISAGE_V8) {
        static const char *files_v8[5] = {
            "adrbubblebooter.suprx",
            "adrenaline_kernel.skprx",
            "adrenaline_user.suprx",
            "adrenaline_vsh.suprx",
            "bootconv.suprx"
        };
        const std::string base = std::string("app0:assets/") + (use_v81 ? "abm_v81/" : "abm_v8/");
        for (int i = 0; i < 5; i++) {
            if (!installFileIfDifferent(base + files_v8[i],
                                        sce_mod_dir + "/" + files_v8[i], out_changed)) {
                return false;
            }
        }
        return use_v81 ? isAbmV81Installed(sce_mod_dir) : isAbmV8Installed(sce_mod_dir);
    }

    static const char *files_v7[6] = {
        "adrbubblebooter.suprx",
        "adrenaline_kernel.skprx",
        "adrenaline_user.suprx",
        "adrenaline_vsh.suprx",
        "bootconv.suprx",
        "usbdevice.skprx"
    };
    for (int i = 0; i < 6; i++) {
        if (!installFileIfDifferent(std::string("app0:assets/abm_v7/") + files_v7[i],
                                    sce_mod_dir + "/" + files_v7[i], out_changed)) {
            return false;
        }
    }
    return isAbmV7Installed(sce_mod_dir);
}

bool patchTaihenConfig(const std::string &cfg_path, bool has_kskprx,
                       bool &out_kernel_ok, bool &out_kernel_added) {
    std::vector<uint8_t> cfg_raw;
    std::string cfg_text;
    if (ImageUtils::readFileBytes(cfg_path, cfg_raw)) {
        cfg_text.assign(reinterpret_cast<const char *>(cfg_raw.data()), cfg_raw.size());
    }

    const std::string target_kpath = "ux0:app/PSPEMUCFW/sce_module/adrenaline_kernel.skprx";
    std::vector<std::string> lines;
    size_t pos = 0;
    while (pos < cfg_text.size()) {
        size_t nl = cfg_text.find('\n', pos);
        if (nl == std::string::npos) nl = cfg_text.size();
        std::string line = cfg_text.substr(pos, nl - pos);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(line);
        pos = nl + 1;
    }

    bool already_valid_in_kernel = false;
    bool removed_stale = false;
    std::vector<std::string> cleaned;
    cleaned.reserve(lines.size() + 2);
    std::string cur_section;

    for (size_t i = 0; i < lines.size(); i++) {
        std::string tr = trimCopy(lines[i]);
        std::string code = tr;
        if (!code.empty() && code[0] != '#') {
            size_t hp = code.find('#');
            if (hp != std::string::npos) {
                code = trimCopy(code.substr(0, hp));
            }
            if (!code.empty() && code[0] == '*') {
                cur_section = toLowerCopy(code);
                cleaned.push_back(lines[i]);
                continue;
            }
            if (containsLineCi(code, "bubblix_booter.suprx")) {
                removed_stale = true;
                continue;
            }
            if (containsLineCi(code, "adrenaline_kernel.skprx")) {
                if (cur_section == "*kernel" && toLowerCopy(code) == toLowerCopy(target_kpath)) {
                    if (!already_valid_in_kernel) {
                        already_valid_in_kernel = true;
                        cleaned.push_back(lines[i]);
                    } else {
                        removed_stale = true;
                    }
                } else if (has_kskprx) {
                    removed_stale = true;
                } else {
                    cleaned.push_back(lines[i]);
                }
                continue;
            }
        }
        cleaned.push_back(lines[i]);
    }
    lines.swap(cleaned);

    out_kernel_ok = already_valid_in_kernel;
    int kernel_idx = -1;
    for (int i = 0; i < static_cast<int>(lines.size()); i++) {
        std::string tr = trimCopy(lines[i]);
        if (tr.empty() || tr[0] == '#') continue;
        size_t hp = tr.find('#');
        if (hp != std::string::npos) {
            tr = trimCopy(tr.substr(0, hp));
        }
        if (toLowerCopy(tr) == "*kernel") {
            kernel_idx = i;
            break;
        }
    }

    bool need_write = removed_stale;
    if (!already_valid_in_kernel && has_kskprx) {
        if (kernel_idx >= 0) {
            lines.insert(lines.begin() + kernel_idx + 1, target_kpath);
        } else {
            lines.insert(lines.begin(), target_kpath);
            lines.insert(lines.begin(), "*KERNEL");
        }
        out_kernel_ok = true;
        out_kernel_added = true;
        need_write = true;
    }

    if (!need_write) {
        return true;
    }

    if (!cfg_raw.empty()) {
        ImageUtils::writeFileBytes(cfg_path + ".bak", cfg_raw.data(), cfg_raw.size());
    }
    std::string new_cfg;
    for (size_t i = 0; i < lines.size(); i++) {
        new_cfg += lines[i];
        new_cfg += "\n";
    }
    return ImageUtils::writeFileBytes(cfg_path, new_cfg.data(), new_cfg.size());
}

}

TaihenStatus TaihenSetup::checkAndInstall(bool auto_install_abm) {
    return applyAction(auto_install_abm ? AdrPatchAction::CHECK_OR_AUTO : AdrPatchAction::CHECK_OR_AUTO);
}

TaihenStatus TaihenSetup::applyAction(AdrPatchAction action) {
    TaihenStatus st;
    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir("ux0:data/Bubblix", 0777);
    sceIoMkdir("ux0:data/Bubblix/bubbles", 0777);
    sceIoMkdir("ux0:data/Bubblix/assets", 0777);
    sceIoMkdir("ux0:data/Bubblix/hd_cache", 0777);
    sceIoMkdir("ux0:data/Bubblix/backup", 0777);
    sceIoMkdir("ux0:pspemu", 0777);
    sceIoMkdir("ux0:pspemu/ISO", 0777);
    sceIoMkdir("ux0:pspemu/PSP", 0777);
    sceIoMkdir("ux0:pspemu/PSP/GAME", 0777);
    sceIoMkdir("ux0:pspemu/PSP/SAVESTATE", 0777);

    std::vector<uint8_t> stub_bytes;
    if (ImageUtils::readFileBytes("app0:bubble_stub.bin", stub_bytes)) {
        ImageUtils::writeFileBytes("ux0:data/Bubblix/bubble_stub.bin", stub_bytes.data(), stub_bytes.size());
    }

    const std::string adr_dir = "ux0:app/PSPEMUCFW";
    const std::string sce_mod_dir = adr_dir + "/sce_module";
    const std::string backup_dir = "ux0:data/Bubblix/adr_backup";

    st.adrenaline_installed = fileExists((adr_dir + "/eboot.bin").c_str()) ||
                              fileExists((adr_dir + "/eboot.pbp").c_str());
    st.has_backup = fileExists((backup_dir + "/adrenaline_user.suprx").c_str());

    if (st.adrenaline_installed) {
        if (!fileExists((adr_dir + "/menucolor.bin").c_str())) {
            bool tmp_chg = false;
            installFileIfDifferent("app0:assets/menucolor.bin", adr_dir + "/menucolor.bin", tmp_chg);
        }

        bool cur_v7 = isAbmV7Installed(sce_mod_dir);
        bool cur_v8 = isAbmV8Installed(sce_mod_dir);
        bool cur_v81 = isAbmV81Installed(sce_mod_dir);
        st.adr_family = detectInstalledFamily(sce_mod_dir);
        bool layout81 = isAdr81Layout(sce_mod_dir, backup_dir);
        st.isage_v81_stock = isStockV81(sce_mod_dir);
        st.isage_v81 = layout81;

        if (action == AdrPatchAction::RESTORE_BACKUP) {
            if (st.has_backup) {
                bool restored_changed = copyDirectoryFilesIfDifferent(backup_dir, sce_mod_dir);
                if (!fileExists((backup_dir + "/adrbubblebooter.suprx").c_str()) &&
                    fileExists((sce_mod_dir + "/adrbubblebooter.suprx").c_str())) {
                    if (sceIoRemove((sce_mod_dir + "/adrbubblebooter.suprx").c_str()) >= 0) {
                        restored_changed = true;
                    }
                }
                if (!fileExists((backup_dir + "/bootconv.suprx").c_str()) &&
                    fileExists((sce_mod_dir + "/bootconv.suprx").c_str())) {
                    if (sceIoRemove((sce_mod_dir + "/bootconv.suprx").c_str()) >= 0) {
                        restored_changed = true;
                    }
                }
                st.kernel_added_now = restored_changed;
            }
            cur_v7 = isAbmV7Installed(sce_mod_dir);
            cur_v8 = isAbmV8Installed(sce_mod_dir);
            cur_v81 = isAbmV81Installed(sce_mod_dir);
            st.adr_family = detectInstalledFamily(sce_mod_dir);
            layout81 = isAdr81Layout(sce_mod_dir, backup_dir);
            st.isage_v81_stock = isStockV81(sce_mod_dir);
            st.isage_v81 = layout81;
        } else {
            AdrenalineFamily target_fam = st.adr_family;
            bool use_v81 = layout81;
            if (action == AdrPatchAction::INSTALL_V7) {
                target_fam = AdrenalineFamily::THEFLOW_V7;
                use_v81 = false;
            } else if (action == AdrPatchAction::INSTALL_V8) {
                target_fam = AdrenalineFamily::ISAGE_V8;
            } else if (target_fam == AdrenalineFamily::UNKNOWN) {
                target_fam = layout81 ? AdrenalineFamily::ISAGE_V8 : AdrenalineFamily::THEFLOW_V7;
            }

            bool already_matches = (target_fam == AdrenalineFamily::THEFLOW_V7 && cur_v7) ||
                                   (target_fam == AdrenalineFamily::ISAGE_V8 &&
                                    (use_v81 ? cur_v81 : cur_v8));

            if (!already_matches) {
                if (!st.has_backup && !cur_v7 && !cur_v8 && !cur_v81) {
                    backupDirectoryFiles(sce_mod_dir, backup_dir);
                    st.has_backup = fileExists((backup_dir + "/adrenaline_user.suprx").c_str());
                }
                bool mod_changed = false;
                installPackToAdrenaline(target_fam, use_v81, sce_mod_dir, mod_changed);
                if (mod_changed) {
                    st.kernel_added_now = true;
                }
                cur_v7 = isAbmV7Installed(sce_mod_dir);
                cur_v8 = isAbmV8Installed(sce_mod_dir);
                cur_v81 = isAbmV81Installed(sce_mod_dir);
                st.adr_family = detectInstalledFamily(sce_mod_dir);
                st.isage_v81_stock = isStockV81(sce_mod_dir);
                st.isage_v81 = layout81 || isAbmV81Installed(sce_mod_dir);
            }
        }
        st.abm_modules_ok = cur_v7 || cur_v8 || cur_v81;
        ensureAdrenalineConfigFiles(st.adr_family, adr_dir);
    }

    st.booter_installed = st.abm_modules_ok;
    bool has_kskprx = fileExists((sce_mod_dir + "/adrenaline_kernel.skprx").c_str());
    bool has_ur0_cfg = fileExists("ur0:tai/config.txt");
    bool has_ux0_cfg = fileExists("ux0:tai/config.txt");
    if (!has_ur0_cfg && !has_ux0_cfg) {
        sceIoMkdir("ur0:tai", 0777);
    }

    st.config_path = has_ux0_cfg ? "ux0:tai/config.txt" : "ur0:tai/config.txt";
    if (has_ux0_cfg && has_ur0_cfg) {
        bool ur0_k = false;
        bool ur0_added = false;
        patchTaihenConfig("ur0:tai/config.txt", has_kskprx, ur0_k, ur0_added);
        bool ux0_k = false;
        bool ux0_added = false;
        st.config_updated = patchTaihenConfig("ux0:tai/config.txt", has_kskprx, ux0_k, ux0_added);
        st.kernel_plugin_ok = ux0_k;
        if (ux0_added || ur0_added) st.kernel_added_now = true;
    } else {
        bool k_added = false;
        st.config_updated = patchTaihenConfig(st.config_path, has_kskprx, st.kernel_plugin_ok, k_added);
        if (k_added) st.kernel_added_now = true;
    }

    if (st.kernel_added_now) {
        st.detail = "Reboot Vita";
    } else if (!st.adrenaline_installed) {
        st.detail = "No Adrenaline";
    } else if (!st.abm_modules_ok) {
        st.detail = "Patch ABM";
    } else if (!st.kernel_plugin_ok) {
        st.detail = "No Kernel";
    } else if (st.adr_family == AdrenalineFamily::ISAGE_V8) {
        st.detail = st.isage_v81 ? "ABM v8.1 OK" : "ABM v8 OK";
    } else {
        st.detail = "ABM v7 OK";
    }
    return st;
}
