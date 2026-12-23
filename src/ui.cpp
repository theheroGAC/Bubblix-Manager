#include "ui.hpp"
#include "i18n.hpp"
#include "image_utils.hpp"
#include "settings.hpp"
#include "taihen_setup.hpp"
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <psp2/power.h>
#include <unordered_set>

namespace {

constexpr float kScreenW = 960.0f;
constexpr float kScreenH = 544.0f;

std::unordered_set<std::string> s_fav_paths;
std::vector<PartitionSpaceInfo> s_storage_spaces;

std::string toLowerAscii(const std::string &s) {
    std::string r = s;
    for (char &c : r) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return r;
}

void drawGoldStar(ImDrawList *dl, ImVec2 center, float r_outer, ImU32 col) {
    float r_inner = r_outer * 0.44f;
    ImVec2 pts[10];
    for (int i = 0; i < 10; i++) {
        float ang = -1.5707963f + static_cast<float>(i) * 0.6283185f;
        float rad = (i % 2 == 0) ? r_outer : r_inner;
        pts[i] = ImVec2(center.x + std::cos(ang) * rad, center.y + std::sin(ang) * rad);
    }
    for (int i = 0; i < 10; i++) {
        int j = (i + 1) % 10;
        dl->AddTriangleFilled(center, pts[i], pts[j], col);
    }
}

void formatBytesShort(uint64_t bytes, char *out, size_t out_sz) {
    double mb = static_cast<double>(bytes) / (1024.0 * 1024.0);
    if (mb >= 1024.0) {
        std::snprintf(out, out_sz, "%.1f GB", mb / 1024.0);
    } else {
        std::snprintf(out, out_sz, "%.0f MB", mb);
    }
}

bool drawCustomImageCombo(const char *combo_id,
                          float rw,
                          const std::vector<std::string> &files,
                          std::string &target_name,
                          bool allow_use_bg = false) {
    std::vector<const char *> items;
    int offset = allow_use_bg ? 2 : 1;
    items.reserve(files.size() + static_cast<size_t>(offset));
    items.push_back(I18n::tr(StrKey::CUSTOM_NONE));
    int cur_idx = 0;
    if (allow_use_bg) {
        items.push_back(I18n::tr(StrKey::CUSTOM_USE_BG));
        if (target_name == "@BG") {
            cur_idx = 1;
        }
    }
    for (size_t i = 0; i < files.size(); i++) {
        items.push_back(files[i].c_str());
        if (!target_name.empty() && target_name != "@BG" && strcasecmp(target_name.c_str(), files[i].c_str()) == 0) {
            cur_idx = static_cast<int>(i) + offset;
        }
    }
    ImGui::PushItemWidth(rw);
    bool changed = ImGui::Combo(combo_id, &cur_idx, items.data(), static_cast<int>(items.size()));
    ImGui::PopItemWidth();
    if (changed) {
        if (cur_idx <= 0) {
            target_name.clear();
        } else if (allow_use_bg && cur_idx == 1) {
            target_name = "@BG";
        } else {
            int f_idx = cur_idx - offset;
            if (f_idx >= 0 && f_idx < static_cast<int>(files.size())) {
                target_name = files[f_idx];
            } else {
                target_name.clear();
            }
        }
    }
    return changed;
}

bool containsCi(const std::string &hay, const char *needle) {
    if (!needle || needle[0] == '\0') return true;
    size_t nl = std::strlen(needle);
    if (hay.size() < nl) return false;
    for (size_t i = 0; i + nl <= hay.size(); i++) {
        if (strncasecmp(hay.c_str() + i, needle, nl) == 0) return true;
    }
    return false;
}

const char *gameTypeBadge(GameType t) {
    switch (t) {
        case GameType::PSP_ISO: return "ISO";
        case GameType::PSP_CSO: return "CSO";
        case GameType::PSP_PSN: return "PSN";
        case GameType::PS1_PBP: return "PS1";
        case GameType::PSP_HOMEBREW: return "HB";
        case GameType::PSP_DAX: return "DAX";
        case GameType::PSP_ZSO: return "ZSO";
        default: return "PSP";
    }
}

ImU32 gameTypeColor(GameType t) {
    switch (t) {
        case GameType::PSP_ISO: return IM_COL32(0, 195, 255, 255);
        case GameType::PSP_CSO: return IM_COL32(64, 224, 208, 255);
        case GameType::PSP_PSN: return IM_COL32(95, 165, 255, 255);
        case GameType::PS1_PBP: return IM_COL32(255, 166, 66, 255);
        case GameType::PSP_HOMEBREW: return IM_COL32(175, 120, 255, 255);
        case GameType::PSP_DAX: return IM_COL32(80, 232, 185, 255);
        case GameType::PSP_ZSO: return IM_COL32(72, 185, 255, 255);
        default: return IM_COL32(0, 210, 255, 255);
    }
}

}

void BubblixUI::applyTheme() {
    ImGuiStyle &st = ImGui::GetStyle();
    st.WindowPadding = ImVec2(10.0f, 8.0f);
    st.FramePadding = ImVec2(8.0f, 5.0f);
    st.ItemSpacing = ImVec2(8.0f, 6.0f);
    st.ItemInnerSpacing = ImVec2(6.0f, 4.0f);
    st.ScrollbarSize = 10.0f;
    st.WindowRounding = 8.0f;
    st.ChildRounding = 8.0f;
    st.FrameRounding = 6.0f;
    st.PopupRounding = 8.0f;
    st.ScrollbarRounding = 6.0f;
    st.GrabRounding = 6.0f;
    st.WindowBorderSize = 1.0f;
    st.ChildBorderSize = 1.0f;
    st.FrameBorderSize = 0.0f;
    st.AntiAliasedLines = true;
    st.AntiAliasedFill = true;

    ImVec4 *c = st.Colors;
    c[ImGuiCol_Text] = ImVec4(0.92f, 0.96f, 1.00f, 1.00f);
    c[ImGuiCol_TextDisabled] = ImVec4(0.50f, 0.58f, 0.68f, 1.00f);
    c[ImGuiCol_WindowBg] = ImVec4(0.071f, 0.086f, 0.122f, 1.00f);
    c[ImGuiCol_ChildBg] = ImVec4(0.094f, 0.118f, 0.168f, 0.92f);
    c[ImGuiCol_PopupBg] = ImVec4(0.086f, 0.106f, 0.153f, 0.98f);
    c[ImGuiCol_Border] = ImVec4(0.000f, 0.824f, 1.000f, 0.24f);
    c[ImGuiCol_FrameBg] = ImVec4(0.133f, 0.169f, 0.243f, 1.00f);
    c[ImGuiCol_FrameBgHovered] = ImVec4(0.165f, 0.220f, 0.320f, 1.00f);
    c[ImGuiCol_FrameBgActive] = ImVec4(0.000f, 0.550f, 0.720f, 1.00f);
    c[ImGuiCol_TitleBg] = ImVec4(0.071f, 0.086f, 0.122f, 1.00f);
    c[ImGuiCol_TitleBgActive] = ImVec4(0.094f, 0.125f, 0.188f, 1.00f);
    c[ImGuiCol_ScrollbarBg] = ImVec4(0.067f, 0.082f, 0.118f, 0.60f);
    c[ImGuiCol_ScrollbarGrab] = ImVec4(0.000f, 0.650f, 0.820f, 0.65f);
    c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.000f, 0.824f, 1.000f, 0.85f);
    c[ImGuiCol_ScrollbarGrabActive] = ImVec4(0.000f, 0.900f, 1.000f, 1.00f);
    c[ImGuiCol_CheckMark] = ImVec4(0.000f, 0.824f, 1.000f, 1.00f);
    c[ImGuiCol_SliderGrab] = ImVec4(0.000f, 0.824f, 1.000f, 0.90f);
    c[ImGuiCol_SliderGrabActive] = ImVec4(0.300f, 0.920f, 1.000f, 1.00f);
    c[ImGuiCol_Button] = ImVec4(0.125f, 0.185f, 0.285f, 1.00f);
    c[ImGuiCol_ButtonHovered] = ImVec4(0.000f, 0.640f, 0.820f, 0.90f);
    c[ImGuiCol_ButtonActive] = ImVec4(0.000f, 0.824f, 1.000f, 1.00f);
    c[ImGuiCol_Header] = ImVec4(0.000f, 0.620f, 0.800f, 0.42f);
    c[ImGuiCol_HeaderHovered] = ImVec4(0.000f, 0.720f, 0.900f, 0.55f);
    c[ImGuiCol_HeaderActive] = ImVec4(0.000f, 0.824f, 1.000f, 0.75f);
    c[ImGuiCol_Separator] = ImVec4(0.000f, 0.824f, 1.000f, 0.20f);
    c[ImGuiCol_NavHighlight] = ImVec4(0.000f, 0.880f, 1.000f, 1.00f);
    c[ImGuiCol_ModalWindowDarkening] = ImVec4(0.03f, 0.04f, 0.07f, 0.78f);
}

void BubblixUI::init() {
    applyTheme();
    AppSettingsData sdata;
    sdata.language = static_cast<int>(I18n::getLang());
    sdata.cover_url = cover_url_buf_;
    sdata.filter_mode = static_cast<int>(filter_mode_);
    sdata.part_filter = static_cast<int>(part_filter_);
    sdata.sort_mode = static_cast<int>(sort_mode_);
    AppSettings::load(sdata);
    if (sdata.has_saved_lang) {
        I18n::setLang(static_cast<AppLang>(sdata.language));
    }
    std::snprintf(cover_url_buf_, sizeof(cover_url_buf_), "%s", sdata.cover_url.c_str());
    filter_mode_ = static_cast<FilterMode>(sdata.filter_mode);
    part_filter_ = static_cast<PartitionFilter>(sdata.part_filter);
    sort_mode_ = static_cast<SortMode>(sdata.sort_mode);

    AppSettings::loadFavorites(s_fav_paths);
    refreshCustomImagesAndStorage();

    taihen_ = TaihenSetup::checkAndInstall(true);
    if (taihen_.kernel_added_now) {
        show_reboot_modal_ = true;
    }
    tex_cache_.start();

    bool had_cache = scanner_.loadCache(games_);
    if (had_cache) {
        applyFavoritesToGames();
        rebuildFilteredIndices();
        if (!filtered_indices_.empty()) {
            selectGameByFilteredPos(0);
        }
    }
    scanner_.startAsyncScan(false, &progress_, !had_cache);
}

void BubblixUI::saveAppSettings() {
    AppSettingsData sdata;
    sdata.has_saved_lang = true;
    sdata.language = static_cast<int>(I18n::getLang());
    sdata.cover_url = cover_url_buf_;
    sdata.filter_mode = static_cast<int>(filter_mode_);
    sdata.part_filter = static_cast<int>(part_filter_);
    sdata.sort_mode = static_cast<int>(sort_mode_);
    AppSettings::save(sdata);
}

void BubblixUI::refreshCustomImagesAndStorage() {
    custom_images_ = AppSettings::listCustomImages();
    s_storage_spaces = AppSettings::queryPartitionSpaces();
}

void BubblixUI::applyFavoritesToGames() {
    for (auto &g : games_) {
        g.favorite = (s_fav_paths.count(toLowerAscii(g.path)) > 0);
    }
}

void BubblixUI::toggleSelectedFavorite() {
    if (selected_filtered_pos_ < 0 || selected_filtered_pos_ >= static_cast<int>(filtered_indices_.size())) return;
    auto &g = games_[filtered_indices_[selected_filtered_pos_]];
    g.favorite = !g.favorite;
    std::string lp = toLowerAscii(g.path);
    if (g.favorite) {
        s_fav_paths.insert(lp);
    } else {
        s_fav_paths.erase(lp);
    }
    AppSettings::saveFavorites(games_);
    rebuildFilteredIndices();
    scroll_to_selected_ = true;
}

void BubblixUI::triggerDownloadMissingHdBatch() {
    std::vector<std::string> ids;
    std::unordered_set<std::string> seen;
    for (const auto &g : games_) {
        if (!g.game_id.empty() && seen.insert(g.game_id).second) {
            ids.push_back(g.game_id);
        }
    }
    if (!ids.empty()) {
        active_dl_batch_ = true;
        active_dl_refresh_ = false;
        active_dl_game_id_.clear();
        downloader_.startDownloadMissingBatch(ids, cover_url_buf_, &progress_);
    }
}

void BubblixUI::shutdown() {
    tex_cache_.stop();
    downloader_.termNet();
    bubble_mgr_.shutdownPromoter();
}

void BubblixUI::rebuildFilteredIndices() {
    filtered_indices_.clear();
    bubble_count_ = 0;
    selected_count_ = 0;

    for (int i = 0; i < static_cast<int>(games_.size()); i++) {
        const auto &g = games_[i];
        if (g.has_bubble) bubble_count_++;
        if (g.selected) selected_count_++;

        if (part_filter_ == PartitionFilter::UX0 && g.partition != "ux0:") continue;
        if (part_filter_ == PartitionFilter::UMA0 && g.partition != "uma0:") continue;
        if (part_filter_ == PartitionFilter::IMC0 && g.partition != "imc0:") continue;
        if (part_filter_ == PartitionFilter::XMC0 && g.partition != "xmc0:") continue;

        bool type_ok = true;
        switch (filter_mode_) {
            case FilterMode::PSP:
                type_ok = (g.type == GameType::PSP_ISO || g.type == GameType::PSP_CSO ||
                           g.type == GameType::PSP_PSN || g.type == GameType::PSP_DAX ||
                           g.type == GameType::PSP_ZSO);
                break;
            case FilterMode::PS1:
                type_ok = (g.type == GameType::PS1_PBP);
                break;
            case FilterMode::HOMEBREW:
                type_ok = (g.type == GameType::PSP_HOMEBREW);
                break;
            case FilterMode::INSTALLED:
                type_ok = g.has_bubble;
                break;
            case FilterMode::MISSING:
                type_ok = !g.has_bubble;
                break;
            default:
                break;
        }
        if (!type_ok) continue;

        if (search_buf_[0] != '\0') {
            if (!containsCi(g.title, search_buf_) && !containsCi(g.game_id, search_buf_) && !containsCi(g.bubble_title_id, search_buf_)) {
                continue;
            }
        }

        filtered_indices_.push_back(i);
    }

    SortMode sm = sort_mode_;
    std::sort(filtered_indices_.begin(), filtered_indices_.end(), [this, sm](int ia, int ib) {
        const GameEntry &a = games_[ia];
        const GameEntry &b = games_[ib];
        if (a.favorite != b.favorite) return a.favorite;
        switch (sm) {
            case SortMode::TITLE_DESC: {
                int c = strcasecmp(a.title.c_str(), b.title.c_str());
                if (c != 0) return c > 0;
                break;
            }
            case SortMode::TYPE:
                if (a.type != b.type) return static_cast<int>(a.type) < static_cast<int>(b.type);
                break;
            case SortMode::PARTITION: {
                int c = a.partition.compare(b.partition);
                if (c != 0) return c < 0;
                break;
            }
            case SortMode::SIZE_DESC:
                if (a.size != b.size) return a.size > b.size;
                break;
            case SortMode::BUBBLE_STATUS:
                if (a.has_bubble != b.has_bubble) return a.has_bubble;
                break;
            default: {
                int c = strcasecmp(a.title.c_str(), b.title.c_str());
                if (c != 0) return c < 0;
                break;
            }
        }
        int ct = strcasecmp(a.title.c_str(), b.title.c_str());
        if (ct != 0) return ct < 0;
        return a.uid < b.uid;
    });

    int new_sel_pos = -1;
    for (int pos = 0; pos < static_cast<int>(filtered_indices_.size()); pos++) {
        if (games_[filtered_indices_[pos]].uid == selected_game_uid_) {
            new_sel_pos = pos;
            break;
        }
    }

    if (new_sel_pos >= 0) {
        selected_filtered_pos_ = new_sel_pos;
    } else if (!filtered_indices_.empty()) {
        selected_filtered_pos_ = 0;
        selectGameByFilteredPos(0);
    } else {
        selected_filtered_pos_ = -1;
        selected_game_uid_ = -1;
    }
}

void BubblixUI::selectGameByFilteredPos(int pos) {
    if (pos < 0 || pos >= static_cast<int>(filtered_indices_.size())) {
        selected_filtered_pos_ = -1;
        selected_game_uid_ = -1;
        return;
    }
    selected_filtered_pos_ = pos;
    const auto &g = games_[filtered_indices_[pos]];
    selected_game_uid_ = g.uid;
    syncEditorFromSelected();
}

void BubblixUI::syncEditorFromSelected() {
    if (selected_filtered_pos_ < 0 || selected_filtered_pos_ >= static_cast<int>(filtered_indices_.size())) return;
    const auto &g = games_[filtered_indices_[selected_filtered_pos_]];
    editor_cfg_ = g.bubble_cfg;
    if (editor_cfg_.title.empty()) editor_cfg_.title = g.title;
    if (editor_cfg_.game_id.empty()) editor_cfg_.game_id = g.game_id;
    if (editor_cfg_.game_path.empty()) editor_cfg_.game_path = g.path;
    editor_cfg_.game_type = g.type;
    std::snprintf(editor_title_buf_, sizeof(editor_title_buf_), "%s", editor_cfg_.title.c_str());
}

void BubblixUI::beginInputFrame(const SceCtrlData &pad,
                              uint32_t prev_buttons,
                              const SceTouchData &touch,
                              const SceTouchPanelInfo *touch_info,
                              float dt) {
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2(kScreenW, kScreenH);
    io.DisplayFramebufferScale = ImVec2(1.0f, 1.0f);
    io.DeltaTime = dt;
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    std::memset(io.NavInputs, 0, sizeof(io.NavInputs));
    io.MouseWheel = 0.0f;

    uint32_t pressed = pad.buttons & ~prev_buttons;
    uint32_t ok_mask = I18n::isConfirmCross() ? SCE_CTRL_CROSS : SCE_CTRL_CIRCLE;
    uint32_t cancel_mask = I18n::isConfirmCross() ? SCE_CTRL_CIRCLE : SCE_CTRL_CROSS;
    constexpr uint32_t kBtnL = SCE_CTRL_LTRIGGER | SCE_CTRL_L1;
    constexpr uint32_t kBtnR = SCE_CTRL_RTRIGGER | SCE_CTRL_R1;

    if ((pad.buttons & ok_mask) == 0) {
        wait_ok_release_ = false;
    }

    float lsx = static_cast<float>(static_cast<int>(pad.lx) - 128);
    float lsy = static_cast<float>(static_cast<int>(pad.ly) - 128);
    const float dead = 24.0f;
    if (std::fabs(lsx) > dead || std::fabs(lsy) > dead) {
        pointer_mode_ = true;
        float nx = (std::fabs(lsx) > dead) ? ((lsx - (lsx > 0.0f ? dead : -dead)) / (127.0f - dead)) : 0.0f;
        float ny = (std::fabs(lsy) > dead) ? ((lsy - (lsy > 0.0f ? dead : -dead)) / (127.0f - dead)) : 0.0f;
        cursor_x_ += nx * 560.0f * dt;
        cursor_y_ += ny * 560.0f * dt;
        if (cursor_x_ < 0.0f) cursor_x_ = 0.0f;
        if (cursor_x_ > kScreenW - 1.0f) cursor_x_ = kScreenW - 1.0f;
        if (cursor_y_ < 0.0f) cursor_y_ = 0.0f;
        if (cursor_y_ > kScreenH - 1.0f) cursor_y_ = kScreenH - 1.0f;
    }

    if (pad.buttons & (SCE_CTRL_UP | SCE_CTRL_DOWN | SCE_CTRL_LEFT | SCE_CTRL_RIGHT)) {
        pointer_mode_ = false;
    }

    rstick_scroll_delta_ = 0.0f;
    float rsy = static_cast<float>(static_cast<int>(pad.ry) - 128);
    if (std::fabs(rsy) > 26.0f) {
        float ny = (rsy - (rsy > 0.0f ? 26.0f : -26.0f)) / (127.0f - 26.0f);
        io.MouseWheel = -ny * 10.0f * dt;
        rstick_scroll_delta_ = ny * 420.0f * dt;
    }

    if (touch.reportNum > 0) {
        float tx = 0.0f;
        float ty = 0.0f;
        if (touch_info) {
            float sx = static_cast<float>(touch_info->maxAaX - touch_info->minAaX);
            float sy = static_cast<float>(touch_info->maxAaY - touch_info->minAaY);
            tx = (static_cast<float>(touch.report[0].x - touch_info->minAaX) / sx) * kScreenW;
            ty = (static_cast<float>(touch.report[0].y - touch_info->minAaY) / sy) * kScreenH;
        } else {
            tx = static_cast<float>(touch.report[0].x) * (kScreenW / 1920.0f);
            ty = static_cast<float>(touch.report[0].y) * (kScreenH / 1088.0f);
        }
        if (tx < 0.0f) tx = 0.0f;
        if (tx > kScreenW - 1.0f) tx = kScreenW - 1.0f;
        if (ty < 0.0f) ty = 0.0f;
        if (ty > kScreenH - 1.0f) ty = kScreenH - 1.0f;

        pointer_mode_ = false;
        io.MouseDrawCursor = false;
        io.MousePos = ImVec2(tx, ty);
        io.MouseDown[0] = true;
        last_touch_x_ = tx;
        last_touch_y_ = ty;
        touch_release_frames_ = 2;
    } else if (touch_release_frames_ > 0) {
        io.MouseDrawCursor = false;
        io.MousePos = ImVec2(last_touch_x_, last_touch_y_);
        io.MouseDown[0] = false;
        touch_release_frames_--;
    } else if (pointer_mode_) {
        io.MouseDrawCursor = true;
        io.MousePos = ImVec2(cursor_x_, cursor_y_);
        io.MouseDown[0] = ((pad.buttons & ok_mask) != 0) && !wait_ok_release_;
    } else {
        io.MouseDrawCursor = false;
        io.MousePos = ImVec2(-FLT_MAX, -FLT_MAX);
        io.MouseDown[0] = false;
    }

    if (progress_.active.load() && progress_.show_modal.load()) {
        return;
    }
    if (progress_.finished.load() && progress_.show_modal.load()) {
        if (!pointer_mode_) {
            if (pressed & (ok_mask | cancel_mask)) {
                progress_.finished = false;
                focus_panel_pending_ = true;
                wait_ok_release_ = true;
            }
        }
        return;
    }

    if (show_reboot_modal_) {
        if (!pointer_mode_) {
            if (pressed & cancel_mask) {
                show_reboot_modal_ = false;
                focus_panel_pending_ = true;
                wait_ok_release_ = true;
                return;
            }
            io.NavInputs[ImGuiNavInput_DpadUp] = (pad.buttons & SCE_CTRL_UP) ? 1.0f : 0.0f;
            io.NavInputs[ImGuiNavInput_DpadDown] = (pad.buttons & SCE_CTRL_DOWN) ? 1.0f : 0.0f;
            io.NavInputs[ImGuiNavInput_DpadLeft] = (pad.buttons & SCE_CTRL_LEFT) ? 1.0f : 0.0f;
            io.NavInputs[ImGuiNavInput_DpadRight] = (pad.buttons & SCE_CTRL_RIGHT) ? 1.0f : 0.0f;
            if (!wait_ok_release_ && (pad.buttons & ok_mask)) {
                io.NavInputs[ImGuiNavInput_Activate] = 1.0f;
            }
        }
        return;
    }

    static int repeat_timer = 0;
    bool move_up = (pressed & SCE_CTRL_UP) != 0;
    bool move_down = (pressed & SCE_CTRL_DOWN) != 0;
    if (pad.buttons & (SCE_CTRL_UP | SCE_CTRL_DOWN)) {
        repeat_timer++;
        if (repeat_timer > 15 && (repeat_timer % 3) == 0) {
            if (pad.buttons & SCE_CTRL_UP) move_up = true;
            if (pad.buttons & SCE_CTRL_DOWN) move_down = true;
        }
    } else {
        repeat_timer = 0;
    }

    if (pressed & kBtnL) {
        active_panel_ = (active_panel_ + 2) % 3;
        focus_panel_pending_ = true;
        pointer_mode_ = false;
        if (active_panel_ == 0) {
            left_focus_zone_ = filtered_indices_.empty() ? 0 : 1;
            focus_left_filters_pending_ = (left_focus_zone_ == 0);
        }
    }
    if (pressed & kBtnR) {
        active_panel_ = (active_panel_ + 1) % 3;
        focus_panel_pending_ = true;
        pointer_mode_ = false;
        if (active_panel_ == 0) {
            left_focus_zone_ = filtered_indices_.empty() ? 0 : 1;
            focus_left_filters_pending_ = (left_focus_zone_ == 0);
        }
    }

    if (pressed & SCE_CTRL_SQUARE) {
        if (selected_filtered_pos_ >= 0 && selected_filtered_pos_ < static_cast<int>(filtered_indices_.size())) {
            auto &g = games_[filtered_indices_[selected_filtered_pos_]];
            g.selected = !g.selected;
            selected_count_ += g.selected ? 1 : -1;
        }
    }

    if (pressed & SCE_CTRL_TRIANGLE) {
        if (selected_filtered_pos_ >= 0 && selected_filtered_pos_ < static_cast<int>(filtered_indices_.size())) {
            const auto &g = games_[filtered_indices_[selected_filtered_pos_]];
            active_dl_game_id_ = g.game_id;
            active_dl_refresh_ = true;
            downloader_.startDownloadAssets(g.game_id, cover_url_buf_, &progress_);
        }
    }

    if (pressed & SCE_CTRL_SELECT) {
        scanner_.startAsyncScan(true, &progress_);
    }

    if (pressed & SCE_CTRL_START) {
        if (selected_filtered_pos_ >= 0 && selected_filtered_pos_ < static_cast<int>(filtered_indices_.size())) {
            const auto &g = games_[filtered_indices_[selected_filtered_pos_]];
            editor_cfg_.title = editor_title_buf_;
            bubble_mgr_.startCreateOrUpdate(g, editor_cfg_, &progress_);
        }
    }

    if (pointer_mode_) {
        return;
    }

    if (!block_nav_switch_) {
        if (active_panel_ == 0 && left_focus_zone_ == 0) {
            if (pressed & cancel_mask) {
                left_focus_zone_ = filtered_indices_.empty() ? 0 : 1;
                focus_panel_pending_ = true;
                wait_ok_release_ = true;
                return;
            }
            bool no_row3_right_btn = (selected_count_ == 0 && static_cast<int>(games_.size()) <= bubble_count_);
            bool exit_down_ready = left_filter_bottom_focused_ ||
                                   !left_filter_any_focused_ ||
                                   (left_filter_row2_right_focused_ && no_row3_right_btn);
            if (!filtered_indices_.empty() &&
                ((pressed & SCE_CTRL_DOWN) || (move_down && left_filter_bottom_focused_)) &&
                exit_down_ready) {
                left_focus_zone_ = 1;
                focus_panel_pending_ = true;
                if (selected_filtered_pos_ < 0) selectGameByFilteredPos(0);
                scroll_to_selected_ = true;
                return;
            }
            if (!focus_panel_pending_ && !focus_left_filters_pending_) {
                io.NavInputs[ImGuiNavInput_DpadUp] = (pad.buttons & SCE_CTRL_UP) ? 1.0f : 0.0f;
                io.NavInputs[ImGuiNavInput_DpadDown] = (pad.buttons & SCE_CTRL_DOWN) ? 1.0f : 0.0f;
                io.NavInputs[ImGuiNavInput_DpadLeft] = (pad.buttons & SCE_CTRL_LEFT) ? 1.0f : 0.0f;
                io.NavInputs[ImGuiNavInput_DpadRight] = (pad.buttons & SCE_CTRL_RIGHT) ? 1.0f : 0.0f;
                if (!wait_ok_release_ && (pad.buttons & ok_mask)) {
                    io.NavInputs[ImGuiNavInput_Activate] = 1.0f;
                }
            }
            return;
        }
        if (pressed & SCE_CTRL_RIGHT) {
            if (active_panel_ < 2) {
                active_panel_++;
                focus_panel_pending_ = true;
                return;
            }
            if (right_tab_ < 2) {
                right_tab_++;
                return;
            }
        }
        if (pressed & SCE_CTRL_LEFT) {
            if (active_panel_ == 2 && right_tab_ > 0) {
                right_tab_--;
                return;
            }
            if (active_panel_ > 0) {
                active_panel_--;
                focus_panel_pending_ = true;
                if (active_panel_ == 0) {
                    left_focus_zone_ = filtered_indices_.empty() ? 0 : 1;
                    focus_left_filters_pending_ = (left_focus_zone_ == 0);
                }
                return;
            }
        }
    }

    if (active_panel_ == 0 && !block_nav_switch_) {
        if (selected_filtered_pos_ < 0 && !filtered_indices_.empty()) {
            selectGameByFilteredPos(0);
        }
        if (move_up) {
            if (!filtered_indices_.empty() && selected_filtered_pos_ > 0) {
                selectGameByFilteredPos(selected_filtered_pos_ - 1);
                scroll_to_selected_ = true;
            } else if ((pressed & SCE_CTRL_UP) != 0) {
                left_focus_zone_ = 0;
                focus_panel_pending_ = true;
                focus_left_filters_pending_ = true;
            }
        } else if (move_down && !filtered_indices_.empty() && selected_filtered_pos_ + 1 < static_cast<int>(filtered_indices_.size())) {
            selectGameByFilteredPos(selected_filtered_pos_ + 1);
            scroll_to_selected_ = true;
        }
        if ((pressed & ok_mask) && !filtered_indices_.empty()) {
            active_panel_ = 1;
            focus_panel_pending_ = true;
            wait_ok_release_ = true;
        }
    } else {
        if (!block_nav_switch_ && (pressed & cancel_mask)) {
            active_panel_ = 0;
            focus_panel_pending_ = true;
            left_focus_zone_ = filtered_indices_.empty() ? 0 : 1;
            return;
        }
        if (!focus_panel_pending_) {
            io.NavInputs[ImGuiNavInput_DpadUp] = (pad.buttons & SCE_CTRL_UP) ? 1.0f : 0.0f;
            io.NavInputs[ImGuiNavInput_DpadDown] = (pad.buttons & SCE_CTRL_DOWN) ? 1.0f : 0.0f;
            if (block_nav_switch_) {
                io.NavInputs[ImGuiNavInput_DpadLeft] = (pad.buttons & SCE_CTRL_LEFT) ? 1.0f : 0.0f;
                io.NavInputs[ImGuiNavInput_DpadRight] = (pad.buttons & SCE_CTRL_RIGHT) ? 1.0f : 0.0f;
                io.NavInputs[ImGuiNavInput_Cancel] = (pad.buttons & cancel_mask) ? 1.0f : 0.0f;
            }
            if (!wait_ok_release_ && (pad.buttons & ok_mask)) {
                io.NavInputs[ImGuiNavInput_Activate] = 1.0f;
            }
        }
    }
}

std::string BubblixUI::truncateToWidth(const char *text, float max_width) {
    if (!text || text[0] == '\0' || max_width <= 8.0f) return "";
    ImVec2 sz = ImGui::CalcTextSize(text);
    if (sz.x <= max_width) return std::string(text);

    std::string s(text);
    const char *ell = "...";
    float ell_w = ImGui::CalcTextSize(ell).x;
    if (max_width <= ell_w) return "";

    while (!s.empty()) {
        s.pop_back();
        while (!s.empty() && (static_cast<unsigned char>(s.back()) & 0xC0) == 0x80) {
            s.pop_back();
        }
        std::string cand = s + ell;
        if (ImGui::CalcTextSize(cand.c_str()).x <= max_width) {
            return cand;
        }
    }
    return ell;
}

void BubblixUI::drawTruncatedText(const char *text, float max_width, ImU32 color) {
    std::string tr_s = truncateToWidth(text, max_width);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddText(p, color, tr_s.c_str());
    ImGui::Dummy(ImVec2(max_width, ImGui::GetTextLineHeight()));
}

void BubblixUI::drawAnimatedBackground(ImDrawList *dl) {
    anim_time_ += ImGui::GetIO().DeltaTime;
    dl->AddRectFilledMultiColor(
        ImVec2(0.0f, 0.0f), ImVec2(kScreenW, kScreenH),
        IM_COL32(14, 18, 28, 255), IM_COL32(18, 25, 42, 255),
        IM_COL32(15, 22, 36, 255), IM_COL32(12, 16, 25, 255));

    struct Orb { float bx, by, r, sx, sy, ph; ImU32 col; };
    static const Orb orbs[5] = {
        {140.0f, 120.0f, 92.0f, 14.0f, 9.0f, 0.0f, IM_COL32(0, 210, 255, 20)},
        {780.0f, 150.0f, 115.0f, 18.0f, 12.0f, 1.4f, IM_COL32(0, 160, 255, 18)},
        {470.0f, 420.0f, 130.0f, 12.0f, 16.0f, 2.7f, IM_COL32(0, 210, 255, 15)},
        {860.0f, 460.0f, 75.0f, 10.0f, 8.0f, 4.1f, IM_COL32(80, 225, 255, 22)},
        {240.0f, 450.0f, 68.0f, 11.0f, 10.0f, 5.2f, IM_COL32(0, 190, 240, 18)}
    };

    for (int i = 0; i < 5; i++) {
        float x = orbs[i].bx + std::sin(anim_time_ * 0.45f + orbs[i].ph) * orbs[i].sx;
        float y = orbs[i].by + std::cos(anim_time_ * 0.35f + orbs[i].ph) * orbs[i].sy;
        dl->AddCircleFilled(ImVec2(x, y), orbs[i].r, orbs[i].col, 32);
        dl->AddCircle(ImVec2(x, y), orbs[i].r, IM_COL32(0, 210, 255, 36), 32, 1.5f);
        dl->AddCircleFilled(ImVec2(x - orbs[i].r * 0.32f, y - orbs[i].r * 0.32f), orbs[i].r * 0.22f, IM_COL32(210, 248, 255, 20), 16);
    }
}

void BubblixUI::drawPsIcon(ImDrawList *dl, ImVec2 center, float r, PsIcon icon) {
    ImU32 bg_col = IM_COL32(28, 36, 52, 240);
    dl->AddCircleFilled(center, r, bg_col, 24);
    dl->AddCircle(center, r, IM_COL32(255, 255, 255, 55), 24, 1.2f);

    float s = r * 0.48f;
    switch (icon) {
        case PsIcon::CROSS: {
            ImU32 col = IM_COL32(72, 168, 255, 255);
            dl->AddLine(ImVec2(center.x - s, center.y - s), ImVec2(center.x + s, center.y + s), col, 2.2f);
            dl->AddLine(ImVec2(center.x + s, center.y - s), ImVec2(center.x - s, center.y + s), col, 2.2f);
            break;
        }
        case PsIcon::CIRCLE: {
            ImU32 col = IM_COL32(255, 86, 108, 255);
            dl->AddCircle(center, s * 1.05f, col, 20, 2.1f);
            break;
        }
        case PsIcon::TRIANGLE: {
            ImU32 col = IM_COL32(62, 230, 138, 255);
            ImVec2 p1(center.x, center.y - s * 1.1f);
            ImVec2 p2(center.x + s * 1.05f, center.y + s * 0.85f);
            ImVec2 p3(center.x - s * 1.05f, center.y + s * 0.85f);
            dl->AddTriangle(p1, p2, p3, col, 2.0f);
            break;
        }
        case PsIcon::SQUARE: {
            ImU32 col = IM_COL32(255, 114, 182, 255);
            dl->AddRect(ImVec2(center.x - s, center.y - s), ImVec2(center.x + s, center.y + s), col, 1.5f, ImDrawCornerFlags_All, 2.0f);
            break;
        }
        default: {
            const char *lbl = "L1";
            if (icon == PsIcon::R1) lbl = "R1";
            else if (icon == PsIcon::SELECT) lbl = "SEL";
            else if (icon == PsIcon::START) lbl = "STA";
            ImVec2 tsz = ImGui::CalcTextSize(lbl);
            dl->AddRectFilled(ImVec2(center.x - r * 1.35f, center.y - r * 0.72f),
                              ImVec2(center.x + r * 1.35f, center.y + r * 0.72f),
                              IM_COL32(36, 52, 78, 255), 5.0f, ImDrawCornerFlags_All);
            dl->AddRect(ImVec2(center.x - r * 1.35f, center.y - r * 0.72f),
                        ImVec2(center.x + r * 1.35f, center.y + r * 0.72f),
                        IM_COL32(0, 210, 255, 160), 5.0f, ImDrawCornerFlags_All, 1.2f);
            dl->AddText(ImVec2(center.x - tsz.x * 0.5f, center.y - tsz.y * 0.5f), IM_COL32(220, 245, 255, 255), lbl);
            break;
        }
    }
}

void BubblixUI::drawHeaderBar() {
    ImGui::BeginChild("HeaderBar", ImVec2(940.0f, 38.0f), true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    if (ImGui::IsWindowFocused()) any_known_window_focused_ = true;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImVec2 wp = ImGui::GetWindowPos();
    dl->AddCircleFilled(ImVec2(wp.x + 20.0f, wp.y + 19.0f), 11.0f, IM_COL32(0, 210, 255, 220), 20);
    dl->AddCircleFilled(ImVec2(wp.x + 17.0f, wp.y + 15.0f), 3.8f, IM_COL32(235, 252, 255, 200), 12);

    ImGui::SetCursorPos(ImVec2(38.0f, 10.0f));
    drawTruncatedText(I18n::tr(StrKey::APP_CREDIT), 268.0f, IM_COL32(0, 218, 255, 255));

    char g_buf[48];
    std::snprintf(g_buf, sizeof(g_buf), I18n::tr(StrKey::GAMES_COUNT), static_cast<int>(games_.size()));
    ImGui::SetCursorPos(ImVec2(312.0f, 10.0f));
    drawTruncatedText(g_buf, 92.0f, IM_COL32(234, 244, 255, 255));

    char b_buf[48];
    std::snprintf(b_buf, sizeof(b_buf), I18n::tr(StrKey::BUBBLES_COUNT), bubble_count_);
    ImGui::SetCursorPos(ImVec2(408.0f, 10.0f));
    drawTruncatedText(b_buf, 94.0f, IM_COL32(102, 230, 255, 255));

    bool tai_ok = taihen_.adrenaline_installed && taihen_.kernel_plugin_ok && taihen_.abm_modules_ok && !taihen_.kernel_added_now;
    std::string tai_txt = truncateToWidth(taihen_.detail.c_str(), 180.0f);
    std::string tai_btn = "    " + tai_txt + "##TaiBtn";
    ImGui::SetCursorPos(ImVec2(508.0f, 6.0f));
    ImGui::PushStyleColor(ImGuiCol_Button, tai_ok ? ImVec4(0.08f, 0.34f, 0.24f, 0.90f) : ImVec4(0.62f, 0.32f, 0.06f, 0.95f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, tai_ok ? ImVec4(0.12f, 0.48f, 0.34f, 1.00f) : ImVec4(0.78f, 0.42f, 0.10f, 1.00f));
    if (ImGui::Button(tai_btn.c_str(), ImVec2(232.0f, 25.0f))) {
        if (taihen_.kernel_added_now) {
            show_reboot_modal_ = true;
        } else {
            right_tab_ = 1;
            active_panel_ = 2;
            focus_panel_pending_ = true;
        }
    }
    ImGui::PopStyleColor(2);
    ImVec2 btn_min = ImGui::GetItemRectMin();
    dl->AddCircleFilled(ImVec2(btn_min.x + 12.0f, wp.y + 18.5f), 4.5f,
                        tai_ok ? IM_COL32(62, 230, 138, 255) : IM_COL32(255, 175, 50, 255), 14);

    ImGui::SetCursorPos(ImVec2(752.0f, 6.0f));
    ImGui::PushItemWidth(176.0f);
    int cur_lang = static_cast<int>(I18n::getLang());
    const char *lang_items[] = {"EN - English", "IT - Italiano", "ES - Espanol", "FR - Francais", "DE - Deutsch", "JA - Nihongo"};
    if (ImGui::Combo("##QuickLang", &cur_lang, lang_items, 6)) {
        I18n::setLang(static_cast<AppLang>(cur_lang));
        saveAppSettings();
    }
    ImGui::PopItemWidth();
    ImGui::EndChild();
}

void BubblixUI::drawLeftLibraryPanel() {
    bool is_panel_focused = (active_panel_ == 0 && !pointer_mode_);
    if (focus_panel_pending_ && active_panel_ == 0) {
        ImGui::SetNextWindowFocus();
        focus_panel_pending_ = false;
    }
    ImGui::PushStyleColor(ImGuiCol_Border, is_panel_focused ? ImVec4(0.0f, 0.88f, 1.0f, 0.95f) : ImVec4(0.0f, 0.824f, 1.0f, 0.24f));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, is_panel_focused ? 2.0f : 1.0f);
    ImGui::BeginChild("LeftPanel", ImVec2(392.0f, 442.0f), true, ImGuiWindowFlags_NoScrollbar);
    if (ImGui::IsWindowFocused()) any_known_window_focused_ = true;
    if (!show_reboot_modal_ && !progress_.active.load() && !progress_.finished.load() &&
        ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
        ImGui::IsMouseClicked(0)) {
        active_panel_ = 0;
    }

    left_filter_any_focused_ = false;
    left_filter_bottom_focused_ = false;
    left_filter_row2_right_focused_ = false;

    ImGui::PushItemWidth(264.0f);
    if (ImGui::InputText("##Search", search_buf_, sizeof(search_buf_))) {
    }
    if (ImGui::IsItemFocused()) left_filter_any_focused_ = true;
    ImGui::PopItemWidth();
    if (std::strcmp(search_buf_, prev_search_buf_) != 0) {
        std::snprintf(prev_search_buf_, sizeof(prev_search_buf_), "%s", search_buf_);
        rebuildFilteredIndices();
    }

    ImGui::SameLine();
    std::string scan_lbl = truncateToWidth(I18n::tr(StrKey::BTN_SCAN), 86.0f) + "##ScanBtn";
    if (ImGui::Button(scan_lbl.c_str(), ImVec2(100.0f, 0.0f))) {
        scanner_.startAsyncScan(true, &progress_);
    }
    if (ImGui::IsItemFocused()) left_filter_any_focused_ = true;

    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6.0f, 6.0f));
    ImGui::PushItemWidth(92.0f);
    const char *parts[] = {I18n::tr(StrKey::PART_ALL), "ux0:", "uma0:", "imc0:", "xmc0:"};
    int p_idx = static_cast<int>(part_filter_);
    if (ImGui::Combo("##PartFilter", &p_idx, parts, 5)) {
        part_filter_ = static_cast<PartitionFilter>(p_idx);
        saveAppSettings();
        rebuildFilteredIndices();
        left_focus_zone_ = filtered_indices_.empty() ? 0 : 1;
        scroll_to_selected_ = true;
    }
    if (ImGui::IsItemFocused()) left_filter_any_focused_ = true;
    ImGui::PopItemWidth();

    ImGui::SameLine(0.0f, 6.0f);
    const char *flt_labels[6] = {
        I18n::tr(StrKey::FILTER_ALL),
        I18n::tr(StrKey::FILTER_PSP),
        I18n::tr(StrKey::FILTER_PS1),
        I18n::tr(StrKey::FILTER_HOMEBREW),
        I18n::tr(StrKey::FILTER_INSTALLED),
        I18n::tr(StrKey::FILTER_MISSING)
    };
    ImGui::PushItemWidth(136.0f);
    int f_idx = static_cast<int>(filter_mode_);
    if (ImGui::Combo("##TypeFilter", &f_idx, flt_labels, 6)) {
        filter_mode_ = static_cast<FilterMode>(f_idx);
        saveAppSettings();
        rebuildFilteredIndices();
        left_focus_zone_ = filtered_indices_.empty() ? 0 : 1;
        scroll_to_selected_ = true;
    }
    if (ImGui::IsItemFocused()) left_filter_any_focused_ = true;
    if (focus_left_filters_pending_) {
        ImGui::SetItemDefaultFocus();
        focus_left_filters_pending_ = false;
    }
    ImGui::PopItemWidth();

    ImGui::SameLine(0.0f, 6.0f);
    const char *sort_labels[6] = {
        I18n::tr(StrKey::SORT_TITLE_ASC),
        I18n::tr(StrKey::SORT_TITLE_DESC),
        I18n::tr(StrKey::SORT_TYPE),
        I18n::tr(StrKey::SORT_PART),
        I18n::tr(StrKey::SORT_SIZE),
        I18n::tr(StrKey::SORT_BUBBLE)
    };
    ImGui::PushItemWidth(132.0f);
    int s_idx = static_cast<int>(sort_mode_);
    if (ImGui::Combo("##SortMode", &s_idx, sort_labels, 6)) {
        sort_mode_ = static_cast<SortMode>(s_idx);
        saveAppSettings();
        rebuildFilteredIndices();
        left_focus_zone_ = filtered_indices_.empty() ? 0 : 1;
        scroll_to_selected_ = true;
    }
    if (ImGui::IsItemFocused()) {
        left_filter_any_focused_ = true;
        left_filter_row2_right_focused_ = true;
    }
    ImGui::PopItemWidth();
    ImGui::PopStyleVar();

    std::string sel_all_lbl = truncateToWidth(I18n::tr(StrKey::SELECT_ALL), 92.0f) + "##SelAllBtn";
    if (ImGui::Button(sel_all_lbl.c_str(), ImVec2(104.0f, 0.0f))) {
        for (int idx : filtered_indices_) games_[idx].selected = true;
        rebuildFilteredIndices();
    }
    if (ImGui::IsItemFocused()) {
        left_filter_any_focused_ = true;
        left_filter_bottom_focused_ = true;
    }
    ImGui::SameLine();
    std::string sel_clr_lbl = truncateToWidth(I18n::tr(StrKey::SELECT_NONE), 76.0f) + "##SelClrBtn";
    if (ImGui::Button(sel_clr_lbl.c_str(), ImVec2(88.0f, 0.0f))) {
        for (auto &g : games_) g.selected = false;
        rebuildFilteredIndices();
    }
    if (ImGui::IsItemFocused()) {
        left_filter_any_focused_ = true;
        left_filter_bottom_focused_ = true;
    }
    ImGui::SameLine();
    if (selected_count_ > 0) {
        char batch_buf[48];
        std::snprintf(batch_buf, sizeof(batch_buf), "%s (%d)", I18n::tr(StrKey::BTN_ACTION), selected_count_);
        std::string b_fit = truncateToWidth(batch_buf, 150.0f) + "##LeftBatchSel";
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.00f, 0.54f, 0.76f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.00f, 0.72f, 0.94f, 1.0f));
        if (ImGui::Button(b_fit.c_str(), ImVec2(164.0f, 0.0f))) {
            triggerCreateSelectedBatch();
        }
        if (ImGui::IsItemFocused()) {
            left_filter_any_focused_ = true;
            left_filter_bottom_focused_ = true;
        }
        ImGui::PopStyleColor(2);
    } else if (static_cast<int>(games_.size()) > bubble_count_) {
        std::string m_fit = truncateToWidth(I18n::tr(StrKey::BATCH_MISSING), 150.0f) + "##LeftBatchMiss";
        if (ImGui::Button(m_fit.c_str(), ImVec2(164.0f, 0.0f))) {
            triggerCreateMissingBatch();
        }
        if (ImGui::IsItemFocused()) {
            left_filter_any_focused_ = true;
            left_filter_bottom_focused_ = true;
        }
    } else {
        char sel_cnt_buf[40];
        std::snprintf(sel_cnt_buf, sizeof(sel_cnt_buf), I18n::tr(StrKey::SELECTED_COUNT), selected_count_);
        ImGui::AlignTextToFramePadding();
        drawTruncatedText(sel_cnt_buf, 160.0f, IM_COL32(180, 210, 235, 255));
    }

    ImGui::Separator();

    ImGui::BeginChild("GameListScroll", ImVec2(372.0f, 322.0f), false, ImGuiWindowFlags_NoNav);
    if (active_panel_ == 0 && !pointer_mode_ && rstick_scroll_delta_ != 0.0f) {
        float max_s = ImGui::GetScrollMaxY();
        float ns = ImGui::GetScrollY() + rstick_scroll_delta_;
        if (ns < 0.0f) ns = 0.0f;
        if (ns > max_s) ns = max_s;
        ImGui::SetScrollY(ns);
    }
    if (ImGui::IsWindowFocused()) any_known_window_focused_ = true;
    ImGuiIO &list_io = ImGui::GetIO();
    ImVec2 lp0 = ImGui::GetWindowPos();
    ImVec2 lp1(lp0.x + ImGui::GetWindowWidth(), lp0.y + ImGui::GetWindowHeight());
    if (!pointer_mode_ && !show_reboot_modal_ && !progress_.active.load() && !progress_.finished.load()) {
        if (list_io.MouseDown[0]) {
            if (!drag_list_active_) {
                if (ImGui::IsMouseHoveringRect(lp0, lp1, false)) {
                    drag_list_active_ = true;
                    drag_list_moved_ = false;
                    drag_list_start_y_ = list_io.MousePos.y;
                    drag_list_start_scroll_ = ImGui::GetScrollY();
                    active_panel_ = 0;
                    left_focus_zone_ = 1;
                }
            } else {
                float dy = list_io.MousePos.y - drag_list_start_y_;
                if (std::fabs(dy) > 7.0f) {
                    drag_list_moved_ = true;
                    float max_s = ImGui::GetScrollMaxY();
                    float ns = drag_list_start_scroll_ - dy;
                    if (ns < 0.0f) ns = 0.0f;
                    if (ns > max_s) ns = max_s;
                    ImGui::SetScrollY(ns);
                }
            }
        }
    }
    if (filtered_indices_.empty()) {
        ImGui::SetCursorPosY(130.0f);
        ImGui::TextWrapped("%s", I18n::tr(StrKey::NO_GAMES_FOUND));
    } else {
        const float row_h = 44.0f;
        const float row_w = 356.0f;
        if (scroll_to_selected_ && selected_filtered_pos_ >= 0) {
            float target_y = static_cast<float>(selected_filtered_pos_) * row_h;
            float sy = ImGui::GetScrollY();
            float wh = ImGui::GetWindowHeight();
            if (target_y < sy) ImGui::SetScrollY(target_y);
            else if (target_y + row_h > sy + wh) ImGui::SetScrollY(target_y + row_h - wh);
            scroll_to_selected_ = false;
        }

        ImGuiListClipper clipper(static_cast<int>(filtered_indices_.size()), row_h);
        while (clipper.Step()) {
            for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; row++) {
                int game_idx = filtered_indices_[row];
                GameEntry &g = games_[game_idx];
                bool is_sel = (row == selected_filtered_pos_);

                ImGui::PushID(g.uid);
                ImVec2 row_min = ImGui::GetCursorScreenPos();
                ImVec2 row_max(row_min.x + row_w, row_min.y + row_h - 4.0f);
                ImDrawList *dl = ImGui::GetWindowDrawList();

                ImU32 card_bg = is_sel ? IM_COL32(0, 128, 175, 110) : IM_COL32(25, 33, 49, 190);
                ImU32 card_border = is_sel ? IM_COL32(0, 210, 255, 220) : IM_COL32(255, 255, 255, 20);
                dl->AddRectFilled(row_min, row_max, card_bg, 6.0f, ImDrawCornerFlags_All);
                dl->AddRect(row_min, row_max, card_border, 6.0f, ImDrawCornerFlags_All, is_sel ? 1.5f : 1.0f);
                if (is_sel) {
                    ImVec2 a1(row_min.x + 1.0f, row_min.y + 12.0f);
                    ImVec2 a2(row_min.x + 6.0f, row_min.y + 19.5f);
                    ImVec2 a3(row_min.x + 1.0f, row_min.y + 27.0f);
                    dl->AddTriangleFilled(a1, a2, a3, IM_COL32(0, 230, 255, 255));
                }

                ImGui::SetCursorScreenPos(ImVec2(row_min.x + 8.0f, row_min.y + 9.0f));
                ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4.0f, 3.0f));
                if (ImGui::Checkbox("##chk", &g.selected)) {
                    selected_count_ += g.selected ? 1 : -1;
                    selectGameByFilteredPos(row);
                    active_panel_ = 0;
                }
                ImGui::PopStyleVar();

                const char *badge = gameTypeBadge(g.type);
                ImVec2 b_min(row_min.x + 40.0f, row_min.y + 8.0f);
                ImVec2 b_max(b_min.x + 34.0f, b_min.y + 24.0f);
                dl->AddRectFilled(b_min, b_max, gameTypeColor(g.type), 4.0f, ImDrawCornerFlags_All);
                ImVec2 b_txt = ImGui::CalcTextSize(badge);
                dl->AddText(ImVec2(b_min.x + (34.0f - b_txt.x) * 0.5f, b_min.y + (24.0f - b_txt.y) * 0.5f),
                            IM_COL32(10, 16, 24, 255), badge);

                float right_badge_w = g.has_bubble ? 82.0f : 24.0f;
                float text_x = row_min.x + 82.0f;
                float title_max_w = row_max.x - text_x - right_badge_w - 6.0f;
                if (g.favorite) {
                    drawGoldStar(dl, ImVec2(text_x + 5.5f, row_min.y + 11.5f), 5.5f, IM_COL32(255, 206, 52, 255));
                    std::string t_str = truncateToWidth(g.title.c_str(), title_max_w - 14.0f);
                    dl->AddText(ImVec2(text_x + 14.0f, row_min.y + 4.0f), IM_COL32(255, 240, 175, 255), t_str.c_str());
                } else {
                    std::string t_str = truncateToWidth(g.title.c_str(), title_max_w);
                    dl->AddText(ImVec2(text_x, row_min.y + 4.0f), IM_COL32(236, 246, 255, 255), t_str.c_str());
                }

                std::string sub = g.game_id + " | " + g.partition;
                std::string s_str = truncateToWidth(sub.c_str(), title_max_w);
                dl->AddText(ImVec2(text_x, row_min.y + 21.0f), IM_COL32(138, 162, 192, 255), s_str.c_str());

                if (g.has_bubble) {
                    ImVec2 st_min(row_max.x - 82.0f, row_min.y + 9.0f);
                    ImVec2 st_max(row_max.x - 6.0f, row_min.y + 30.0f);
                    dl->AddRectFilled(st_min, st_max, IM_COL32(22, 175, 118, 220), 4.0f, ImDrawCornerFlags_All);
                    std::string b_tid = truncateToWidth(g.bubble_title_id.c_str(), 72.0f);
                    ImVec2 st_tsz = ImGui::CalcTextSize(b_tid.c_str());
                    dl->AddText(ImVec2(st_min.x + (76.0f - st_tsz.x) * 0.5f, st_min.y + (21.0f - st_tsz.y) * 0.5f),
                                IM_COL32(245, 255, 250, 255), b_tid.c_str());
                } else {
                    ImVec2 dot_c(row_max.x - 15.0f, row_min.y + 20.0f);
                    dl->AddCircle(dot_c, 6.0f, IM_COL32(100, 125, 155, 160), 14, 1.4f);
                }

                ImGui::SetCursorScreenPos(ImVec2(row_min.x + 36.0f, row_min.y));
                if (ImGui::InvisibleButton("##rowhit", ImVec2(row_w - 36.0f, row_h - 4.0f)) && !drag_list_moved_) {
                    selectGameByFilteredPos(row);
                    active_panel_ = 0;
                    left_focus_zone_ = 1;
                }
                ImGui::SetCursorScreenPos(ImVec2(row_min.x, row_min.y + row_h));
                ImGui::PopID();
            }
        }
    }
    if (!list_io.MouseDown[0]) {
        drag_list_active_ = false;
        drag_list_moved_ = false;
    }
    ImGui::EndChild();
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

void BubblixUI::drawCenterPreviewPanel() {
    bool is_panel_focused = (active_panel_ == 1 && !pointer_mode_);
    bool set_def_item = false;
    if (focus_panel_pending_ && active_panel_ == 1) {
        ImGui::SetNextWindowFocus();
        focus_panel_pending_ = false;
        set_def_item = true;
    }
    ImGui::PushStyleColor(ImGuiCol_Border, is_panel_focused ? ImVec4(0.0f, 0.88f, 1.0f, 0.95f) : ImVec4(0.0f, 0.824f, 1.0f, 0.24f));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, is_panel_focused ? 2.0f : 1.0f);
    ImGui::BeginChild("CenterPanel", ImVec2(254.0f, 442.0f), true, ImGuiWindowFlags_NoScrollbar);
    if (ImGui::IsWindowFocused()) any_known_window_focused_ = true;
    if (!show_reboot_modal_ && !progress_.active.load() && !progress_.finished.load() &&
        ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
        ImGui::IsMouseClicked(0)) {
        active_panel_ = 1;
    }

    const float cw = 234.0f;
    drawTruncatedText(I18n::tr(StrKey::LIVEAREA_PREVIEW), cw, IM_COL32(0, 218, 255, 255));
    ImGui::Separator();

    if (selected_filtered_pos_ < 0 || selected_filtered_pos_ >= static_cast<int>(filtered_indices_.size())) {
        ImGui::SetCursorPosY(190.0f);
        ImGui::PushTextWrapPos(ImGui::GetCursorPos().x + cw);
        ImGui::TextWrapped("%s", I18n::tr(StrKey::NO_SELECTION));
        ImGui::PopTextWrapPos();
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        return;
    }

    const GameEntry &g = games_[filtered_indices_[selected_filtered_pos_]];
    std::string icon_key = "ico_" + g.path + "_" + g.game_id +
                           (editor_cfg_.custom_icon_path.empty() ? std::string() : ("_m" + editor_cfg_.custom_icon_path));
    std::string bg_key = "bg_" + g.path + "_" + g.game_id + "_c" + std::to_string(editor_cfg_.bg_color) +
                         (editor_cfg_.custom_bg_path.empty() ? std::string() : ("_m" + editor_cfg_.custom_bg_path));
    GLuint icon_tex = tex_cache_.getOrRequest(icon_key, g.path, g.type, g.game_id, false, 0, editor_cfg_.custom_icon_path);
    GLuint bg_tex = tex_cache_.getOrRequest(bg_key, g.path, g.type, g.game_id, true, editor_cfg_.bg_color, editor_cfg_.custom_bg_path);

    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImVec2 card_min = ImGui::GetCursorScreenPos();
    ImVec2 card_max(card_min.x + cw, card_min.y + 132.0f);

    if (bg_tex != 0) {
        dl->AddImageRounded(reinterpret_cast<ImTextureID>(static_cast<uintptr_t>(bg_tex)),
                            card_min, card_max, ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, 8.0f, ImDrawCornerFlags_All);
        dl->AddRectFilled(card_min, card_max, IM_COL32(10, 14, 24, 95), 8.0f, ImDrawCornerFlags_All);
    } else {
        dl->AddRectFilled(card_min, card_max, IM_COL32(20, 28, 44, 255), 8.0f, ImDrawCornerFlags_All);
    }
    dl->AddRect(card_min, card_max, IM_COL32(0, 210, 255, 160), 8.0f, ImDrawCornerFlags_All, 1.5f);

    ImVec2 ico_c(card_min.x + cw * 0.5f, card_min.y + 66.0f);
    float ico_r = 42.0f;
    ImVec2 ico_min(ico_c.x - ico_r, ico_c.y - ico_r);
    ImVec2 ico_max(ico_c.x + ico_r, ico_c.y + ico_r);
    dl->AddCircleFilled(ImVec2(ico_c.x, ico_c.y + 2.0f), ico_r + 3.0f, IM_COL32(0, 0, 0, 130), 32);
    if (icon_tex != 0) {
        dl->AddImageRounded(reinterpret_cast<ImTextureID>(static_cast<uintptr_t>(icon_tex)),
                            ico_min, ico_max, ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, ico_r, ImDrawCornerFlags_All);
    } else {
        dl->AddCircleFilled(ico_c, ico_r, IM_COL32(26, 44, 68, 255), 32);
    }
    dl->AddCircle(ico_c, ico_r + 1.0f, IM_COL32(0, 224, 255, 220), 32, 2.0f);

    ImGui::SetCursorScreenPos(ImVec2(card_min.x, card_max.y + 8.0f));
    drawTruncatedText(editor_title_buf_[0] ? editor_title_buf_ : g.title.c_str(), cw, IM_COL32(240, 248, 255, 255));

    std::string meta = g.game_id + "  |  " + gameTypeBadge(g.type) + "  |  " + g.partition;
    drawTruncatedText(meta.c_str(), cw, IM_COL32(140, 175, 210, 255));

    std::string size_str;
    char szb[48];
    double mb = static_cast<double>(g.size) / (1024.0 * 1024.0);
    std::snprintf(szb, sizeof(szb), "%.1f MB", mb);
    size_str = szb;
    if (g.has_bubble) size_str += "  [" + g.bubble_title_id + "]";
    drawTruncatedText(size_str.c_str(), cw, IM_COL32(0, 210, 255, 230));

    ImGui::Spacing();
    if (g.has_bubble) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.05f, 0.56f, 0.42f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.08f, 0.72f, 0.52f, 1.0f));
        std::string start_lbl = truncateToWidth(I18n::tr(StrKey::LIVEAREA_START), cw - 12.0f) + "##CenterStartBtn";
        if (ImGui::Button(start_lbl.c_str(), ImVec2(cw, 34.0f))) {
            BubbleManager::launchBubble(g.bubble_title_id);
        }
        if (set_def_item) ImGui::SetItemDefaultFocus();
        ImGui::PopStyleColor(2);

        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.00f, 0.48f, 0.70f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.00f, 0.66f, 0.88f, 1.0f));
        std::string upd_lbl = truncateToWidth(I18n::tr(StrKey::UPDATE_BUBBLE), cw - 12.0f) + "##CenterUpdBtn";
        if (ImGui::Button(upd_lbl.c_str(), ImVec2(cw, 28.0f))) {
            editor_cfg_.title = editor_title_buf_;
            bubble_mgr_.startCreateOrUpdate(g, editor_cfg_, &progress_);
        }
        ImGui::PopStyleColor(2);
    } else {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.00f, 0.52f, 0.76f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.00f, 0.72f, 0.96f, 1.0f));
        std::string mk_lbl = truncateToWidth(I18n::tr(StrKey::CREATE_ONE_CLICK), cw - 12.0f) + "##CenterCreateBtn";
        if (ImGui::Button(mk_lbl.c_str(), ImVec2(cw, 38.0f))) {
            editor_cfg_.title = editor_title_buf_;
            bubble_mgr_.startCreateOrUpdate(g, editor_cfg_, &progress_);
        }
        if (set_def_item) ImGui::SetItemDefaultFocus();
        ImGui::PopStyleColor(2);
    }

    std::string hd_lbl = truncateToWidth(I18n::tr(StrKey::DOWNLOAD_HD), cw - 12.0f) + "##CenterHdBtn";
    if (ImGui::Button(hd_lbl.c_str(), ImVec2(cw, 28.0f))) {
        active_dl_batch_ = false;
        active_dl_game_id_ = g.game_id;
        active_dl_refresh_ = true;
        downloader_.startDownloadAssets(g.game_id, cover_url_buf_, &progress_);
    }

    bool do_toggle_fav = false;
    ImGui::PushStyleColor(ImGuiCol_Button, g.favorite ? ImVec4(0.64f, 0.44f, 0.06f, 1.0f) : ImVec4(0.14f, 0.19f, 0.29f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, g.favorite ? ImVec4(0.82f, 0.58f, 0.10f, 1.0f) : ImVec4(0.22f, 0.30f, 0.44f, 1.0f));
    std::string fav_lbl = std::string("    ") + truncateToWidth(I18n::tr(StrKey::BTN_FAVORITE), cw - 34.0f) + "##CenterFavBtn";
    if (ImGui::Button(fav_lbl.c_str(), ImVec2(cw, 26.0f))) {
        do_toggle_fav = true;
    }
    ImGui::PopStyleColor(2);
    ImVec2 fb_min = ImGui::GetItemRectMin();
    drawGoldStar(dl, ImVec2(fb_min.x + 15.0f, fb_min.y + 13.0f), 6.0f,
                 g.favorite ? IM_COL32(255, 224, 92, 255) : IM_COL32(140, 165, 195, 200));

    ImGui::Spacing();
    drawTruncatedText(g.path.c_str(), cw, IM_COL32(115, 138, 165, 255));
    if (do_toggle_fav) {
        toggleSelectedFavorite();
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

void BubblixUI::drawRightInspectorPanel() {
    bool is_panel_focused = (active_panel_ == 2 && !pointer_mode_);
    if (focus_panel_pending_ && active_panel_ == 2) {
        ImGui::SetNextWindowFocus();
        focus_panel_pending_ = false;
    }
    ImGui::PushStyleColor(ImGuiCol_Border, is_panel_focused ? ImVec4(0.0f, 0.88f, 1.0f, 0.95f) : ImVec4(0.0f, 0.824f, 1.0f, 0.24f));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, is_panel_focused ? 2.0f : 1.0f);
    ImGui::BeginChild("RightPanel", ImVec2(278.0f, 442.0f), true);
    if (ImGui::IsWindowFocused()) any_known_window_focused_ = true;
    if (last_right_tab_ != right_tab_) {
        ImGui::SetScrollY(0.0f);
    }
    if (active_panel_ == 2 && !pointer_mode_ && rstick_scroll_delta_ != 0.0f) {
        float max_s = ImGui::GetScrollMaxY();
        float ns = ImGui::GetScrollY() + rstick_scroll_delta_;
        if (ns < 0.0f) ns = 0.0f;
        if (ns > max_s) ns = max_s;
        ImGui::SetScrollY(ns);
    }
    if (!show_reboot_modal_ && !progress_.active.load() && !progress_.finished.load() &&
        ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
        ImGui::IsMouseClicked(0)) {
        active_panel_ = 2;
    }

    const float rw = 242.0f;
    const char *tab_names[3] = {
        I18n::tr(StrKey::TAB_EDITOR),
        I18n::tr(StrKey::TAB_TOOLS),
        I18n::tr(StrKey::TAB_SETTINGS)
    };
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6.0f, 6.0f));
    for (int i = 0; i < 3; i++) {
        if (i > 0) ImGui::SameLine();
        bool active = (right_tab_ == i);
        if (active) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.58f, 0.80f, 1.0f));
        }
        char tab_id[8];
        std::snprintf(tab_id, sizeof(tab_id), "##RTab%d", i);
        std::string t_fit = truncateToWidth(tab_names[i], 68.0f) + tab_id;
        if (ImGui::Button(t_fit.c_str(), ImVec2(76.0f, 26.0f))) {
            right_tab_ = i;
        }
        if (active) ImGui::PopStyleColor();
    }
    ImGui::PopStyleVar();
    ImGui::Separator();

    if (right_tab_ == 0) {
        if (selected_filtered_pos_ < 0 || selected_filtered_pos_ >= static_cast<int>(filtered_indices_.size())) {
            ImGui::PushTextWrapPos(ImGui::GetCursorPos().x + rw);
            ImGui::TextWrapped("%s", I18n::tr(StrKey::NO_SELECTION));
            ImGui::PopTextWrapPos();
        } else {
            const GameEntry &g = games_[filtered_indices_[selected_filtered_pos_]];

            std::string id_info = g.game_id + "  |  " + (g.has_bubble ? g.bubble_title_id : "New BBLX");
            drawTruncatedText(id_info.c_str(), rw, IM_COL32(0, 210, 255, 255));

            ImGui::TextDisabled("%s", I18n::tr(StrKey::FIELD_TITLE));
            ImGui::PushItemWidth(rw);
            ImGui::InputText("##BubbleTitle", editor_title_buf_, sizeof(editor_title_buf_));
            ImGui::PopItemWidth();

            ImGui::TextDisabled("%s", I18n::tr(StrKey::FIELD_TEMPLATE_STYLE));
            const char *tpls[] = {"a1 (Standard)", "a2 (Compact)", "a3 (Frame)", "a4 (Minimal)", "a5 (Grid)", "psmobile (Title)"};
            ImGui::PushItemWidth(rw);
            ImGui::Combo("##TplStyle", &editor_cfg_.template_style, tpls, 6);
            ImGui::PopItemWidth();

            ImGui::Spacing();
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.56f, 0.78f, 1.0f));
            std::string act_lbl = truncateToWidth(g.has_bubble ? I18n::tr(StrKey::UPDATE_BUBBLE) : I18n::tr(StrKey::CREATE_BUBBLE), rw - 12.0f) + "##RightActBtn";
            if (ImGui::Button(act_lbl.c_str(), ImVec2(rw, 30.0f))) {
                editor_cfg_.title = editor_title_buf_;
                bubble_mgr_.startCreateOrUpdate(g, editor_cfg_, &progress_);
            }
            ImGui::PopStyleColor();

            if (g.has_bubble) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.65f, 0.16f, 0.22f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.85f, 0.22f, 0.28f, 1.0f));
                std::string del_lbl = truncateToWidth(I18n::tr(StrKey::DELETE_BUBBLE), rw - 12.0f) + "##RightDelBtn";
                if (ImGui::Button(del_lbl.c_str(), ImVec2(rw, 28.0f))) {
                    bubble_mgr_.startUninstall(g.bubble_title_id, &progress_);
                }
                ImGui::PopStyleColor(2);
            }

            ImGui::Spacing();
            ImGui::Separator();
            static bool prev_adv_open = false;
            bool adv_open = ImGui::CollapsingHeader(I18n::tr(StrKey::ADVANCED_OPTIONS));
            if (adv_open && !prev_adv_open) {
                custom_images_ = AppSettings::listCustomImages();
            }
            prev_adv_open = adv_open;
            if (adv_open) {
                ImGui::TextDisabled("%s", I18n::tr(StrKey::FIELD_UMD_DRIVER));
                const char *drivers[] = {
                    I18n::tr(StrKey::DRV_DEFAULT),
                    I18n::tr(StrKey::DRV_INFERNO),
                    I18n::tr(StrKey::DRV_MARCH33),
                    I18n::tr(StrKey::DRV_NP9660)
                };
                ImGui::PushItemWidth(rw);
                ImGui::Combo("##UmdDrv", &editor_cfg_.umd_driver, drivers, 4);
                ImGui::PopItemWidth();

                ImGui::TextDisabled("%s", I18n::tr(StrKey::FIELD_BOOT_MODE));
                const char *boots[] = {"EBOOT.BIN", "EBOOT.OLD", "BOOT.BIN"};
                ImGui::PushItemWidth(rw);
                ImGui::Combo("##BootMode", &editor_cfg_.boot_mode, boots, 3);
                ImGui::PopItemWidth();

                ImGui::TextDisabled("%s", I18n::tr(StrKey::FIELD_PSBUTTON));
                const char *psbtns[] = {"Menu", "LiveArea", "Standard"};
                if (editor_cfg_.psbutton_mode < 0 || editor_cfg_.psbutton_mode > 2) editor_cfg_.psbutton_mode = 0;
                ImGui::PushItemWidth(rw);
                ImGui::Combo("##PsButton", &editor_cfg_.psbutton_mode, psbtns, 3);
                ImGui::PopItemWidth();

                ImGui::TextDisabled("%s", I18n::tr(StrKey::FIELD_CPU_SPEED));
                const char *cpus[] = {
                    "Default", "20/10", "50/25", "75/37", "100/50", "111/55", "122/61",
                    "133/66", "166/83", "200/100", "222/111", "266/133", "288/144", "300/150", "333/166"
                };
                if (editor_cfg_.cpu_speed < 0 || editor_cfg_.cpu_speed > 14) editor_cfg_.cpu_speed = 0;
                ImGui::PushItemWidth(rw);
                ImGui::Combo("##CpuSpeed", &editor_cfg_.cpu_speed, cpus, 15);
                ImGui::PopItemWidth();

                ImGui::Checkbox(I18n::tr(StrKey::FIELD_PLUGINS_GAME), &editor_cfg_.plugins_game);
                ImGui::Checkbox(I18n::tr(StrKey::FIELD_PLUGINS_POPS), &editor_cfg_.plugins_pops);
                ImGui::Checkbox(I18n::tr(StrKey::FIELD_SUSPEND), &editor_cfg_.suspend_threads);
                ImGui::Checkbox(I18n::tr(StrKey::FIELD_HIGH_MEM), &editor_cfg_.high_memory);
                ImGui::Checkbox(I18n::tr(StrKey::FIELD_NONPDRM), &editor_cfg_.nonpdrm_plugin);
                ImGui::Checkbox(I18n::tr(StrKey::FIELD_CUSTOM_LOGO), &editor_cfg_.custom_startdat);
                ImGui::Checkbox(I18n::tr(StrKey::FIELD_AUTO_SAVESTATE), &editor_cfg_.auto_savestate);
                if (editor_cfg_.auto_savestate) {
                    ImGui::PushItemWidth(rw);
                    ImGui::SliderInt("##SavSlot", &editor_cfg_.savestate_slot, 0, 9, "Slot %d");
                    ImGui::PopItemWidth();
                }

                ImGui::TextDisabled("%s", I18n::tr(StrKey::FIELD_CUSTOM_ICON));
                drawCustomImageCombo("##CustomIcon", rw, custom_images_, editor_cfg_.custom_icon_path);

                ImGui::TextDisabled("%s", I18n::tr(StrKey::FIELD_CUSTOM_BG));
                drawCustomImageCombo("##CustomBg", rw, custom_images_, editor_cfg_.custom_bg_path);

                ImGui::TextDisabled("%s", I18n::tr(StrKey::FIELD_CUSTOM_STARTUP));
                drawCustomImageCombo("##CustomStart", rw, custom_images_, editor_cfg_.custom_startup_path, true);

                ImGui::TextDisabled("%s", I18n::tr(StrKey::FIELD_BG_COLOR));
                const char *bg_names[21] = {
                    I18n::tr(StrKey::BG_COLOR_AUTO),
                    "1. Cyan", "2. Royal Blue", "3. Indigo", "4. Violet", "5. Magenta",
                    "6. Ruby", "7. Coral", "8. Gold", "9. Lime", "10. Emerald",
                    "11. Teal", "12. Sky Blue", "13. Rose", "14. Peach", "15. Turquoise",
                    "16. Orchid", "17. Mint", "18. Silver", "19. Carbon", "20. Champagne"
                };
                int n_cols = ImageUtils::getBgColorCount();
                if (editor_cfg_.bg_color < 0 || editor_cfg_.bg_color > n_cols) editor_cfg_.bg_color = 0;
                ImGui::PushItemWidth(rw);
                ImGui::Combo("##BgColorCombo", &editor_cfg_.bg_color, bg_names, 21);
                ImGui::PopItemWidth();

                ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4.0f, 4.0f));
                for (int c = 1; c <= n_cols; c++) {
                    if (c != 1 && c != 11) ImGui::SameLine();
                    uint8_t sr = 0, sg = 0, sb = 0;
                    ImageUtils::getBgColorRgb(c, sr, sg, sb);
                    bool sel = (editor_cfg_.bg_color == c);
                    char sw_id[32];
                    std::snprintf(sw_id, sizeof(sw_id), "##BgSw%d", c);
                    ImVec4 sw_v(sr / 255.0f, sg / 255.0f, sb / 255.0f, 1.0f);
                    ImVec4 sw_hov(std::min(1.0f, sw_v.x + 0.14f), std::min(1.0f, sw_v.y + 0.14f), std::min(1.0f, sw_v.z + 0.14f), 1.0f);
                    ImGui::PushStyleColor(ImGuiCol_Button, sw_v);
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, sw_hov);
                    if (sel) {
                        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 2.0f);
                        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
                    }
                    if (ImGui::Button(sw_id, ImVec2(20.0f, 20.0f))) {
                        editor_cfg_.bg_color = c;
                    }
                    if (sel) {
                        ImGui::PopStyleColor();
                        ImGui::PopStyleVar();
                    }
                    ImGui::PopStyleColor(2);
                }
                ImGui::PopStyleVar();
            }
        }
    } else if (right_tab_ == 1) {
        std::string bm_lbl = truncateToWidth(I18n::tr(StrKey::BATCH_MISSING), rw - 12.0f);
        if (ImGui::Button(bm_lbl.c_str(), ImVec2(rw, 28.0f))) {
            triggerCreateMissingBatch();
        }
        std::string bs_lbl = truncateToWidth(I18n::tr(StrKey::BATCH_SELECTED), rw - 12.0f);
        if (ImGui::Button(bs_lbl.c_str(), ImVec2(rw, 28.0f))) {
            triggerCreateSelectedBatch();
        }
        std::string bh_lbl = truncateToWidth(I18n::tr(StrKey::BATCH_HD_MISSING), rw - 12.0f);
        if (ImGui::Button(bh_lbl.c_str(), ImVec2(rw, 28.0f))) {
            triggerDownloadMissingHdBatch();
        }
        std::string bk_lbl = truncateToWidth(I18n::tr(StrKey::BACKUP_BUBBLES), 108.0f);
        if (ImGui::Button(bk_lbl.c_str(), ImVec2(118.0f, 26.0f))) {
            bubble_mgr_.startBackup(&progress_);
        }
        ImGui::SameLine(0.0f, 6.0f);
        std::string rs_lbl = truncateToWidth(I18n::tr(StrKey::RESTORE_BUBBLES), 108.0f);
        if (ImGui::Button(rs_lbl.c_str(), ImVec2(118.0f, 26.0f))) {
            bubble_mgr_.startRestore(&progress_);
        }
        std::string sc_lbl = truncateToWidth(I18n::tr(StrKey::RESCAN_ALL), rw - 12.0f);
        if (ImGui::Button(sc_lbl.c_str(), ImVec2(rw, 26.0f))) {
            scanner_.startAsyncScan(true, &progress_);
        }

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::PushTextWrapPos(ImGui::GetCursorPos().x + rw);
        ImGui::TextColored(ImVec4(0.0f, 0.85f, 1.0f, 1.0f), "%s", I18n::tr(StrKey::TAIHEN_ABM_TITLE));
        ImGui::TextColored(taihen_.adrenaline_installed ? ImVec4(0.24f, 0.90f, 0.54f, 1.0f) : ImVec4(1.0f, 0.40f, 0.40f, 1.0f),
                           "%s", taihen_.adrenaline_installed ? I18n::tr(StrKey::TAIHEN_ADRENALINE_OK) : I18n::tr(StrKey::TAIHEN_ADRENALINE_MISSING));

        const char *abm_txt = I18n::tr(StrKey::TAIHEN_ABM_MISSING);
        ImVec4 abm_col(1.0f, 0.45f, 0.40f, 1.0f);
        if (taihen_.abm_modules_ok) {
            abm_col = ImVec4(0.24f, 0.90f, 0.54f, 1.0f);
            abm_txt = (taihen_.adr_family == AdrenalineFamily::ISAGE_V8)
                          ? I18n::tr(StrKey::TAIHEN_ABM_OK_V8)
                          : I18n::tr(StrKey::TAIHEN_ABM_OK_V7);
        }
        ImGui::TextColored(abm_col, "%s", abm_txt);

        ImGui::TextColored(taihen_.kernel_plugin_ok ? ImVec4(0.24f, 0.90f, 0.54f, 1.0f) : ImVec4(1.0f, 0.70f, 0.25f, 1.0f),
                           "%s", taihen_.kernel_plugin_ok ? I18n::tr(StrKey::TAIHEN_KERNEL_OK) : I18n::tr(StrKey::TAIHEN_KERNEL_MISSING));
        ImGui::PopTextWrapPos();
        drawTruncatedText(taihen_.config_path.c_str(), rw, IM_COL32(150, 175, 200, 255));

        std::string abm_auto = truncateToWidth(I18n::tr(StrKey::BTN_ABM_AUTO), rw - 12.0f) + "##AbmAutoBtn";
        if (ImGui::Button(abm_auto.c_str(), ImVec2(rw, 26.0f))) {
            taihen_ = TaihenSetup::applyAction(AdrPatchAction::CHECK_OR_AUTO);
            if (taihen_.kernel_added_now) show_reboot_modal_ = true;
        }
        std::string abm_v7 = truncateToWidth(I18n::tr(StrKey::BTN_ABM_V7), 108.0f) + "##AbmV7Btn";
        if (ImGui::Button(abm_v7.c_str(), ImVec2(118.0f, 26.0f))) {
            taihen_ = TaihenSetup::applyAction(AdrPatchAction::INSTALL_V7);
            if (taihen_.kernel_added_now) show_reboot_modal_ = true;
        }
        ImGui::SameLine(0.0f, 6.0f);
        std::string abm_v8 = truncateToWidth(I18n::tr(StrKey::BTN_ABM_V8), 108.0f) + "##AbmV8Btn";
        if (ImGui::Button(abm_v8.c_str(), ImVec2(118.0f, 26.0f))) {
            taihen_ = TaihenSetup::applyAction(AdrPatchAction::INSTALL_V8);
            if (taihen_.kernel_added_now) show_reboot_modal_ = true;
        }
        if (taihen_.has_backup) {
            std::string abm_res = truncateToWidth(I18n::tr(StrKey::BTN_ABM_RESTORE), rw - 12.0f) + "##AbmResBtn";
            if (ImGui::Button(abm_res.c_str(), ImVec2(rw, 26.0f))) {
                taihen_ = TaihenSetup::applyAction(AdrPatchAction::RESTORE_BACKUP);
                if (taihen_.kernel_added_now) show_reboot_modal_ = true;
            }
        }
        if (taihen_.kernel_added_now) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.70f, 0.36f, 0.06f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.88f, 0.48f, 0.10f, 1.0f));
            std::string reb = truncateToWidth(I18n::tr(StrKey::BTN_REBOOT_NOW), rw - 12.0f) + "##TabRebootBtn";
            if (ImGui::Button(reb.c_str(), ImVec2(rw, 28.0f))) {
                scePowerRequestColdReset();
            }
            ImGui::PopStyleColor(2);
        }
    } else {
        if (last_right_tab_ != 2) {
            refreshCustomImagesAndStorage();
        }
        ImGui::TextDisabled("%s", I18n::tr(StrKey::SETTINGS_LANGUAGE));
        int cur_lang = static_cast<int>(I18n::getLang());
        const char *lang_names[6] = {"English", "Italiano", "Espanol", "Francais", "Deutsch", "Nihongo"};
        ImGui::PushItemWidth(rw);
        if (ImGui::Combo("##SettingsLang", &cur_lang, lang_names, 6)) {
            I18n::setLang(static_cast<AppLang>(cur_lang));
            saveAppSettings();
        }
        ImGui::PopItemWidth();

        ImGui::Spacing();
        ImGui::TextDisabled("%s", I18n::tr(StrKey::SETTINGS_CONFIRM_BTN));
        ImGui::TextColored(ImVec4(0.0f, 0.85f, 1.0f, 1.0f), "%s",
                           I18n::isConfirmCross() ? I18n::tr(StrKey::CONFIRM_CROSS) : I18n::tr(StrKey::CONFIRM_CIRCLE));

        ImGui::Spacing();
        ImGui::TextDisabled("%s", I18n::tr(StrKey::SETTINGS_COVER_URL));
        ImGui::PushItemWidth(rw);
        if (ImGui::InputText("##CoverRepo", cover_url_buf_, sizeof(cover_url_buf_))) {
            cover_url_dirty_ = true;
        }
        if (cover_url_dirty_ && !ImGui::IsItemActive()) {
            saveAppSettings();
            cover_url_dirty_ = false;
        }
        ImGui::PopItemWidth();

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::TextDisabled("%s", I18n::tr(StrKey::STORAGE_FREE));
        for (const auto &ps : s_storage_spaces) {
            if (!ps.mounted || ps.total_bytes == 0) continue;
            char fbuf[24];
            char tbuf[24];
            char row_buf[64];
            formatBytesShort(ps.free_bytes, fbuf, sizeof(fbuf));
            formatBytesShort(ps.total_bytes, tbuf, sizeof(tbuf));
            std::snprintf(row_buf, sizeof(row_buf), "%s %s / %s", ps.partition.c_str(), fbuf, tbuf);
            drawTruncatedText(row_buf, rw, IM_COL32(210, 232, 250, 255));
            float used_ratio = 1.0f - static_cast<float>(static_cast<double>(ps.free_bytes) / static_cast<double>(ps.total_bytes));
            if (used_ratio < 0.0f) used_ratio = 0.0f;
            if (used_ratio > 1.0f) used_ratio = 1.0f;
            ImVec4 bar_col = (used_ratio > 0.90f) ? ImVec4(0.92f, 0.36f, 0.24f, 1.0f) : ImVec4(0.00f, 0.72f, 0.92f, 1.0f);
            ImGui::PushStyleColor(ImGuiCol_PlotHistogram, bar_col);
            ImGui::ProgressBar(used_ratio, ImVec2(rw, 10.0f), "");
            ImGui::PopStyleColor();
        }

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::PushTextWrapPos(ImGui::GetCursorPos().x + rw);
        ImGui::TextColored(ImVec4(0.0f, 0.85f, 1.0f, 1.0f), "Bubblix Manager v01.00");
        ImGui::Text("Title ID: BBLX00000");
        ImGui::Text("Author: theheroGAC");
        ImGui::TextWrapped("Adrenaline v7.0 & v8.0.2 (isage) ABM Engine");
        ImGui::PopTextWrapPos();
    }
    if (last_right_tab_ == 2 && right_tab_ != 2 && cover_url_dirty_) {
        saveAppSettings();
        cover_url_dirty_ = false;
    }
    last_right_tab_ = right_tab_;

    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

void BubblixUI::drawBottomCommandBar() {
    ImGui::BeginChild("BottomBar", ImVec2(940.0f, 34.0f), true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    if (ImGui::IsWindowFocused()) any_known_window_focused_ = true;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImVec2 wp = ImGui::GetWindowPos();
    float cy = wp.y + 17.0f;
    float x = wp.x + 18.0f;

    PsIcon confirm_ico = I18n::isConfirmCross() ? PsIcon::CROSS : PsIcon::CIRCLE;
    PsIcon cancel_ico = I18n::isConfirmCross() ? PsIcon::CIRCLE : PsIcon::CROSS;

    struct Hint { PsIcon icon; const char *lbl; float step; };
    const Hint hints[6] = {
        {confirm_ico, I18n::tr(StrKey::BTN_SELECT), 94.0f},
        {cancel_ico, I18n::tr(StrKey::BTN_CANCEL), 96.0f},
        {PsIcon::SQUARE, I18n::tr(StrKey::BTN_BATCH), 94.0f},
        {PsIcon::TRIANGLE, I18n::tr(StrKey::BTN_TOOLS), 112.0f},
        {PsIcon::START, I18n::tr(StrKey::BTN_ACTION), 122.0f},
        {PsIcon::SELECT, I18n::tr(StrKey::BTN_SCAN), 118.0f}
    };

    for (int i = 0; i < 6; i++) {
        drawPsIcon(dl, ImVec2(x, cy), 9.5f, hints[i].icon);
        std::string txt = truncateToWidth(hints[i].lbl, hints[i].step - 22.0f);
        dl->AddText(ImVec2(x + 15.0f, cy - 7.0f), IM_COL32(215, 232, 248, 255), txt.c_str());
        x += hints[i].step;
    }

    drawPsIcon(dl, ImVec2(wp.x + 670.0f, cy), 9.5f, PsIcon::L1);
    drawPsIcon(dl, ImVec2(wp.x + 706.0f, cy), 9.5f, PsIcon::R1);
    std::string pan_lbl = truncateToWidth(I18n::tr(StrKey::BTN_PANEL), 82.0f);
    dl->AddText(ImVec2(wp.x + 726.0f, cy - 7.0f), IM_COL32(0, 224, 255, 255), pan_lbl.c_str());
    dl->AddText(ImVec2(wp.x + 820.0f, cy - 7.0f), IM_COL32(150, 180, 210, 255), "Stick:Ptr");
    ImGui::EndChild();
}

void BubblixUI::drawProgressModal() {
    bool want_open = progress_.show_modal.load() && (progress_.active.load() || progress_.finished.load());
    if (want_open && !ImGui::IsPopupOpen("BubblixModal")) {
        ImGui::OpenPopup("BubblixModal");
    }
    if (!want_open && !ImGui::IsPopupOpen("BubblixModal")) return;

    ImGui::SetNextWindowPos(ImVec2(kScreenW * 0.5f, kScreenH * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(480.0f, 195.0f), ImGuiCond_Always);

    if (ImGui::BeginPopupModal("BubblixModal", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar)) {
        if (!want_open) {
            ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
            return;
        }
        ImGui::TextColored(ImVec4(0.0f, 0.85f, 1.0f, 1.0f), "%s", progress_.op_title.c_str());
        ImGui::Separator();
        ImGui::Spacing();

        float frac = progress_.fraction.load();
        if (frac < 0.0f) frac = 0.0f;
        if (frac > 1.0f) frac = 1.0f;
        char overlay[32];
        std::snprintf(overlay, sizeof(overlay), "%.0f%%", frac * 100.0f);
        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ImVec4(0.0f, 0.80f, 1.0f, 1.0f));
        ImGui::ProgressBar(frac, ImVec2(460.0f, 24.0f), overlay);
        ImGui::PopStyleColor();

        ImGui::Spacing();
        int cur = progress_.current.load();
        int tot = progress_.total.load();
        ImGui::Text("%d / %d", cur, tot);

        std::string item = progress_.current_item;
        drawTruncatedText(item.c_str(), 460.0f, IM_COL32(180, 210, 235, 255));

        if (progress_.finished.load()) {
            ImGui::Spacing();
            ImU32 scol = progress_.success.load() ? IM_COL32(62, 230, 138, 255) : IM_COL32(255, 92, 92, 255);
            drawTruncatedText(progress_.status_msg.c_str(), 324.0f, scol);
            ImGui::SameLine(340.0f);
            if (ImGui::Button(I18n::tr(StrKey::BTN_CLOSE), ImVec2(120.0f, 28.0f))) {
                progress_.finished = false;
                focus_panel_pending_ = true;
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndPopup();
    }
}

void BubblixUI::drawRebootModal() {
    bool blocked_by_op = progress_.active.load() || progress_.finished.load() || ImGui::IsPopupOpen("BubblixModal");
    bool want_open = show_reboot_modal_ && !blocked_by_op;
    if (want_open && !ImGui::IsPopupOpen("RebootModal")) {
        ImGui::OpenPopup("RebootModal");
    }
    if (!want_open && !ImGui::IsPopupOpen("RebootModal")) return;

    ImGui::SetNextWindowPos(ImVec2(kScreenW * 0.5f, kScreenH * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(480.0f, 190.0f), ImGuiCond_Always);

    if (ImGui::BeginPopupModal("RebootModal", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar)) {
        if (!want_open) {
            ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
            return;
        }
        ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.24f, 1.0f), "%s", I18n::tr(StrKey::REBOOT_TITLE));
        ImGui::Separator();
        ImGui::Spacing();
        ImGui::PushTextWrapPos(ImGui::GetCursorPos().x + 460.0f);
        ImGui::TextWrapped("%s", I18n::tr(StrKey::REBOOT_MSG));
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
        ImGui::Spacing();

        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.72f, 0.38f, 0.06f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.90f, 0.50f, 0.10f, 1.0f));
        std::string reb_btn = truncateToWidth(I18n::tr(StrKey::BTN_REBOOT_NOW), 210.0f) + "##RebootNowBtn";
        if (ImGui::Button(reb_btn.c_str(), ImVec2(224.0f, 34.0f))) {
            scePowerRequestColdReset();
        }
        ImGui::PopStyleColor(2);
        ImGui::SetItemDefaultFocus();

        ImGui::SameLine(0.0f, 12.0f);
        std::string lat_btn = truncateToWidth(I18n::tr(StrKey::BTN_LATER), 210.0f) + "##RebootLaterBtn";
        if (ImGui::Button(lat_btn.c_str(), ImVec2(224.0f, 34.0f))) {
            show_reboot_modal_ = false;
            focus_panel_pending_ = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void BubblixUI::triggerCreateSelectedBatch() {
    std::vector<GameEntry> targets;
    for (const auto &g : games_) {
        if (g.selected) targets.push_back(g);
    }
    if (!targets.empty()) {
        bubble_mgr_.startBatchCreate(targets, &progress_);
    }
}

void BubblixUI::triggerCreateMissingBatch() {
    std::vector<GameEntry> targets;
    for (const auto &g : games_) {
        if (!g.has_bubble) targets.push_back(g);
    }
    if (!targets.empty()) {
        bubble_mgr_.startBatchCreate(targets, &progress_);
    }
}

void BubblixUI::render() {
    std::vector<GameEntry> scanned;
    if (scanner_.pollScanResult(scanned)) {
        games_ = std::move(scanned);
        applyFavoritesToGames();
        refreshCustomImagesAndStorage();
        rebuildFilteredIndices();
        if (!filtered_indices_.empty() && !ImGui::IsAnyItemActive()) {
            left_focus_zone_ = 1;
        }
    }

    bool bm_changed = false;
    if (bubble_mgr_.pollFinished(bm_changed) && bm_changed) {
        scanner_.linkExistingBubbles(games_);
        refreshCustomImagesAndStorage();
        rebuildFilteredIndices();
        syncEditorFromSelected();
    }

    bool dl_ok = false;
    if (downloader_.pollFinished(dl_ok)) {
        if (dl_ok) {
            if (active_dl_batch_) {
                for (const auto &g : games_) {
                    tex_cache_.invalidate("ico_" + g.path + "_" + g.game_id);
                    tex_cache_.invalidate("bg_" + g.path + "_" + g.game_id + "_c0");
                }
            } else if (active_dl_refresh_ && !active_dl_game_id_.empty()) {
                for (const auto &g : games_) {
                    if (g.game_id == active_dl_game_id_) {
                        tex_cache_.invalidate("ico_" + g.path + "_" + g.game_id);
                        tex_cache_.invalidate("bg_" + g.path + "_" + g.game_id + "_c0");
                    }
                }
            }
        }
        active_dl_refresh_ = false;
        active_dl_batch_ = false;
    }

    tex_cache_.processUploads();

    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(kScreenW, kScreenH), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    any_known_window_focused_ = false;
    ImGui::Begin("BubblixRoot", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                 ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                 ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollbar);
    if (ImGui::IsWindowFocused()) any_known_window_focused_ = true;

    drawAnimatedBackground(ImGui::GetWindowDrawList());

    drawHeaderBar();
    drawLeftLibraryPanel();
    ImGui::SameLine(0.0f, 8.0f);
    drawCenterPreviewPanel();
    ImGui::SameLine(0.0f, 8.0f);
    drawRightInspectorPanel();
    drawBottomCommandBar();
    drawProgressModal();
    drawRebootModal();

    ImGui::End();
    ImGui::PopStyleVar(2);

    block_nav_switch_ = !any_known_window_focused_ ||
                        ImGui::IsAnyItemActive() ||
                        ImGui::IsPopupOpen("BubblixModal") ||
                        ImGui::IsPopupOpen("RebootModal") ||
                        progress_.active.load() ||
                        progress_.finished.load() ||
                        show_reboot_modal_;
}
