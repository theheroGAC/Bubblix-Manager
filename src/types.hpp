#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

enum class GameType : uint8_t {
    PSP_ISO = 0,
    PSP_CSO = 1,
    PSP_PSN = 2,
    PS1_PBP = 3,
    PSP_HOMEBREW = 4,
    PSP_DAX = 5,
    PSP_ZSO = 6
};

enum class UmdDriver : int {
    DEFAULT = 0,
    INFERNO = 1,
    MARCH33 = 2,
    NP9660 = 3
};

enum class BootMode : int {
    EBOOT_BIN = 0,
    EBOOT_OLD = 1,
    BOOT_BIN = 2
};

enum class TemplateStyle : int {
    STYLE_A1 = 0,
    STYLE_A2 = 1,
    STYLE_A3 = 2,
    STYLE_A4 = 3,
    STYLE_A5 = 4,
    STYLE_PSMOBILE = 5,
    STYLE_PSPEMU = 6,
    STYLE_PS1EMU = 7
};

enum class FilterMode : int {
    ALL = 0,
    PSP = 1,
    PS1 = 2,
    HOMEBREW = 3,
    INSTALLED = 4,
    MISSING = 5,
    ORPHANS = 6
};

enum class PartitionFilter : int {
    ALL = 0,
    UX0 = 1,
    UMA0 = 2,
    IMC0 = 3,
    XMC0 = 4
};

enum class SortMode : int {
    TITLE_ASC = 0,
    TITLE_DESC = 1,
    TYPE = 2,
    PARTITION = 3,
    SIZE_DESC = 4,
    BUBBLE_STATUS = 5
};

struct BubbleConfig {
    std::string title_id;
    std::string game_id;
    std::string title;
    std::string game_path;
    GameType game_type = GameType::PSP_ISO;
    int umd_driver = 0;
    int boot_mode = 0;
    bool plugins_game = true;
    bool plugins_pops = true;
    bool custom_startdat = false;
    bool auto_savestate = false;
    int savestate_slot = 0;
    int template_style = 0;
    int bg_color = 0;
    int psbutton_mode = 0;
    bool suspend_threads = true;
    int cpu_speed = 0;
    bool high_memory = false;
    bool nonpdrm_plugin = false;
    int icon_frame = 0;
    int gfx_filter = -1;
    int smooth_gfx = -1;
    int ps1_screen_mode = 0;
    int skip_logo = -1;
    std::string custom_icon_path;
    std::string custom_bg_path;
    std::string custom_startup_path;
};

struct GameEntry {
    int uid = 0;
    std::string path;
    std::string partition;
    std::string title;
    std::string game_id;
    GameType type = GameType::PSP_ISO;
    uint64_t size = 0;
    int64_t mtime = 0;
    bool selected = false;
    bool favorite = false;
    bool has_bubble = false;
    bool is_orphan = false;
    std::string bubble_title_id;
    BubbleConfig bubble_cfg;
};

struct AppUpdateInfo {
    bool checked = false;
    bool check_ok = false;
    bool update_available = false;
    std::string latest_version;
    std::string release_name;
    std::string changelog;
    std::string vpk_url;
    std::string error_msg;
};

enum class AdrenalineFamily : uint8_t {
    UNKNOWN = 0,
    THEFLOW_V7 = 1,
    ISAGE_V8 = 2
};

enum class AdrPatchAction : uint8_t {
    CHECK_OR_AUTO = 0,
    INSTALL_V7 = 1,
    INSTALL_V8 = 2,
    RESTORE_BACKUP = 3
};

struct TaihenStatus {
    bool adrenaline_installed = false;
    bool kernel_plugin_ok = false;
    bool kernel_added_now = false;
    bool booter_installed = false;
    bool abm_modules_ok = false;
    bool has_backup = false;
    bool isage_v81_stock = false;
    bool isage_v81 = false;
    bool config_updated = false;
    AdrenalineFamily adr_family = AdrenalineFamily::UNKNOWN;
    std::string config_path;
    std::string booter_path;
    std::string detail;
};

struct OperationProgress {
    std::atomic<bool> active{false};
    std::atomic<bool> finished{false};
    std::atomic<bool> success{true};
    std::atomic<bool> show_modal{true};
    std::atomic<int> current{0};
    std::atomic<int> total{0};
    std::atomic<float> fraction{0.0f};
    std::string op_title;
    std::string current_item;
    std::string status_msg;
};
