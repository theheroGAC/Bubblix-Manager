#include <psp2/appmgr.h>
#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <taihen.h>

#define BUBBLIX_ACTIVE_CFG "ux0:data/Bubblix/active_boot.cfg"
#define BUBBLIX_BUBBLES_DIR "ux0:data/Bubblix/bubbles"
#define BUBBLIX_ASSETS_DIR "ux0:data/Bubblix/assets"
#define BUBBLIX_PSP_PRX "ux0:data/Bubblix/bubblix_psp.prx"
#define BUBBLIX_PSP_BOOT "ux0:data/Bubblix/psp_boot.bin"
#define BUBBLIX_TMP_VSH "ux0:data/Bubblix/tmp_vsh.txt"
#define BUBBLIX_TMP_PLUGINS "ux0:data/Bubblix/tmp_plugins.txt"
#define BUBBLIX_TMP_EPI "ux0:data/Bubblix/tmp_epi.txt"
#define BUBBLIX_LAUNCH_MAGIC 0x42424C58U
#define MAX_HOOKS 32

typedef struct {
    int active;
    char title_id[16];
    char game_id[16];
    char path[512];
    char dir_path[512];
    char rel_pspemu[512];
    char type[32];
    int umd_driver;
    int boot_mode;
    int plugins_game;
    int plugins_pops;
    int custom_startdat;
    int auto_savestate;
    int savestate_slot;
} BubblixBootConfig;

typedef struct {
    uint32_t magic;
    uint32_t apitype;
    uint32_t content_kind;
    uint32_t umd_driver;
    char file_path[128];
    char umd_path[128];
    char argp[128];
    char key[16];
    char ps1_id[16];
    uint8_t reserved[96];
} BubblixPspLaunch;

static BubblixBootConfig g_cfg;
static volatile int g_boot_bin_armed = 0;
static volatile int g_adr_user_hooked = 0;
static int g_built_vsh = 0;
static int g_built_plugins = 0;
static int g_built_epi = 0;

static SceUID g_hook_uids[MAX_HOOKS];
static tai_hook_ref_t g_hook_refs[MAX_HOOKS];
static int g_hook_count = 0;

static tai_hook_ref_t g_m_open_lk;
static tai_hook_ref_t g_m_open_if;
static tai_hook_ref_t g_m_stat_lk;
static tai_hook_ref_t g_m_stat_if;
static tai_hook_ref_t g_m_dopen_lk;
static tai_hook_ref_t g_m_dopen_if;

static tai_hook_ref_t g_u_open_lk;
static tai_hook_ref_t g_u_open_if;
static tai_hook_ref_t g_u_stat_lk;
static tai_hook_ref_t g_u_stat_if;
static tai_hook_ref_t g_u_dopen_lk;
static tai_hook_ref_t g_u_dopen_if;

static void trim_str(char *s) {
    int len = (int)sceClibStrnlen(s, 511);
    while (len > 0 && (s[len - 1] == '\r' || s[len - 1] == '\n' || s[len - 1] == ' ' || s[len - 1] == '\t')) {
        s[len - 1] = '\0';
        len--;
    }
    int start = 0;
    while (s[start] == ' ' || s[start] == '\t') {
        start++;
    }
    if (start > 0) {
        sceClibMemmove(s, s + start, (SceSize)(len - start + 1));
    }
}

static int ci_ends_with(const char *str, const char *suffix) {
    if (!str || !suffix) {
        return 0;
    }
    SceSize sl = sceClibStrnlen(str, 511);
    SceSize xl = sceClibStrnlen(suffix, 127);
    if (sl < xl) {
        return 0;
    }
    return sceClibStrncasecmp(str + sl - xl, suffix, xl) == 0;
}

static int parse_int_val(const char *v) {
    int sign = 1;
    int res = 0;
    if (*v == '-') {
        sign = -1;
        v++;
    }
    while (*v >= '0' && *v <= '9') {
        res = res * 10 + (*v - '0');
        v++;
    }
    return res * sign;
}

static uint32_t read_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int read_file_buf(const char *path, void *buf, SceSize max_sz) {
    SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (fd < 0) {
        return -1;
    }
    int rd = (int)sceIoRead(fd, buf, max_sz);
    sceIoClose(fd);
    return rd;
}

static int write_file_buf(const char *path, const void *buf, SceSize sz) {
    SceUID fd = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fd < 0) {
        return -1;
    }
    int wr = (int)sceIoWrite(fd, buf, sz);
    sceIoClose(fd);
    return wr;
}

static void parse_cfg_text(const char *text, int is_active_file) {
    char line[600];
    int pos = 0;
    while (text[pos] != '\0') {
        int lp = 0;
        while (text[pos] != '\0' && text[pos] != '\n' && lp < 599) {
            if (text[pos] != '\r') {
                line[lp++] = text[pos];
            }
            pos++;
        }
        if (text[pos] == '\n') {
            pos++;
        }
        line[lp] = '\0';
        trim_str(line);
        if (line[0] == '\0') {
            continue;
        }
        char *eq = sceClibStrchr(line, '=');
        if (!eq) {
            continue;
        }
        *eq = '\0';
        char *key = line;
        char *val = eq + 1;
        trim_str(key);
        trim_str(val);
        if (is_active_file) {
            if (sceClibStrcmp(key, "ACTIVE") == 0) {
                g_cfg.active = parse_int_val(val);
            } else if (sceClibStrcmp(key, "TITLE_ID") == 0) {
                sceClibStrncpy(g_cfg.title_id, val, sizeof(g_cfg.title_id) - 1);
            }
        } else {
            if (sceClibStrcmp(key, "TITLE_ID") == 0) {
                sceClibStrncpy(g_cfg.title_id, val, sizeof(g_cfg.title_id) - 1);
            } else if (sceClibStrcmp(key, "GAME_ID") == 0) {
                sceClibStrncpy(g_cfg.game_id, val, sizeof(g_cfg.game_id) - 1);
            } else if (sceClibStrcmp(key, "PATH") == 0) {
                sceClibStrncpy(g_cfg.path, val, sizeof(g_cfg.path) - 1);
            } else if (sceClibStrcmp(key, "TYPE") == 0) {
                sceClibStrncpy(g_cfg.type, val, sizeof(g_cfg.type) - 1);
            } else if (sceClibStrcmp(key, "UMD_DRIVER") == 0) {
                g_cfg.umd_driver = parse_int_val(val);
            } else if (sceClibStrcmp(key, "BOOT_MODE") == 0) {
                g_cfg.boot_mode = parse_int_val(val);
            } else if (sceClibStrcmp(key, "PLUGINS_GAME") == 0) {
                g_cfg.plugins_game = parse_int_val(val);
            } else if (sceClibStrcmp(key, "PLUGINS_POPS") == 0) {
                g_cfg.plugins_pops = parse_int_val(val);
            } else if (sceClibStrcmp(key, "CUSTOM_STARTDAT") == 0) {
                g_cfg.custom_startdat = parse_int_val(val);
            } else if (sceClibStrcmp(key, "AUTO_SAVESTATE") == 0) {
                g_cfg.auto_savestate = parse_int_val(val);
            } else if (sceClibStrcmp(key, "SAVESTATE_SLOT") == 0) {
                g_cfg.savestate_slot = parse_int_val(val);
            }
        }
    }
}

static void extract_paths_and_prepare_launch(void) {
    g_cfg.rel_pspemu[0] = '\0';
    g_cfg.dir_path[0] = '\0';

    const char *p = sceClibStrstr(g_cfg.path, "pspemu/");
    if (!p) {
        p = sceClibStrstr(g_cfg.path, "pspemu\\");
    }
    if (p) {
        sceClibStrncpy(g_cfg.rel_pspemu, p + 7, sizeof(g_cfg.rel_pspemu) - 1);
    }

    sceClibStrncpy(g_cfg.dir_path, g_cfg.path, sizeof(g_cfg.dir_path) - 1);
    char *slash = sceClibStrrchr(g_cfg.dir_path, '/');
    if (slash) {
        *slash = '\0';
    }

    BubblixPspLaunch lb;
    sceClibMemset(&lb, 0, sizeof(lb));
    lb.magic = BUBBLIX_LAUNCH_MAGIC;
    lb.umd_driver = (uint32_t)g_cfg.umd_driver;

    int is_pbp = 0;
    int is_ps1 = 0;
    int is_npdrm = 0;
    char ps1_id[16];
    sceClibMemset(ps1_id, 0, sizeof(ps1_id));

    SceUID fd = sceIoOpen(g_cfg.path, SCE_O_RDONLY, 0);
    if (fd >= 0) {
        uint8_t hdr[40];
        if (sceIoRead(fd, hdr, sizeof(hdr)) == (SceSSize)sizeof(hdr)) {
            if (hdr[0] == 0x00 && hdr[1] == 'P' && hdr[2] == 'B' && hdr[3] == 'P') {
                is_pbp = 1;
                uint32_t psar_off = read_le32(&hdr[0x24]);
                uint8_t psar[16];
                sceClibMemset(psar, 0, sizeof(psar));
                if (sceIoLseek(fd, (SceOff)psar_off, SCE_SEEK_SET) >= 0 && sceIoRead(fd, psar, sizeof(psar)) >= 12) {
                    if (sceClibMemcmp(psar, "PSISOIMG0000", 12) == 0 || sceClibMemcmp(psar, "PSTITLEIMG000000", 16) == 0) {
                        is_ps1 = 1;
                        if (sceIoLseek(fd, 0x130, SCE_SEEK_SET) >= 0) {
                            sceIoRead(fd, ps1_id, 9);
                            ps1_id[9] = '\0';
                        }
                    } else if (sceClibMemcmp(psar, "NPUMDIMG", 8) == 0) {
                        is_npdrm = 1;
                    }
                }
            }
        }
        sceIoClose(fd);
    } else if (ci_ends_with(g_cfg.path, ".pbp")) {
        is_pbp = 1;
        if (sceClibStrcmp(g_cfg.type, "3") == 0) {
            is_ps1 = 1;
        } else if (sceClibStrcmp(g_cfg.type, "2") == 0) {
            is_npdrm = 1;
        }
    }

    if (is_pbp) {
        sceClibStrncpy(lb.file_path, "ms0:/PSP/GAME/__BUBBLIX__/EBOOT.PBP", sizeof(lb.file_path) - 1);
        if (is_ps1) {
            lb.content_kind = 3;
            lb.apitype = 0x144U;
            sceClibStrncpy(lb.argp, lb.file_path, sizeof(lb.argp) - 1);
            sceClibStrncpy(lb.key, "pops", sizeof(lb.key) - 1);
            int valid_id = (sceClibStrnlen(ps1_id, 15) == 9);
            if (!valid_id && sceClibStrnlen(g_cfg.game_id, 15) >= 9) {
                sceClibStrncpy(ps1_id, g_cfg.game_id, 9);
                ps1_id[9] = '\0';
                valid_id = 1;
            }
            sceClibStrncpy(lb.ps1_id, valid_id ? ps1_id : "SLUS00000", sizeof(lb.ps1_id) - 1);
        } else if (is_npdrm) {
            lb.content_kind = 2;
            lb.apitype = 0x123U;
            sceClibStrncpy(lb.argp, "disc0:/PSP_GAME/SYSDIR/EBOOT.BIN", sizeof(lb.argp) - 1);
            sceClibStrncpy(lb.key, "umdemu", sizeof(lb.key) - 1);
        } else {
            lb.content_kind = 0;
            lb.apitype = 0x141U;
            sceClibStrncpy(lb.argp, lb.file_path, sizeof(lb.argp) - 1);
            sceClibStrncpy(lb.key, "game", sizeof(lb.key) - 1);
        }
    } else {
        lb.content_kind = 1;
        lb.apitype = 0x120U;
        if (ci_ends_with(g_cfg.path, ".cso")) {
            sceClibStrncpy(lb.umd_path, "ms0:/__BUBBLIX_GAME__.cso", sizeof(lb.umd_path) - 1);
        } else {
            sceClibStrncpy(lb.umd_path, "ms0:/__BUBBLIX_GAME__.iso", sizeof(lb.umd_path) - 1);
        }
        if (g_cfg.boot_mode == 1) {
            sceClibStrncpy(lb.argp, "disc0:/PSP_GAME/SYSDIR/EBOOT.OLD", sizeof(lb.argp) - 1);
        } else if (g_cfg.boot_mode == 2) {
            sceClibStrncpy(lb.argp, "disc0:/PSP_GAME/SYSDIR/BOOT.BIN", sizeof(lb.argp) - 1);
        } else {
            sceClibStrncpy(lb.argp, "disc0:/PSP_GAME/SYSDIR/EBOOT.BIN", sizeof(lb.argp) - 1);
        }
        sceClibStrncpy(lb.file_path, lb.argp, sizeof(lb.file_path) - 1);
        sceClibStrncpy(lb.key, "umdemu", sizeof(lb.key) - 1);
    }

    if (write_file_buf(BUBBLIX_PSP_BOOT, &lb, sizeof(lb)) == (int)sizeof(lb)) {
        g_boot_bin_armed = 1;
    }
}

static void build_virtual_plugin_list(const char *orig_path, const char *dst_path, const char *prepend_line, int *built_flag) {
    if (*built_flag) {
        return;
    }
    char buf[4096];
    int used = 0;
    SceSize plen = sceClibStrnlen(prepend_line, 120);
    if (plen < sizeof(buf)) {
        sceClibMemcpy(buf, prepend_line, plen);
        used = (int)plen;
    }
    SceUID fd = sceIoOpen(orig_path, SCE_O_RDONLY, 0);
    if (fd >= 0) {
        int avail = (int)sizeof(buf) - used - 2;
        if (avail > 0) {
            int rd = (int)sceIoRead(fd, buf + used, (SceSize)avail);
            if (rd > 0) {
                used += rd;
            }
        }
        sceIoClose(fd);
    }
    write_file_buf(dst_path, buf, (SceSize)used);
    *built_flag = 1;
}

static const char *resolve_redirect_path(const char *path, char *out_buf, SceSize out_sz, int is_open, int is_stat, int *block_noent) {
    *block_noent = 0;
    if (!path || !g_cfg.active) {
        return path;
    }

    if (sceClibStrstr(path, "__BUBBLIX_BOOT__.bin") != NULL) {
        if (!g_boot_bin_armed) {
            *block_noent = 1;
            return path;
        }
        if (is_open) {
            g_boot_bin_armed = 0;
        }
        return BUBBLIX_PSP_BOOT;
    }

    if (sceClibStrstr(path, "__BUBBLIX_PRX__") != NULL) {
        return BUBBLIX_PSP_PRX;
    }

    if (sceClibStrstr(path, "__BUBBLIX_GAME__") != NULL) {
        return g_cfg.path;
    }

    const char *sub_dir = sceClibStrstr(path, "__BUBBLIX__/");
    if (sub_dir != NULL) {
        const char *sub = sub_dir + 12;
        if (sub[0] == '\0') {
            return g_cfg.dir_path;
        }
        if (sceClibStrncasecmp(sub, "EBOOT.PBP", 10) == 0) {
            return g_cfg.path;
        }
        sceClibSnprintf(out_buf, out_sz, "%s/%s", g_cfg.dir_path, sub);
        return out_buf;
    }

    if (ci_ends_with(path, "/__BUBBLIX__") || ci_ends_with(path, ":__BUBBLIX__")) {
        return g_cfg.dir_path;
    }

    if (g_boot_bin_armed) {
        if (ci_ends_with(path, "/seplugins/vsh.txt") || ci_ends_with(path, ":seplugins/vsh.txt")) {
            build_virtual_plugin_list(path, BUBBLIX_TMP_VSH, "ms0:/__BUBBLIX_PRX__ 1\n", &g_built_vsh);
            return BUBBLIX_TMP_VSH;
        }
        if (ci_ends_with(path, "/seplugins/plugins.txt") || ci_ends_with(path, ":seplugins/plugins.txt")) {
            build_virtual_plugin_list(path, BUBBLIX_TMP_PLUGINS, "always, ms0:/__BUBBLIX_PRX__, on\n", &g_built_plugins);
            return BUBBLIX_TMP_PLUGINS;
        }
        if (ci_ends_with(path, "/seplugins/EPIplugins.txt") || ci_ends_with(path, ":seplugins/EPIplugins.txt")) {
            SceIoStat est;
            if (g_built_epi || sceIoGetstat(path, &est) >= 0) {
                build_virtual_plugin_list(path, BUBBLIX_TMP_EPI, "always, ms0:/__BUBBLIX_PRX__, on\n", &g_built_epi);
                return BUBBLIX_TMP_EPI;
            }
            if (is_stat) {
                return path;
            }
        }
    }

    if (!g_cfg.plugins_game && (ci_ends_with(path, "/seplugins/game.txt") || ci_ends_with(path, ":seplugins/game.txt"))) {
        *block_noent = 1;
        return path;
    }
    if (!g_cfg.plugins_pops && (ci_ends_with(path, "/seplugins/pops.txt") || ci_ends_with(path, ":seplugins/pops.txt"))) {
        *block_noent = 1;
        return path;
    }

    if (g_cfg.custom_startdat && (ci_ends_with(path, "/startdat.bin") || ci_ends_with(path, "/bootlogo.png"))) {
        sceClibSnprintf(out_buf, out_sz, "%s/%s/bootlogo.png", BUBBLIX_ASSETS_DIR, g_cfg.title_id);
        SceIoStat st;
        if (sceIoGetstat(out_buf, &st) >= 0) {
            return out_buf;
        }
    }

    if (g_cfg.rel_pspemu[0] != '\0' && sceClibStrncasecmp(g_cfg.path, "ux0:", 4) != 0) {
        const char *sub = sceClibStrstr(path, "ux0:pspemu/");
        if (!sub) {
            sub = sceClibStrstr(path, "ux0:/pspemu/");
        }
        if (sub) {
            const char *rel = sceClibStrstr(sub, "pspemu/");
            if (rel && sceClibStrncasecmp(rel + 7, g_cfg.rel_pspemu, sceClibStrnlen(g_cfg.rel_pspemu, 511)) == 0) {
                sceClibStrncpy(out_buf, g_cfg.path, out_sz - 1);
                out_buf[out_sz - 1] = '\0';
                return out_buf;
            }
        }
    }
    return path;
}

static SceUID hook_m_open_lk(const char *file, int flags, SceMode mode) {
    char tmp[512];
    int block = 0;
    const char *target = resolve_redirect_path(file, tmp, sizeof(tmp), 1, 0, &block);
    if (block) return (SceUID)0x80010002;
    return TAI_CONTINUE(SceUID, g_m_open_lk, target, flags, mode);
}

static SceUID hook_m_open_if(const char *file, int flags, SceMode mode, void *opt) {
    char tmp[512];
    int block = 0;
    const char *target = resolve_redirect_path(file, tmp, sizeof(tmp), 1, 0, &block);
    if (block) return (SceUID)0x80010002;
    return TAI_CONTINUE(SceUID, g_m_open_if, target, flags, mode, opt);
}

static int hook_m_stat_lk(const char *file, SceIoStat *stat) {
    char tmp[512];
    int block = 0;
    const char *target = resolve_redirect_path(file, tmp, sizeof(tmp), 0, 1, &block);
    if (block) return (int)0x80010002;
    return TAI_CONTINUE(int, g_m_stat_lk, target, stat);
}

static int hook_m_stat_if(const char *file, SceIoStat *stat) {
    char tmp[512];
    int block = 0;
    const char *target = resolve_redirect_path(file, tmp, sizeof(tmp), 0, 1, &block);
    if (block) return (int)0x80010002;
    return TAI_CONTINUE(int, g_m_stat_if, target, stat);
}

static SceUID hook_m_dopen_lk(const char *dirname) {
    char tmp[512];
    int block = 0;
    const char *target = resolve_redirect_path(dirname, tmp, sizeof(tmp), 0, 0, &block);
    if (block) return (SceUID)0x80010002;
    return TAI_CONTINUE(SceUID, g_m_dopen_lk, target);
}

static SceUID hook_m_dopen_if(const char *dirname) {
    char tmp[512];
    int block = 0;
    const char *target = resolve_redirect_path(dirname, tmp, sizeof(tmp), 0, 0, &block);
    if (block) return (SceUID)0x80010002;
    return TAI_CONTINUE(SceUID, g_m_dopen_if, target);
}

static SceUID hook_u_open_lk(const char *file, int flags, SceMode mode) {
    char tmp[512];
    int block = 0;
    const char *target = resolve_redirect_path(file, tmp, sizeof(tmp), 1, 0, &block);
    if (block) return (SceUID)0x80010002;
    return TAI_CONTINUE(SceUID, g_u_open_lk, target, flags, mode);
}

static SceUID hook_u_open_if(const char *file, int flags, SceMode mode, void *opt) {
    char tmp[512];
    int block = 0;
    const char *target = resolve_redirect_path(file, tmp, sizeof(tmp), 1, 0, &block);
    if (block) return (SceUID)0x80010002;
    return TAI_CONTINUE(SceUID, g_u_open_if, target, flags, mode, opt);
}

static int hook_u_stat_lk(const char *file, SceIoStat *stat) {
    char tmp[512];
    int block = 0;
    const char *target = resolve_redirect_path(file, tmp, sizeof(tmp), 0, 1, &block);
    if (block) return (int)0x80010002;
    return TAI_CONTINUE(int, g_u_stat_lk, target, stat);
}

static int hook_u_stat_if(const char *file, SceIoStat *stat) {
    char tmp[512];
    int block = 0;
    const char *target = resolve_redirect_path(file, tmp, sizeof(tmp), 0, 1, &block);
    if (block) return (int)0x80010002;
    return TAI_CONTINUE(int, g_u_stat_if, target, stat);
}

static SceUID hook_u_dopen_lk(const char *dirname) {
    char tmp[512];
    int block = 0;
    const char *target = resolve_redirect_path(dirname, tmp, sizeof(tmp), 0, 0, &block);
    if (block) return (SceUID)0x80010002;
    return TAI_CONTINUE(SceUID, g_u_dopen_lk, target);
}

static SceUID hook_u_dopen_if(const char *dirname) {
    char tmp[512];
    int block = 0;
    const char *target = resolve_redirect_path(dirname, tmp, sizeof(tmp), 0, 0, &block);
    if (block) return (SceUID)0x80010002;
    return TAI_CONTINUE(SceUID, g_u_dopen_if, target);
}

static void record_hook(SceUID uid, tai_hook_ref_t ref) {
    if (uid >= 0 && g_hook_count < MAX_HOOKS) {
        g_hook_uids[g_hook_count] = uid;
        g_hook_refs[g_hook_count] = ref;
        g_hook_count++;
    }
}

static void hook_module_io(const char *modname, int is_user_mod) {
    SceUID u;
    if (!is_user_mod) {
        u = taiHookFunctionImport(&g_m_open_lk, modname, TAI_ANY_LIBRARY, 0x6C60AC61, hook_m_open_lk);
        record_hook(u, g_m_open_lk);
        u = taiHookFunctionImport(&g_m_open_if, modname, TAI_ANY_LIBRARY, 0xCC67B6FD, hook_m_open_if);
        record_hook(u, g_m_open_if);
        u = taiHookFunctionImport(&g_m_stat_lk, modname, TAI_ANY_LIBRARY, 0xBCA5B623, hook_m_stat_lk);
        record_hook(u, g_m_stat_lk);
        u = taiHookFunctionImport(&g_m_stat_if, modname, TAI_ANY_LIBRARY, 0x8E7E11F2, hook_m_stat_if);
        record_hook(u, g_m_stat_if);
        u = taiHookFunctionImport(&g_m_dopen_lk, modname, TAI_ANY_LIBRARY, 0xA9283DD0, hook_m_dopen_lk);
        record_hook(u, g_m_dopen_lk);
        u = taiHookFunctionImport(&g_m_dopen_if, modname, TAI_ANY_LIBRARY, 0xE6E614B5, hook_m_dopen_if);
        record_hook(u, g_m_dopen_if);
    } else {
        u = taiHookFunctionImport(&g_u_open_lk, modname, TAI_ANY_LIBRARY, 0x6C60AC61, hook_u_open_lk);
        record_hook(u, g_u_open_lk);
        u = taiHookFunctionImport(&g_u_open_if, modname, TAI_ANY_LIBRARY, 0xCC67B6FD, hook_u_open_if);
        record_hook(u, g_u_open_if);
        u = taiHookFunctionImport(&g_u_stat_lk, modname, TAI_ANY_LIBRARY, 0xBCA5B623, hook_u_stat_lk);
        record_hook(u, g_u_stat_lk);
        u = taiHookFunctionImport(&g_u_stat_if, modname, TAI_ANY_LIBRARY, 0x8E7E11F2, hook_u_stat_if);
        record_hook(u, g_u_stat_if);
        u = taiHookFunctionImport(&g_u_dopen_lk, modname, TAI_ANY_LIBRARY, 0xA9283DD0, hook_u_dopen_lk);
        record_hook(u, g_u_dopen_lk);
        u = taiHookFunctionImport(&g_u_dopen_if, modname, TAI_ANY_LIBRARY, 0xE6E614B5, hook_u_dopen_if);
        record_hook(u, g_u_dopen_if);
    }
}

static int str_contains_ci(const char *hay, const char *needle) {
    if (!hay || !needle || !needle[0]) {
        return 0;
    }
    SceSize nl = sceClibStrnlen(needle, 63);
    SceSize hl = sceClibStrnlen(hay, 63);
    if (hl < nl) {
        return 0;
    }
    for (SceSize i = 0; i <= hl - nl; i++) {
        if (sceClibStrncasecmp(hay + i, needle, nl) == 0) {
            return 1;
        }
    }
    return 0;
}

static int try_hook_adrenaline_user(void) {
    if (g_adr_user_hooked) {
        return 1;
    }
    const char *names[4] = {"AdrenalineUser", "adrenaline_user", "adrenaline", "Adrenaline"};
    for (int i = 0; i < 4; i++) {
        tai_module_info_t minfo;
        minfo.size = sizeof(minfo);
        if (taiGetModuleInfo(names[i], &minfo) >= 0) {
            hook_module_io(names[i], 1);
            g_adr_user_hooked = 1;
            return 1;
        }
    }
    SceUID modids[64];
    SceSize mod_count = 64;
    if (sceKernelGetModuleList(0xFF, modids, &mod_count) >= 0) {
        for (SceSize i = 0; i < mod_count; i++) {
            SceKernelModuleInfo km;
            km.size = sizeof(km);
            if (sceKernelGetModuleInfo(modids[i], &km) >= 0) {
                if (str_contains_ci(km.module_name, "adren")) {
                    tai_module_info_t minfo;
                    minfo.size = sizeof(minfo);
                    if (taiGetModuleInfo(km.module_name, &minfo) >= 0) {
                        hook_module_io(km.module_name, 1);
                        g_adr_user_hooked = 1;
                        return 1;
                    }
                }
            }
        }
    }
    return 0;
}

static int hook_poll_thread(SceSize args, void *argp) {
    (void)args;
    (void)argp;
    for (int i = 0; i < 3000; i++) {
        if (try_hook_adrenaline_user()) {
            break;
        }
        sceKernelDelayThread(1000);
    }
    sceKernelExitDeleteThread(0);
    return 0;
}

static int load_active_bubble_config(void) {
    char cur_title[16];
    char app_param[1024];
    char buf[2048];
    char cfg_path[256];

    sceClibMemset(&g_cfg, 0, sizeof(g_cfg));
    g_cfg.plugins_game = 1;
    g_cfg.plugins_pops = 1;

    sceClibMemset(cur_title, 0, sizeof(cur_title));
    sceAppMgrAppParamGetString(0, 12, cur_title, sizeof(cur_title) - 1);

    if (sceClibStrncmp(cur_title, "BBLX", 4) == 0 && sceClibStrcmp(cur_title, "BBLX00000") != 0) {
        sceClibStrncpy(g_cfg.title_id, cur_title, sizeof(g_cfg.title_id) - 1);
        g_cfg.active = 1;
    } else if (sceClibStrcmp(cur_title, "PSPEMUCFW") == 0) {
        tai_module_info_t psp_mod;
        psp_mod.size = sizeof(psp_mod);
        if (taiGetModuleInfo("ScePspemu", &psp_mod) < 0) {
            return 0;
        }
        sceClibMemset(app_param, 0, sizeof(app_param));
        if (sceAppMgrGetAppParam(app_param) >= 0) {
            const char *tag = sceClibStrstr(app_param, "bubblix=");
            if (tag) {
                tag += 8;
                int i = 0;
                while (tag[i] != '\0' && tag[i] != '&' && i < 12) {
                    g_cfg.title_id[i] = tag[i];
                    i++;
                }
                g_cfg.title_id[i] = '\0';
                g_cfg.active = 1;
            }
        }
        int rd = read_file_buf(BUBBLIX_ACTIVE_CFG, buf, sizeof(buf) - 1);
        if (rd > 0) {
            buf[rd] = '\0';
            if (!g_cfg.active) {
                parse_cfg_text(buf, 1);
            }
            const char *cleared = "ACTIVE=0\n";
            write_file_buf(BUBBLIX_ACTIVE_CFG, cleared, 9);
        }
    }

    if (!g_cfg.active || g_cfg.title_id[0] == '\0') {
        return 0;
    }

    sceClibSnprintf(cfg_path, sizeof(cfg_path), "%s/%s.cfg", BUBBLIX_BUBBLES_DIR, g_cfg.title_id);
    int rd = read_file_buf(cfg_path, buf, sizeof(buf) - 1);
    if (rd <= 0) {
        g_cfg.active = 0;
        return 0;
    }
    buf[rd] = '\0';
    parse_cfg_text(buf, 0);
    extract_paths_and_prepare_launch();
    return 1;
}

void _start() __attribute__((weak, alias("module_start")));

int module_start(SceSize argc, const void *args) {
    (void)argc;
    (void)args;

    if (!load_active_bubble_config()) {
        return SCE_KERNEL_START_NO_RESIDENT;
    }

    hook_module_io(TAI_MAIN_MODULE, 0);
    if (!try_hook_adrenaline_user()) {
        SceUID tid = sceKernelCreateThread("bubblix_hk", hook_poll_thread, 0x40, 0x4000, 0, 0, NULL);
        if (tid >= 0) {
            sceKernelStartThread(tid, 0, NULL);
        }
    }

    return SCE_KERNEL_START_SUCCESS;
}

int module_stop(SceSize argc, const void *args) {
    (void)argc;
    (void)args;

    for (int i = g_hook_count - 1; i >= 0; i--) {
        taiHookRelease(g_hook_uids[i], g_hook_refs[i]);
    }
    g_hook_count = 0;
    return SCE_KERNEL_STOP_SUCCESS;
}

int module_exit(void) {
    return module_stop(0, NULL);
}
