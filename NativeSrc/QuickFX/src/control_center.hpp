#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <config2.h>

#include "../../PublicSDK/aul2box_control.hpp"

#include <string>
#include <vector>

namespace qfx {

class ControlCenterWindow {
public:
    ControlCenterWindow() = default;
    ~ControlCenterWindow();

    ControlCenterWindow(const ControlCenterWindow&) = delete;
    ControlCenterWindow& operator=(const ControlCenterWindow&) = delete;

    static constexpr UINT WM_CTRL_SHOW        = WM_APP + 0x41;
    static constexpr UINT WM_CTRL_RELOAD_LANG = WM_APP + 0x42;

    bool init(HINSTANCE hinst, CONFIG_HANDLE* config);
    void set_config(CONFIG_HANDLE* config) noexcept { m_config = config; }
    void reload_language();
    bool post_reload_language() noexcept;
    void destroy();

    // Open or bring to front, selecting plugin_index (-1 = Overview, 0..9 = specific plugin)
    void show(int plugin_index, HWND parent_hwnd);
    bool post_show(int plugin_index, HWND parent_hwnd) noexcept;
    void hide();
    bool is_visible() const noexcept;
    HWND hwnd() const noexcept { return m_hwnd; }

private:
    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handle_message(UINT msg, WPARAM wp, LPARAM lp);

    std::wstring tr(const wchar_t* key) const;
    void apply_dpi(UINT dpi);
    int  sx(int v) const noexcept { return MulDiv(v, static_cast<int>(m_dpi), 96); }

    void select_tab(int tab_index);
    void clear_dynamic_controls();
    void rebuild_right_pane();
    void refresh_statuses();
    void save_current_plugin_settings();
    void reset_current_plugin_settings();
    void evict_all_plugins();
    void reset_all_plugins();
    void set_toast(const std::wstring& msg, bool is_error = false);

    void paint(HDC hdc);
    void paint_sidebar(HDC hdc, const RECT& rc);
    void paint_right_header_and_cards(HDC hdc, const RECT& rc);
    void paint_footer(HDC hdc, const RECT& rc);

    int hit_test_sidebar(int x, int y) const noexcept;
    int hit_test_overview_card(int x, int y) const noexcept;

    HINSTANCE      m_hinst  = nullptr;
    CONFIG_HANDLE* m_config = nullptr;
    HWND           m_hwnd   = nullptr;
    UINT           m_dpi    = 96;

    HFONT     m_font_title = nullptr;
    HFONT     m_font_bold  = nullptr;
    HFONT     m_font_reg   = nullptr;
    HFONT     m_font_small = nullptr;

    HBRUSH    m_br_bg      = nullptr;
    HBRUSH    m_br_card    = nullptr;
    HBRUSH    m_br_edit    = nullptr;

    int       m_selected       = aul2box_ctrl::kPluginOverview;
    int       m_hover_tab      = -2;
    int       m_hover_card     = -1;
    bool      m_tracking_mouse = false;

    struct PluginLiveState {
        bool         loaded  = false;
        bool         enabled = true;
        std::wstring status;
    };
    PluginLiveState m_live[aul2box_ctrl::kPluginCount]{};

    struct SettingRow {
        int  setting_idx = 0;
        HWND ctrl_main   = nullptr;
        HWND btn_minus   = nullptr;
        HWND btn_plus    = nullptr;
        HWND lbl_unit    = nullptr;
        RECT row_rect    = {};
    };
    std::vector<SettingRow> m_rows;
    std::vector<HWND>       m_action_btns;
    RECT                    m_card_rects[aul2box_ctrl::kPluginCount]{};

    std::wstring m_toast_text;
    bool         m_toast_error = false;
};

} // namespace qfx
