#pragma once

#include "bubble_manager.hpp"
#include "net_downloader.hpp"
#include "scanner.hpp"
#include "tex_cache.hpp"
#include "types.hpp"
#include <imgui.h>
#include <psp2/ctrl.h>
#include <psp2/touch.h>
#include <string>
#include <vector>

class BubblixUI {
public:
    void init();
    void shutdown();
    void beginInputFrame(const SceCtrlData &pad,
                         uint32_t prev_buttons,
                         const SceTouchData &touch,
                         const SceTouchPanelInfo *touch_info,
                         float dt);
    void render();
    bool isImeActive() const { return ime_active_; }

private:
    struct PickerEntry {
        std::string name;
        bool is_dir = false;
    };
    enum class PsIcon {
        CROSS = 0,
        CIRCLE,
        TRIANGLE,
        SQUARE,
        L1,
        R1,
        SELECT,
        START
    };

    void applyTheme();
    void rebuildFilteredIndices();
    void selectGameByFilteredPos(int pos);
    void syncEditorFromSelected();
    void drawAnimatedBackground(ImDrawList *dl);
    void drawHeaderBar();
    void drawLeftLibraryPanel();
    void drawCenterPreviewPanel();
    void drawRightInspectorPanel();
    void drawBottomCommandBar();
    void drawProgressModal();
    void drawRebootModal();
    void drawBatchWarnModal();
    void drawPsIcon(ImDrawList *dl, ImVec2 center, float radius, PsIcon icon);
    void drawTruncatedText(const char *text, float max_width, ImU32 color);
    std::string truncateToWidth(const char *text, float max_width);
    void triggerCreateSelectedBatch();
    void triggerCreateMissingBatch();
    void executeBatchWarn();

    LibraryScanner scanner_;
    BubbleManager bubble_mgr_;
    NetDownloader downloader_;
    TextureCache tex_cache_;
    TaihenStatus taihen_;
    OperationProgress progress_;

    std::vector<GameEntry> games_;
    std::vector<int> filtered_indices_;
    int selected_filtered_pos_ = -1;
    int selected_game_uid_ = -1;
    bool scroll_to_selected_ = false;

    char search_buf_[128] = {};
    char prev_search_buf_[128] = {};
    FilterMode filter_mode_ = FilterMode::ALL;
    PartitionFilter part_filter_ = PartitionFilter::ALL;
    SortMode sort_mode_ = SortMode::TITLE_ASC;
    int right_tab_ = 0;

    BubbleConfig editor_cfg_;
    char editor_title_buf_[128] = {};
    char cover_url_buf_[256] = "https://raw.githubusercontent.com/Andiweli/HexFlow-Covers/main/Covers";

    bool active_dl_refresh_ = false;
    std::string active_dl_game_id_;
    float anim_time_ = 0.0f;
    int bubble_count_ = 0;
    int selected_count_ = 0;
    int active_panel_ = 0;
    bool focus_panel_pending_ = true;
    bool pointer_mode_ = false;
    float cursor_x_ = 480.0f;
    float cursor_y_ = 272.0f;
    float last_touch_x_ = -1.0f;
    float last_touch_y_ = -1.0f;
    int touch_release_frames_ = 0;
    bool block_nav_switch_ = false;
    bool wait_ok_release_ = false;
    bool any_known_window_focused_ = false;
    bool show_reboot_modal_ = false;
    bool show_batch_warn_modal_ = false;
    int batch_warn_mode_ = 0;
    int batch_warn_count_ = 0;
    int left_focus_zone_ = 1;
    bool focus_left_filters_pending_ = false;
    bool left_filter_bottom_focused_ = false;
    bool left_filter_any_focused_ = false;
    bool left_filter_row2_right_focused_ = false;
    ImGuiID left_prev_nav_id_ = 0;
    bool left_zone0_down_check_ = false;
    float rstick_scroll_delta_ = 0.0f;
    float list_scroll_ = 0.0f;
    float list_scroll_target_ = 0.0f;
    bool list_follow_sel_ = true;
    bool drag_list_active_ = false;
    bool drag_list_moved_ = false;
    float drag_list_start_y_ = 0.0f;
    float drag_list_start_scroll_ = 0.0f;
    bool active_dl_batch_ = false;
    bool cover_url_dirty_ = false;
    int last_right_tab_ = 0;
    std::vector<std::string> custom_images_;
    void saveAppSettings();
    void refreshCustomImagesAndStorage();
    void applyFavoritesToGames();
    void triggerDownloadMissingHdBatch();
    void toggleSelectedFavorite();

    void openIme(int target);
    void pollIme();
    bool imeButton(const char *id, const char *text, const char *hint, float width, int target);
    void openFilePicker(int mode);
    void loadPickerDir(const std::string &dir);
    void applyPickedFile(const std::string &full_path);
    void drawFilePicker();
    void drawUpdateModal();
    void startUpdateCheck(bool silent);

    bool ime_active_ = false;
    int ime_target_ = 0;
    uint16_t ime_buf_[1032] = {};
    uint16_t ime_title_[130] = {};
    uint16_t ime_init_[1032] = {};

    bool show_file_picker_ = false;
    bool picker_open_pending_ = false;
    int picker_mode_ = 0;
    std::string picker_dir_;
    std::vector<PickerEntry> picker_entries_;

    bool show_update_modal_ = false;
    bool auto_check_updates_ = true;
    bool update_manual_pending_ = false;
    bool update_auto_shown_ = false;
    AppUpdateInfo update_info_;
    int preview_mode_ = 0;
};
