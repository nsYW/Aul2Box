#pragma once

#include "quickfx_types.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <config2.h>

#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

struct EDIT_HANDLE;

namespace qfx {

class CatalogIndex;

// Custom window messages posted to the popup/dock host window (UI thread safe)
constexpr UINT WM_QFX_TOGGLE_POPUP    = WM_APP + 0x201;
constexpr UINT WM_QFX_SAVE_PRESET     = WM_APP + 0x202;
constexpr UINT WM_QFX_MARK_DIRTY      = WM_APP + 0x203;
// WPARAM = default tab, LPARAM = result cap (0 disables the launcher).
constexpr UINT WM_QFX_SEARCH_OPTIONS  = WM_APP + 0x204;
constexpr UINT WM_QFX_RELOAD_LANG     = WM_APP + 0x205;

class QuickFxPopup {
public:
    using ApplyCallback       = std::function<void(const CatalogItem&)>;
    using RefreshCallback     = std::function<void()>;
    using SaveCallback        = std::function<bool(const std::wstring& preset_name, std::wstring& out_saved_path)>;
    using SaveRequestCallback = std::function<void()>;

    QuickFxPopup() = default;
    ~QuickFxPopup();

    QuickFxPopup(const QuickFxPopup&) = delete;
    QuickFxPopup& operator=(const QuickFxPopup&) = delete;

    // Create hidden floating popup window on the AviUtl2 UI thread
    bool initialize(
        HINSTANCE hinst,
        HWND host_hwnd,
        CatalogIndex* catalog,
        ApplyCallback on_apply,
        RefreshCallback on_refresh,
        CONFIG_HANDLE* config = nullptr);

    // Create dockable sidebar client window for AviUtl2 View (register_window_client)
    bool initialize_docked(
        HINSTANCE hinst,
        HWND host_hwnd,
        CatalogIndex* catalog,
        ApplyCallback on_apply,
        RefreshCallback on_refresh,
        CONFIG_HANDLE* config = nullptr);

    void shutdown();

    void show_popup();
    void hide_popup();
    void toggle_popup();
    bool is_visible() const noexcept;
    bool is_docked() const noexcept { return docked_; }

    void set_actions(EDIT_HANDLE* api, DWORD version) noexcept;
    void set_config(CONFIG_HANDLE* config) noexcept { config_ = config; }
    void set_save_request_handler(SaveRequestCallback on_save_request) { on_save_request_ = std::move(on_save_request); }
    bool post_reload_language() noexcept;
    void mark_catalog_dirty() noexcept { catalog_dirty_ = true; }
    HWND hwnd() const noexcept { return hwnd_; }

    // Trigger dark-mode modal prompt to save a captured UTF-8 object alias as .object
    void prompt_save_preset(
        const std::wstring& suggested_name,
        const SaveCallback& on_save);

    // Non-blocking status toast briefly shown if desired
    void set_host_hwnd(HWND host_hwnd) noexcept { host_hwnd_ = host_hwnd; }

private:
    static LRESULT CALLBACK wnd_proc_static(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
    static LRESULT CALLBACK edit_proc_static(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);

    LRESULT handle_message(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
    LRESULT handle_edit_message(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);

    void update_dpi_metrics();
    void recreate_fonts();
    void layout_children();
    void recompute_results(bool preserve_folder_focus = false, const std::wstring& focus_folder_key = L"");
    void toggle_folder_at(int row_idx, int force_state = -1); // -1=toggle, 0=collapse, 1=expand
    void ensure_selection_visible();
    void apply_selected();
    void save_dragged_position();
    void paint_window(HDC hdc);
    void paint_title_bar(HDC hdc, const RECT& area);
    void paint_chip_bar(HDC hdc, const RECT& area);
    void paint_list_area(HDC hdc, const RECT& area);
    void paint_status_bar(HDC hdc, const RECT& area);

    int  hit_test_row(int x, int y) const noexcept;
    int  hit_test_chip(int x, int y) const noexcept;
    bool hit_test_close_btn(int x, int y) const noexcept;
    bool hit_test_title_bar(int x, int y) const noexcept;
    int  visible_row_count() const noexcept;
    void position_popup_window();

    int  px(int dip) const noexcept;
    std::wstring tr(const wchar_t* key, const wchar_t* fallback) const;
    std::wstring localized_badge(ItemKind kind) const;
    std::wstring localized_chip_label(int index) const;
    std::wstring localized_folder_title(const DisplayRow& row) const;
    void layout_chips();
    bool create_common(
        HINSTANCE hinst,
        HWND host_hwnd,
        CatalogIndex* catalog,
        ApplyCallback on_apply,
        RefreshCallback on_refresh,
        CONFIG_HANDLE* config,
        bool docked);

    HINSTANCE       hinst_           = nullptr;
    CONFIG_HANDLE*  config_          = nullptr;
    bool            docked_          = false;
    HWND            hwnd_            = nullptr;
    HWND            edit_hwnd_       = nullptr;
    HWND            host_hwnd_       = nullptr;
    WNDPROC         orig_edit_proc_  = nullptr;

    EDIT_HANDLE*    actions_api_ = nullptr;
    DWORD           actions_version_ = 0;
    wchar_t         prefix_ = 0;
    std::vector<CatalogItem> actions_;
    const std::vector<CatalogItem>& current_items() const;
    CatalogIndex*       catalog_         = nullptr;
    ApplyCallback       on_apply_;
    RefreshCallback     on_refresh_;
    SaveRequestCallback on_save_request_;

    bool            registered_instance_ = false;
    bool            in_modal_prompt_     = false;
    bool            catalog_dirty_   = true;
    bool            suppress_hide_   = false;
    bool            is_dragging_     = false;
    bool            tracking_mouse_  = false;
    bool            hover_close_     = false;
    bool            has_user_pos_    = false;
    POINT           user_pos_        = { 0, 0 };

    float           dpi_scale_       = 1.0f;
    int             win_w_           = 580;
    int             win_h_           = 476;
    int             title_bar_h_     = 30;
    int             search_bar_h_    = 48;
    int             chip_bar_h_      = 30;
    int             status_bar_h_    = 30;
    int             row_h_           = 36;

    HFONT           font_search_     = nullptr;
    HFONT           font_title_      = nullptr;
    HFONT           font_sub_        = nullptr;
    HFONT           font_badge_      = nullptr;
    HBRUSH          brush_edit_bg_   = nullptr;

    FilterMode                             chip_mode_        = FilterMode::All;
    FilterMode                             default_mode_     = FilterMode::All;
    size_t                                 max_results_      = 80;
    std::wstring                           query_text_;
    bool                                   folder_view_      = true;
    size_t                                 total_match_items_ = 0;
    std::vector<DisplayRow>                display_rows_;
    std::unordered_map<std::wstring, bool> folder_overrides_;
    int                                    selected_         = 0;
    int                                    hover_row_        = -1;
    int                                    scroll_top_       = 0;

    RECT            title_bar_rect_  = {};
    RECT            close_btn_rect_  = {};
    RECT            chip_rects_[5]   = {};
    RECT            list_rect_       = {};
    RECT            search_box_rect_ = {};
};

} // namespace qfx
