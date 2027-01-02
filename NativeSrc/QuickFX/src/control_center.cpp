#include "control_center.hpp"

#include <shellapi.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cwchar>

namespace qfx {

namespace {

constexpr const wchar_t* kCtrlClassName = L"Aul2Box_ControlCenter_WndV1";

constexpr COLORREF kColBg         = RGB(24, 26, 31);
constexpr COLORREF kColSidebar    = RGB(19, 21, 26);
constexpr COLORREF kColCard       = RGB(32, 35, 43);
constexpr COLORREF kColCardHover  = RGB(40, 45, 56);
constexpr COLORREF kColEditBg     = RGB(20, 22, 28);
constexpr COLORREF kColBorder     = RGB(48, 54, 68);
constexpr COLORREF kColAccent     = RGB(59, 130, 246);
constexpr COLORREF kColSelBg      = RGB(37, 56, 88);
constexpr COLORREF kColText       = RGB(241, 245, 249);
constexpr COLORREF kColSubText    = RGB(148, 163, 184);
constexpr COLORREF kColGreen      = RGB(34, 197, 94);
constexpr COLORREF kColAmber      = RGB(245, 158, 11);
constexpr COLORREF kColGray       = RGB(107, 114, 128);
constexpr COLORREF kColRed        = RGB(239, 68, 68);

constexpr int kIdBtnSave          = 4001;
constexpr int kIdBtnResetPlugin   = 4002;
constexpr int kIdBtnOpenIni       = 4003;
constexpr int kIdBtnAction0       = 4004;
constexpr int kIdBtnAction1       = 4005;
constexpr int kIdBtnEvictAll      = 4006;
constexpr int kIdBtnRefreshAll    = 4007;
constexpr int kIdBtnResetAll      = 4008;
constexpr int kIdBtnLaunchQuickFx = 4009;

constexpr int kIdSettingBase      = 5000;

bool live_setting(int plugin, int row) noexcept {
    return aul2box_ctrl::is_setting_live(plugin, row);
}

UINT detect_system_dpi(HWND hwnd) noexcept {
    if (HMODULE u32 = ::GetModuleHandleW(L"user32.dll")) {
        using GetDpiForWindowFn = UINT (WINAPI*)(HWND);
        if (hwnd) {
            if (auto fn = reinterpret_cast<GetDpiForWindowFn>(::GetProcAddress(u32, "GetDpiForWindow"))) {
                const UINT d = fn(hwnd);
                if (d >= 96u) return d;
            }
        }
        using GetDpiForSystemFn = UINT (WINAPI*)();
        if (auto fn = reinterpret_cast<GetDpiForSystemFn>(::GetProcAddress(u32, "GetDpiForSystem"))) {
            const UINT d = fn();
            if (d >= 96u) return d;
        }
    }
    HDC hdc = ::GetDC(nullptr);
    UINT dpi = 96u;
    if (hdc) {
        dpi = static_cast<UINT>(::GetDeviceCaps(hdc, LOGPIXELSY));
        ::ReleaseDC(nullptr, hdc);
    }
    return dpi >= 96u ? dpi : 96u;
}

std::wstring detect_ui_font_face() {
    NONCLIENTMETRICSW ncm{};
    ncm.cbSize = sizeof(ncm);
    if (::SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0) && ncm.lfMessageFont.lfFaceName[0]) {
        return std::wstring(ncm.lfMessageFont.lfFaceName);
    }
    return L"Segoe UI";
}

void try_enable_dark_titlebar(HWND hwnd) noexcept {
    HMODULE hdwm = ::GetModuleHandleW(L"dwmapi.dll");
    bool loaded = false;
    if (!hdwm) {
        hdwm = ::LoadLibraryW(L"dwmapi.dll");
        loaded = (hdwm != nullptr);
    }
    if (!hdwm) return;
    using DwmSetAttrFn = HRESULT (WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
    auto fn = reinterpret_cast<DwmSetAttrFn>(::GetProcAddress(hdwm, "DwmSetWindowAttribute"));
    if (fn) {
        BOOL dark = TRUE;
        fn(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
    }
    if (loaded) ::FreeLibrary(hdwm);
}

int parse_edit_int(HWND edit_hwnd, int def_val, int min_val, int max_val) noexcept {
    wchar_t buf[64] = {};
    ::GetWindowTextW(edit_hwnd, buf, static_cast<int>(std::size(buf)));
    wchar_t* end = nullptr;
    errno = 0;
    const long long parsed = std::wcstoll(buf, &end, 10);
    if (end == buf) {
        return std::clamp(def_val, min_val, max_val);
    }
    if (errno == ERANGE || parsed < min_val) return min_val;
    if (parsed > max_val) return max_val;
    return static_cast<int>(parsed);
}

std::vector<std::wstring> split_pipe(const std::wstring& s) {
    std::vector<std::wstring> out;
    if (s.empty()) return out;
    size_t start = 0;
    while (start <= s.size()) {
        const size_t pos = s.find(L'|', start);
        if (pos == std::wstring::npos) {
            out.push_back(s.substr(start));
            break;
        }
        out.push_back(s.substr(start, pos - start));
        start = pos + 1;
    }
    return out;
}

void draw_round_rect(HDC hdc, const RECT& r, int radius, COLORREF fill, COLORREF border) noexcept {
    HBRUSH br = ::CreateSolidBrush(fill);
    HPEN pen  = ::CreatePen(PS_SOLID, 1, border);
    HGDIOBJ old_br = ::SelectObject(hdc, br);
    HGDIOBJ old_pn = ::SelectObject(hdc, pen);
    ::RoundRect(hdc, r.left, r.top, r.right, r.bottom, radius, radius);
    ::SelectObject(hdc, old_pn);
    ::SelectObject(hdc, old_br);
    ::DeleteObject(pen);
    ::DeleteObject(br);
}

void draw_circle(HDC hdc, int cx, int cy, int rad, COLORREF fill) noexcept {
    HBRUSH br = ::CreateSolidBrush(fill);
    HPEN pen  = ::CreatePen(PS_SOLID, 1, fill);
    HGDIOBJ old_br = ::SelectObject(hdc, br);
    HGDIOBJ old_pn = ::SelectObject(hdc, pen);
    ::Ellipse(hdc, cx - rad, cy - rad, cx + rad, cy + rad);
    ::SelectObject(hdc, old_pn);
    ::SelectObject(hdc, old_br);
    ::DeleteObject(pen);
    ::DeleteObject(br);
}

} // namespace

ControlCenterWindow::~ControlCenterWindow() {
    destroy();
}

std::wstring ControlCenterWindow::tr(const wchar_t* key) const {
    if (!key || !key[0]) return {};
    if (m_config && m_config->get_language_text) {
        LPCWSTR s = m_config->get_language_text(m_config, aul2box_ctrl::kLangSection, key);
        if (s && s[0]) return std::wstring(s);
    }
    return std::wstring(key);
}

bool ControlCenterWindow::init(HINSTANCE hinst, CONFIG_HANDLE* config) {
    if (m_hwnd) return true;
    m_hinst  = hinst;
    m_config = config;

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = &ControlCenterWindow::wnd_proc;
    wc.hInstance     = hinst;
    wc.hCursor       = ::LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kCtrlClassName;
    ::RegisterClassExW(&wc);

    m_br_bg   = ::CreateSolidBrush(kColBg);
    m_br_card = ::CreateSolidBrush(kColCard);
    m_br_edit = ::CreateSolidBrush(kColEditBg);

    apply_dpi(detect_system_dpi(nullptr));

    const DWORD style   = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    const DWORD exstyle = WS_EX_APPWINDOW;
    RECT wr = { 0, 0, sx(920), sx(660) };
    ::AdjustWindowRectEx(&wr, style, FALSE, exstyle);

    const std::wstring wtitle = tr(L"Aul2Box Control Center Window Title");
    m_hwnd = ::CreateWindowExW(
        exstyle,
        kCtrlClassName,
        wtitle.c_str(),
        style,
        CW_USEDEFAULT, CW_USEDEFAULT,
        wr.right - wr.left, wr.bottom - wr.top,
        nullptr, nullptr, hinst, this);
    if (!m_hwnd) {
        destroy();
        return false;
    }

    const UINT wd = detect_system_dpi(m_hwnd);
    if (wd != m_dpi) {
        apply_dpi(wd);
        RECT wr2 = { 0, 0, sx(920), sx(660) };
        ::AdjustWindowRectEx(&wr2, style, FALSE, exstyle);
        ::SetWindowPos(m_hwnd, nullptr, 0, 0, wr2.right - wr2.left, wr2.bottom - wr2.top,
                       SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }

    try_enable_dark_titlebar(m_hwnd);
    refresh_statuses();
    rebuild_right_pane();
    return true;
}

void ControlCenterWindow::reload_language() {
    if (!m_hwnd) return;
    const std::wstring wtitle = tr(L"Aul2Box Control Center Window Title");
    ::SetWindowTextW(m_hwnd, wtitle.c_str());
    refresh_statuses();
    rebuild_right_pane();
    ::InvalidateRect(m_hwnd, nullptr, FALSE);
}

bool ControlCenterWindow::post_reload_language() noexcept {
    if (!m_hwnd || !::IsWindow(m_hwnd)) return false;
    return ::PostMessageW(m_hwnd, WM_CTRL_RELOAD_LANG, 0, 0) != FALSE;
}

bool ControlCenterWindow::post_show(int plugin_index, HWND parent_hwnd) noexcept {
    if (!m_hwnd || !::IsWindow(m_hwnd)) return false;
    return ::PostMessageW(
        m_hwnd,
        WM_CTRL_SHOW,
        static_cast<WPARAM>(plugin_index),
        reinterpret_cast<LPARAM>(parent_hwnd)) != FALSE;
}

void ControlCenterWindow::destroy() {
    clear_dynamic_controls();
    if (m_hwnd) {
        if (::IsWindow(m_hwnd)) {
            ::DestroyWindow(m_hwnd);
        }
        m_hwnd = nullptr;
    }
    if (m_hinst) {
        ::UnregisterClassW(kCtrlClassName, m_hinst);
        m_hinst = nullptr;
    }
    if (m_font_title) { ::DeleteObject(m_font_title); m_font_title = nullptr; }
    if (m_font_bold)  { ::DeleteObject(m_font_bold);  m_font_bold  = nullptr; }
    if (m_font_reg)   { ::DeleteObject(m_font_reg);   m_font_reg   = nullptr; }
    if (m_font_small) { ::DeleteObject(m_font_small); m_font_small = nullptr; }
    if (m_br_bg)      { ::DeleteObject(m_br_bg);      m_br_bg      = nullptr; }
    if (m_br_card)    { ::DeleteObject(m_br_card);    m_br_card    = nullptr; }
    if (m_br_edit)    { ::DeleteObject(m_br_edit);    m_br_edit    = nullptr; }
}

void ControlCenterWindow::apply_dpi(UINT dpi) {
    m_dpi = std::clamp(dpi, 96u, 288u);
    const std::wstring face = detect_ui_font_face();
    auto mk = [&](int pt, int weight) -> HFONT {
        return ::CreateFontW(
            -MulDiv(pt, static_cast<int>(m_dpi), 72),
            0, 0, 0, weight, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, face.c_str());
    };
    if (m_font_title) ::DeleteObject(m_font_title);
    if (m_font_bold)  ::DeleteObject(m_font_bold);
    if (m_font_reg)   ::DeleteObject(m_font_reg);
    if (m_font_small) ::DeleteObject(m_font_small);
    m_font_title = mk(12, FW_BOLD);
    m_font_bold  = mk(9,  FW_SEMIBOLD);
    m_font_reg   = mk(9,  FW_NORMAL);
    m_font_small = mk(8,  FW_NORMAL);
}

void ControlCenterWindow::show(int plugin_index, HWND parent_hwnd) {
    if (!m_hwnd) return;
    if (plugin_index < aul2box_ctrl::kPluginOverview || plugin_index >= aul2box_ctrl::kPluginCount) {
        plugin_index = aul2box_ctrl::kPluginOverview;
    }

    if (!::IsWindowVisible(m_hwnd)) {
        RECT pr{};
        const bool has_parent = parent_hwnd && ::IsWindow(parent_hwnd) && !::IsIconic(parent_hwnd) &&
                                ::GetWindowRect(parent_hwnd, &pr);
        RECT wr{};
        if (::GetWindowRect(m_hwnd, &wr)) {
            const int ww = wr.right - wr.left;
            const int wh = wr.bottom - wr.top;
            int x = wr.left;
            int y = wr.top;
            POINT anchor{ wr.left + ww / 2, wr.top + wh / 2 };
            if (has_parent) {
                x = pr.left + ((pr.right - pr.left) - ww) / 2;
                y = pr.top  + ((pr.bottom - pr.top) - wh) / 2;
                anchor = { (pr.left + pr.right) / 2, (pr.top + pr.bottom) / 2 };
            }
            RECT work{ 0, 0, ::GetSystemMetrics(SM_CXSCREEN), ::GetSystemMetrics(SM_CYSCREEN) };
            HMONITOR mon = ::MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST);
            MONITORINFO mi{};
            mi.cbSize = sizeof(mi);
            if (mon && ::GetMonitorInfoW(mon, &mi)) {
                work = mi.rcWork;
            }
            if (x + ww > work.right)  x = work.right - ww;
            if (y + wh > work.bottom) y = work.bottom - wh;
            if (x < work.left) x = work.left;
            if (y < work.top)  y = work.top;
            ::SetWindowPos(m_hwnd, HWND_TOP, x, y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
        }
    }

    const std::wstring wtitle = tr(L"Aul2Box Control Center Window Title");
    ::SetWindowTextW(m_hwnd, wtitle.c_str());
    refresh_statuses();
    select_tab(plugin_index);
    ::ShowWindow(m_hwnd, SW_SHOWNORMAL);
    ::SetForegroundWindow(m_hwnd);
}

void ControlCenterWindow::hide() {
    if (m_hwnd) ::ShowWindow(m_hwnd, SW_HIDE);
}

bool ControlCenterWindow::is_visible() const noexcept {
    return m_hwnd && ::IsWindowVisible(m_hwnd) != FALSE;
}

void ControlCenterWindow::set_toast(const std::wstring& msg, bool is_error) {
    m_toast_text  = msg;
    m_toast_error = is_error;
    if (m_hwnd) ::InvalidateRect(m_hwnd, nullptr, FALSE);
}

void ControlCenterWindow::refresh_statuses() {
    for (int i = 0; i < aul2box_ctrl::kPluginCount; ++i) {
        auto& st = m_live[i];
        st.loaded  = aul2box_ctrl::is_plugin_loaded(i);
        st.enabled = live_setting(i, 0) && aul2box_ctrl::read_setting(i, 0) != 0;
        st.status.clear();
        if (st.loaded) {
            if (!live_setting(i, 0)) {
                st.status = tr(L"Status Settings Only");
            } else {
                st.status = st.enabled ? tr(L"Status Loaded Active") : tr(L"Status Loaded Disabled");
            }
        } else {
            st.status = tr(L"Status Not Loaded");
        }
    }
}

void ControlCenterWindow::clear_dynamic_controls() {
    for (auto& r : m_rows) {
        if (r.ctrl_main) ::DestroyWindow(r.ctrl_main);
        if (r.btn_minus) ::DestroyWindow(r.btn_minus);
        if (r.btn_plus)  ::DestroyWindow(r.btn_plus);
        if (r.lbl_unit)  ::DestroyWindow(r.lbl_unit);
    }
    m_rows.clear();
    for (HWND h : m_action_btns) {
        if (h) ::DestroyWindow(h);
    }
    m_action_btns.clear();
}

void ControlCenterWindow::select_tab(int tab_index) {
    m_selected = tab_index;
    rebuild_right_pane();
    if (m_hwnd) ::InvalidateRect(m_hwnd, nullptr, FALSE);
}

void ControlCenterWindow::rebuild_right_pane() {
    if (!m_hwnd) return;
    clear_dynamic_controls();

    RECT rc{};
    ::GetClientRect(m_hwnd, &rc);
    const int side_w = sx(214);
    const int rx     = side_w + sx(18);
    const int rw     = std::max(sx(400), static_cast<int>(rc.right) - rx - sx(18));
    const int foot_y = static_cast<int>(rc.bottom) - sx(46);

    auto mk_btn = [&](const std::wstring& text, int id, int x, int y, int w, int h) -> HWND {
        HWND b = ::CreateWindowExW(
            0, L"BUTTON", text.c_str(),
            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            x, y, w, h, m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), m_hinst, nullptr);
        ::SendMessageW(b, WM_SETFONT, reinterpret_cast<WPARAM>(m_font_reg), TRUE);
        m_action_btns.push_back(b);
        return b;
    };

    if (m_selected == aul2box_ctrl::kPluginOverview) {
        int bx = rx;
        const int by = sx(90);
        const int bh = sx(30);
        mk_btn(tr(L"Btn Evict All"),      kIdBtnEvictAll,      bx, by, sx(168), bh); bx += sx(176);
        mk_btn(tr(L"Btn Open QuickFX"),   kIdBtnLaunchQuickFx, bx, by, sx(122), bh); bx += sx(130);
        mk_btn(tr(L"Btn Refresh Status"), kIdBtnRefreshAll,    bx, by, sx(96),  bh); bx += sx(104);
        mk_btn(tr(L"Btn Open INI"),       kIdBtnOpenIni,       bx, by, sx(114), bh); bx += sx(122);
        mk_btn(tr(L"Btn Reset All"),      kIdBtnResetAll,      bx, by, sx(88),  bh);
        return;
    }

    if (m_selected < 0 || m_selected >= aul2box_ctrl::kPluginCount) return;
    const auto& pm = aul2box_ctrl::kAllPlugins[m_selected];

    int bx = rx;
    const int by = sx(122);
    const int bh = sx(30);
    if (pm.action0_key) {
        mk_btn(tr(pm.action0_key), kIdBtnAction0, bx, by, sx(158), bh);
        bx += sx(166);
    }
    if (pm.action1_key) {
        mk_btn(tr(pm.action1_key), kIdBtnAction1, bx, by, sx(146), bh);
        bx += sx(154);
    }
    mk_btn(tr(L"Btn Reset Plugin"), kIdBtnResetPlugin, bx, by, sx(134), bh);

    int y = sx(164);
    const int row_h = sx(62);
    for (int i = 0; i < pm.setting_count; ++i) {
        const auto& sp = pm.settings[i];
        const int cur  = aul2box_ctrl::read_setting(m_selected, i);
        SettingRow row{};
        row.setting_idx = i;
        row.row_rect    = { rx, y, rx + rw, y + row_h - sx(6) };

        const int ctrl_x  = rx + rw - sx(232);
        const int ctrl_y  = y + sx(14);
        const int base_id = kIdSettingBase + i * 4;

        if (sp.kind == aul2box_ctrl::SettingKind::Bool) {
            // Empty-text checkbox + crisp light STATIC label avoids Win32 theme black-on-dark text.
            HWND chk = ::CreateWindowExW(
                0, L"BUTTON", L"",
                WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
                ctrl_x + sx(114), ctrl_y + sx(4), sx(18), sx(20),
                m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(base_id)), m_hinst, nullptr);
            ::SendMessageW(chk, BM_SETCHECK, cur ? BST_CHECKED : BST_UNCHECKED, 0);
            const std::wstring lbl = cur ? tr(L"Toggle On") : tr(L"Toggle Off");
            HWND st_lbl = ::CreateWindowExW(
                0, L"STATIC", lbl.c_str(),
                WS_CHILD | WS_VISIBLE | SS_LEFT | SS_CENTERIMAGE,
                ctrl_x + sx(136), ctrl_y + sx(2), sx(90), sx(24),
                m_hwnd, nullptr, m_hinst, nullptr);
            ::SendMessageW(st_lbl, WM_SETFONT, reinterpret_cast<WPARAM>(m_font_reg), TRUE);
            row.ctrl_main = chk;
            row.lbl_unit  = st_lbl;
        } else if (sp.kind == aul2box_ctrl::SettingKind::Enum) {
            HWND cmb = ::CreateWindowExW(
                0, L"COMBOBOX", L"",
                WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
                ctrl_x + sx(14), ctrl_y, sx(208), sx(180),
                m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(base_id)), m_hinst, nullptr);
            ::SendMessageW(cmb, WM_SETFONT, reinterpret_cast<WPARAM>(m_font_reg), TRUE);
            const auto opts = split_pipe(tr(sp.enum_key));
            for (const auto& o : opts) {
                ::SendMessageW(cmb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(o.c_str()));
            }
            const int sel = std::clamp(cur, 0, std::max(0, static_cast<int>(opts.size()) - 1));
            ::SendMessageW(cmb, CB_SETCURSEL, static_cast<WPARAM>(sel), 0);
            row.ctrl_main = cmb;
        } else {
            HWND bmin = ::CreateWindowExW(
                0, L"BUTTON", L"-",
                WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                ctrl_x + sx(14), ctrl_y, sx(28), sx(26),
                m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(base_id + 1)), m_hinst, nullptr);
            ::SendMessageW(bmin, WM_SETFONT, reinterpret_cast<WPARAM>(m_font_bold), TRUE);

            wchar_t num_buf[32] = {};
            swprintf_s(num_buf, L"%d", cur);
            HWND ed = ::CreateWindowExW(
                WS_EX_CLIENTEDGE, L"EDIT", num_buf,
                WS_CHILD | WS_VISIBLE | ES_CENTER | ES_AUTOHSCROLL,
                ctrl_x + sx(46), ctrl_y, sx(74), sx(26),
                m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(base_id)), m_hinst, nullptr);
            ::SendMessageW(ed, WM_SETFONT, reinterpret_cast<WPARAM>(m_font_reg), TRUE);

            HWND bpls = ::CreateWindowExW(
                0, L"BUTTON", L"+",
                WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                ctrl_x + sx(124), ctrl_y, sx(28), sx(26),
                m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(base_id + 2)), m_hinst, nullptr);
            ::SendMessageW(bpls, WM_SETFONT, reinterpret_cast<WPARAM>(m_font_bold), TRUE);

            const std::wstring ustr = tr(sp.unit_key);
            HWND unit = ::CreateWindowExW(
                0, L"STATIC", ustr.c_str(),
                WS_CHILD | WS_VISIBLE | SS_LEFT | SS_CENTERIMAGE,
                ctrl_x + sx(158), ctrl_y, sx(66), sx(26),
                m_hwnd, nullptr, m_hinst, nullptr);
            ::SendMessageW(unit, WM_SETFONT, reinterpret_cast<WPARAM>(m_font_small), TRUE);

            row.ctrl_main = ed;
            row.btn_minus = bmin;
            row.btn_plus  = bpls;
            row.lbl_unit  = unit;
        }
        m_rows.push_back(row);
        y += row_h;
    }

    mk_btn(tr(L"Btn Open INI"),   kIdBtnOpenIni, rx + rw - sx(266), foot_y + sx(8), sx(122), sx(30));
    mk_btn(tr(L"Btn Save Apply"), kIdBtnSave,    rx + rw - sx(136), foot_y + sx(8), sx(136), sx(30));
}

void ControlCenterWindow::save_current_plugin_settings() {
    if (m_selected < 0 || m_selected >= aul2box_ctrl::kPluginCount) return;
    if (m_selected < 0 || m_selected >= aul2box_ctrl::kPluginCount) return;
    const auto& pm = aul2box_ctrl::kAllPlugins[m_selected];

    bool has_live_settings = false;
    for (const auto& r : m_rows) {
        has_live_settings |= live_setting(m_selected, r.setting_idx);
        const auto& sp = pm.settings[r.setting_idx];
        int val = sp.def_val;
        if (sp.kind == aul2box_ctrl::SettingKind::Bool) {
            val = (::SendMessageW(r.ctrl_main, BM_GETCHECK, 0, 0) == BST_CHECKED) ? 1 : 0;
        } else if (sp.kind == aul2box_ctrl::SettingKind::Enum) {
            val = static_cast<int>(::SendMessageW(r.ctrl_main, CB_GETCURSEL, 0, 0));
            if (val < 0) val = sp.def_val;
        } else {
            val = parse_edit_int(r.ctrl_main, sp.def_val, sp.min_val, sp.max_val);
            wchar_t norm[32] = {};
            swprintf_s(norm, L"%d", val);
            ::SetWindowTextW(r.ctrl_main, norm);
        }
        if (!aul2box_ctrl::write_setting(m_selected, r.setting_idx, val)) {
            set_toast(tr(L"Toast Write Failed"), true);
            return;
        }
    }

    const bool reloaded = aul2box_ctrl::call_plugin_control(m_selected, aul2box_ctrl::kCtrlReloadSettings);
    refresh_statuses();

    if (reloaded && has_live_settings) {
        set_toast(tr(L"Toast Saved Live") + L" " + pm.id);
    } else {
        set_toast(tr(L"Toast Saved File") + L" " + pm.id);
    }
}

void ControlCenterWindow::reset_current_plugin_settings() {
    if (m_selected < 0 || m_selected >= aul2box_ctrl::kPluginCount) return;
    const bool ok = aul2box_ctrl::reset_plugin_defaults(m_selected);
    aul2box_ctrl::call_plugin_control(m_selected, aul2box_ctrl::kCtrlReloadSettings, 0, nullptr, 0);
    refresh_statuses();
    rebuild_right_pane();
    if (!ok) {
        set_toast(tr(L"Toast Write Failed"), true);
        return;
    }
    set_toast(tr(L"Toast Reset Plugin") + L" " + aul2box_ctrl::kAllPlugins[m_selected].id);
}

void ControlCenterWindow::evict_all_plugins() {
    int count = 0;
    for (int i = 0; i < aul2box_ctrl::kPluginCount; ++i) {
        if (aul2box_ctrl::call_plugin_control(i, aul2box_ctrl::kCtrlEvictCache, 0, nullptr, 0)) {
            ++count;
        }
    }
    refresh_statuses();
    wchar_t num[32] = {};
    swprintf_s(num, L" (%d)", count);
    set_toast(tr(L"Toast Evicted All") + num);
}

void ControlCenterWindow::reset_all_plugins() {
    bool all_ok = true;
    for (int i = 0; i < aul2box_ctrl::kPluginCount; ++i) {
        if (!aul2box_ctrl::reset_plugin_defaults(i)) {
            all_ok = false;
        }
        aul2box_ctrl::call_plugin_control(i, aul2box_ctrl::kCtrlReloadSettings, 0, nullptr, 0);
    }
    refresh_statuses();
    rebuild_right_pane();
    if (!all_ok) {
        set_toast(tr(L"Toast Write Failed"), true);
        return;
    }
    set_toast(tr(L"Toast Reset All"));
}

int ControlCenterWindow::hit_test_sidebar(int x, int y) const noexcept {
    if (x < 0 || x > sx(214)) return -2;
    const int top_y = sx(66);
    const int item_h = sx(38);
    if (y < top_y) return -2;
    const int idx = (y - top_y) / item_h;
    if (idx == 0) return aul2box_ctrl::kPluginOverview;
    if (idx >= 1 && idx <= aul2box_ctrl::kPluginCount) return idx - 1;
    return -2;
}

int ControlCenterWindow::hit_test_overview_card(int x, int y) const noexcept {
    if (m_selected != aul2box_ctrl::kPluginOverview) return -1;
    POINT pt{ x, y };
    for (int i = 0; i < aul2box_ctrl::kPluginCount; ++i) {
        if (::PtInRect(&m_card_rects[i], pt)) return i;
    }
    return -1;
}

void ControlCenterWindow::paint(HDC hdc) {
    RECT rc{};
    ::GetClientRect(m_hwnd, &rc);
    if (rc.right <= 0 || rc.bottom <= 0) return;

    HDC mem = ::CreateCompatibleDC(hdc);
    if (!mem) return;
    HBITMAP bmp = ::CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
    if (!bmp) {
        ::DeleteDC(mem);
        return;
    }
    HGDIOBJ old_bmp  = ::SelectObject(mem, bmp);
    HGDIOBJ old_font = ::GetCurrentObject(mem, OBJ_FONT);

    ::FillRect(mem, &rc, m_br_bg);
    ::SetBkMode(mem, TRANSPARENT);

    paint_sidebar(mem, rc);
    paint_right_header_and_cards(mem, rc);
    paint_footer(mem, rc);

    ::BitBlt(hdc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
    ::SelectObject(mem, old_font);
    ::SelectObject(mem, old_bmp);
    ::DeleteObject(bmp);
    ::DeleteDC(mem);
}

void ControlCenterWindow::paint_sidebar(HDC hdc, const RECT& rc) {
    const int side_w = sx(214);
    RECT sbr = { 0, 0, side_w, rc.bottom };
    HBRUSH sb_br = ::CreateSolidBrush(kColSidebar);
    ::FillRect(hdc, &sbr, sb_br);
    ::DeleteObject(sb_br);

    HPEN div = ::CreatePen(PS_SOLID, 1, kColBorder);
    HGDIOBJ old_p = ::SelectObject(hdc, div);
    ::MoveToEx(hdc, side_w - 1, 0, nullptr);
    ::LineTo(hdc, side_w - 1, rc.bottom);
    ::SelectObject(hdc, old_p);
    ::DeleteObject(div);

    ::SelectObject(hdc, m_font_title);
    ::SetTextColor(hdc, kColText);
    RECT tr = { sx(16), sx(14), side_w - sx(10), sx(38) };
    const std::wstring brand = this->tr(L"Sidebar Brand");
    ::DrawTextW(hdc, brand.c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    ::SelectObject(hdc, m_font_small);
    ::SetTextColor(hdc, kColSubText);
    RECT sr = { sx(16), sx(38), side_w - sx(10), sx(56) };
    const std::wstring sub = this->tr(L"Sidebar Subtitle");
    ::DrawTextW(hdc, sub.c_str(), -1, &sr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    const int top_y  = sx(66);
    const int item_h = sx(38);

    auto draw_tab = [&](int slot, int tab_id, const std::wstring& label, bool has_dot, COLORREF dot_col) {
        RECT ir = { sx(8), top_y + slot * item_h + sx(2), side_w - sx(8), top_y + (slot + 1) * item_h - sx(2) };
        const bool is_sel = (m_selected == tab_id);
        const bool is_hov = (m_hover_tab == tab_id);
        if (is_sel) {
            draw_round_rect(hdc, ir, sx(6), kColSelBg, kColAccent);
        } else if (is_hov) {
            draw_round_rect(hdc, ir, sx(6), kColCardHover, kColCardHover);
        }
        int tx = ir.left + sx(12);
        if (has_dot) {
            draw_circle(hdc, ir.left + sx(14), (ir.top + ir.bottom) / 2, sx(4), dot_col);
            tx = ir.left + sx(26);
        }
        ::SelectObject(hdc, is_sel ? m_font_bold : m_font_reg);
        ::SetTextColor(hdc, is_sel ? kColText : RGB(203, 213, 225));
        RECT lr = { tx, ir.top, ir.right - sx(6), ir.bottom };
        ::DrawTextW(hdc, label.c_str(), -1, &lr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    };

    draw_tab(0, aul2box_ctrl::kPluginOverview, this->tr(L"Tab Overview"), false, 0);
    for (int i = 0; i < aul2box_ctrl::kPluginCount; ++i) {
        const auto& st = m_live[i];
        const COLORREF dot = !st.loaded ? kColGray : (st.enabled ? kColGreen : kColAmber);
        draw_tab(i + 1, i, this->tr(aul2box_ctrl::kAllPlugins[i].title_key), true, dot);
    }
}

void ControlCenterWindow::paint_right_header_and_cards(HDC hdc, const RECT& rc) {
    const int side_w = sx(214);
    const int rx     = side_w + sx(18);
    const int rw     = std::max(sx(400), static_cast<int>(rc.right) - rx - sx(18));

    if (m_selected == aul2box_ctrl::kPluginOverview) {
        int loaded_n = 0;
        for (int i = 0; i < aul2box_ctrl::kPluginCount; ++i) {
            if (m_live[i].loaded) ++loaded_n;
        }
        RECT hdr = { rx, sx(14), rx + rw, sx(78) };
        draw_round_rect(hdc, hdr, sx(8), kColCard, kColBorder);

        ::SelectObject(hdc, m_font_title);
        ::SetTextColor(hdc, kColText);
        RECT t1 = { hdr.left + sx(16), hdr.top + sx(10), hdr.right - sx(16), hdr.top + sx(34) };
        const std::wstring ov_title = tr(L"Overview Header");
        ::DrawTextW(hdc, ov_title.c_str(), -1, &t1, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        wchar_t counts[64] = {};
        swprintf_s(counts, L"%d/%d ", loaded_n, aul2box_ctrl::kPluginCount);
        const std::wstring stat = std::wstring(counts) + tr(L"Overview Summary Hint");
        ::SelectObject(hdc, m_font_small);
        ::SetTextColor(hdc, kColSubText);
        RECT t2 = { hdr.left + sx(16), hdr.top + sx(38), hdr.right - sx(16), hdr.bottom - sx(8) };
        ::DrawTextW(hdc, stat.c_str(), -1, &t2, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        const int col_gap = sx(12);
        const int row_gap = sx(10);
        const int cw = (rw - col_gap) / 2;
        const int ch = sx(80);
        const int top_y = sx(136);
        for (int i = 0; i < aul2box_ctrl::kPluginCount; ++i) {
            const int col = i % 2;
            const int row = i / 2;
            RECT cr = {
                rx + col * (cw + col_gap),
                top_y + row * (ch + row_gap),
                rx + col * (cw + col_gap) + cw,
                top_y + row * (ch + row_gap) + ch
            };
            m_card_rects[i] = cr;
            const bool hov = (m_hover_card == i);
            draw_round_rect(hdc, cr, sx(7), hov ? kColCardHover : kColCard, hov ? kColAccent : kColBorder);

            const auto& st = m_live[i];
            const COLORREF dot = !st.loaded ? kColGray : (st.enabled ? kColGreen : kColAmber);
            draw_circle(hdc, cr.left + sx(16), cr.top + sx(20), sx(5), dot);

            ::SelectObject(hdc, m_font_bold);
            ::SetTextColor(hdc, kColText);
            RECT r1 = { cr.left + sx(28), cr.top + sx(8), cr.right - sx(10), cr.top + sx(32) };
            const std::wstring pt = tr(aul2box_ctrl::kAllPlugins[i].title_key);
            ::DrawTextW(hdc, pt.c_str(), -1, &r1, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

            ::SelectObject(hdc, m_font_small);
            ::SetTextColor(hdc, st.loaded ? (st.enabled ? kColGreen : kColAmber) : kColGray);
            RECT r2 = { cr.left + sx(14), cr.top + sx(33), cr.right - sx(10), cr.top + sx(54) };
            ::DrawTextW(hdc, st.status.c_str(), -1, &r2, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

            ::SetTextColor(hdc, kColSubText);
            RECT r3 = { cr.left + sx(14), cr.top + sx(54), cr.right - sx(10), cr.bottom - sx(5) };
            const std::wstring ps = tr(aul2box_ctrl::kAllPlugins[i].subtitle_key);
            ::DrawTextW(hdc, ps.c_str(), -1, &r3, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }
        return;
    }

    if (m_selected < 0 || m_selected >= aul2box_ctrl::kPluginCount) return;
    const auto& pm = aul2box_ctrl::kAllPlugins[m_selected];
    const auto& st = m_live[m_selected];

    RECT hdr = { rx, sx(14), rx + rw, sx(110) };
    draw_round_rect(hdc, hdr, sx(8), kColCard, kColBorder);

    const COLORREF dot = !st.loaded ? kColGray : (st.enabled ? kColGreen : kColAmber);
    draw_circle(hdc, hdr.left + sx(18), hdr.top + sx(24), sx(5), dot);

    ::SelectObject(hdc, m_font_title);
    ::SetTextColor(hdc, kColText);
    RECT t1 = { hdr.left + sx(32), hdr.top + sx(10), hdr.right - sx(16), hdr.top + sx(38) };
    const std::wstring pt = tr(pm.title_key);
    ::DrawTextW(hdc, pt.c_str(), -1, &t1, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    ::SelectObject(hdc, m_font_small);
    ::SetTextColor(hdc, kColSubText);
    RECT t2 = { hdr.left + sx(16), hdr.top + sx(40), hdr.right - sx(16), hdr.top + sx(64) };
    const std::wstring ps = tr(pm.subtitle_key);
    ::DrawTextW(hdc, ps.c_str(), -1, &t2, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    ::SetTextColor(hdc, st.loaded ? (st.enabled ? kColGreen : kColAmber) : kColGray);
    RECT t3 = { hdr.left + sx(16), hdr.top + sx(66), hdr.right - sx(16), hdr.bottom - sx(8) };
    const std::wstring line = tr(L"Live Status Prefix") + L" " + st.status;
    ::DrawTextW(hdc, line.c_str(), -1, &t3, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    for (const auto& r : m_rows) {
        const auto& sp = pm.settings[r.setting_idx];
        draw_round_rect(hdc, r.row_rect, sx(6), kColCard, kColBorder);

        const int text_right = r.row_rect.right - sx(240);
        ::SelectObject(hdc, m_font_bold);
        const bool active = live_setting(m_selected, r.setting_idx);
        ::SetTextColor(hdc, active ? kColText : kColAmber);
        RECT lr = { r.row_rect.left + sx(14), r.row_rect.top + sx(6), text_right, r.row_rect.top + sx(30) };
        const std::wstring slbl = active ? tr(sp.label_key) : tr(L"Saved only") + L" " + tr(sp.label_key);
        ::DrawTextW(hdc, slbl.c_str(), -1, &lr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        ::SelectObject(hdc, m_font_small);
        ::SetTextColor(hdc, kColSubText);
        std::wstring desc = tr(sp.desc_key);
        if (sp.kind == aul2box_ctrl::SettingKind::Int) {
            wchar_t rng[64] = {};
            swprintf_s(rng, L"  [%d ~ %d]", sp.min_val, sp.max_val);
            desc += rng;
        }
        RECT dr = { r.row_rect.left + sx(14), r.row_rect.top + sx(30), text_right, r.row_rect.bottom - sx(6) };
        ::DrawTextW(hdc, desc.c_str(), -1, &dr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
}

void ControlCenterWindow::paint_footer(HDC hdc, const RECT& rc) {
    const int side_w = sx(214);
    const int foot_y = static_cast<int>(rc.bottom) - sx(46);

    HPEN div = ::CreatePen(PS_SOLID, 1, kColBorder);
    HGDIOBJ old_p = ::SelectObject(hdc, div);
    ::MoveToEx(hdc, side_w, foot_y, nullptr);
    ::LineTo(hdc, rc.right, foot_y);
    ::SelectObject(hdc, old_p);
    ::DeleteObject(div);

    ::SelectObject(hdc, m_font_small);
    ::SetTextColor(hdc, m_toast_text.empty() ? kColSubText : (m_toast_error ? kColRed : kColGreen));
    RECT tr_rc = { side_w + sx(18), foot_y + sx(6), static_cast<int>(rc.right) - sx(290), static_cast<int>(rc.bottom) - sx(6) };
    const std::wstring msg = m_toast_text.empty() ? tr(L"Footer Hint") : m_toast_text;
    ::DrawTextW(hdc, msg.c_str(), -1, &tr_rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
}

LRESULT CALLBACK ControlCenterWindow::wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    ControlCenterWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = static_cast<ControlCenterWindow*>(cs->lpCreateParams);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->m_hwnd = hwnd;
    } else {
        self = reinterpret_cast<ControlCenterWindow*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) return self->handle_message(msg, wp, lp);
    return ::DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT ControlCenterWindow::handle_message(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CTRL_SHOW:
        show(static_cast<int>(wp), reinterpret_cast<HWND>(lp));
        return 0;

    case WM_CTRL_RELOAD_LANG:
        reload_language();
        return 0;

    case WM_DPICHANGED: {
        const UINT new_dpi = HIWORD(wp);
        apply_dpi(new_dpi);
        if (auto* pr = reinterpret_cast<const RECT*>(lp)) {
            ::SetWindowPos(m_hwnd, nullptr, pr->left, pr->top, pr->right - pr->left, pr->bottom - pr->top,
                           SWP_NOZORDER | SWP_NOACTIVATE);
        }
        rebuild_right_pane();
        ::InvalidateRect(m_hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_CLOSE:
        hide();
        return 0;

    case WM_NCDESTROY:
        ::SetWindowLongPtrW(m_hwnd, GWLP_USERDATA, 0);
        m_hwnd = nullptr;
        m_tracking_mouse = false;
        return 0;

    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) {
            hide();
            return 0;
        }
        break;

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC hdc = ::BeginPaint(m_hwnd, &ps);
        paint(hdc);
        ::EndPaint(m_hwnd, &ps);
        return 0;
    }

    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
        HDC hdc = reinterpret_cast<HDC>(wp);
        ::SetTextColor(hdc, kColText);
        ::SetBkColor(hdc, kColCard);
        return reinterpret_cast<LRESULT>(m_br_card);
    }

    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
        HDC hdc = reinterpret_cast<HDC>(wp);
        ::SetTextColor(hdc, kColText);
        ::SetBkColor(hdc, kColEditBg);
        return reinterpret_cast<LRESULT>(m_br_edit);
    }

    case WM_MOUSEMOVE: {
        const int x = static_cast<short>(LOWORD(lp));
        const int y = static_cast<short>(HIWORD(lp));
        const int ht = hit_test_sidebar(x, y);
        const int hc = hit_test_overview_card(x, y);
        if (ht != m_hover_tab || hc != m_hover_card) {
            m_hover_tab  = ht;
            m_hover_card = hc;
            ::InvalidateRect(m_hwnd, nullptr, FALSE);
        }
        if (!m_tracking_mouse) {
            TRACKMOUSEEVENT tme{};
            tme.cbSize    = sizeof(tme);
            tme.dwFlags   = TME_LEAVE;
            tme.hwndTrack = m_hwnd;
            ::TrackMouseEvent(&tme);
            m_tracking_mouse = true;
        }
        return 0;
    }

    case WM_MOUSELEAVE:
        m_tracking_mouse = false;
        if (m_hover_tab != -2 || m_hover_card != -1) {
            m_hover_tab  = -2;
            m_hover_card = -1;
            ::InvalidateRect(m_hwnd, nullptr, FALSE);
        }
        return 0;

    case WM_LBUTTONDOWN: {
        const int x = static_cast<short>(LOWORD(lp));
        const int y = static_cast<short>(HIWORD(lp));
        const int ht = hit_test_sidebar(x, y);
        if (ht != -2) {
            refresh_statuses();
            select_tab(ht);
            return 0;
        }
        const int hc = hit_test_overview_card(x, y);
        if (hc >= 0 && hc < aul2box_ctrl::kPluginCount) {
            refresh_statuses();
            select_tab(hc);
            return 0;
        }
        return 0;
    }

    case WM_COMMAND: {
        const int id   = LOWORD(wp);
        const int code = HIWORD(wp);

        if (id == kIdBtnSave && code == BN_CLICKED) {
            save_current_plugin_settings();
            return 0;
        }
        if (id == kIdBtnResetPlugin && code == BN_CLICKED) {
            reset_current_plugin_settings();
            return 0;
        }
        if (id == kIdBtnOpenIni && code == BN_CLICKED) {
            const std::wstring ini = aul2box_ctrl::get_settings_ini_path();
            std::error_code ec;
            if (!std::filesystem::exists(ini, ec)) {
                const int target_idx = (m_selected >= 0 && m_selected < aul2box_ctrl::kPluginCount)
                    ? m_selected : aul2box_ctrl::kPluginQuickFX;
                const auto& pm = aul2box_ctrl::kAllPlugins[target_idx];
                for (int i = 0; i < pm.setting_count; ++i) {
                    aul2box_ctrl::write_int(pm.id, pm.settings[i].key, aul2box_ctrl::read_setting(target_idx, i));
                }
            }
            const auto rc_open = reinterpret_cast<INT_PTR>(
                ::ShellExecuteW(m_hwnd, L"open", ini.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
            set_toast(rc_open > 32 ? tr(L"Toast Opened INI") : tr(L"Toast Action Failed"), rc_open <= 32);
            return 0;
        }
        if (id == kIdBtnEvictAll && code == BN_CLICKED) {
            evict_all_plugins();
            return 0;
        }
        if (id == kIdBtnRefreshAll && code == BN_CLICKED) {
            refresh_statuses();
            set_toast(tr(L"Toast Refreshed All"));
            return 0;
        }
        if (id == kIdBtnResetAll && code == BN_CLICKED) {
            reset_all_plugins();
            return 0;
        }
        if (id == kIdBtnLaunchQuickFx && code == BN_CLICKED) {
            aul2box_ctrl::call_plugin_control(aul2box_ctrl::kPluginQuickFX, aul2box_ctrl::kCtrlOpenUI, 0, nullptr, 0);
            return 0;
        }
        if ((id == kIdBtnAction0 || id == kIdBtnAction1) && code == BN_CLICKED) {
            if (m_selected >= 0 && m_selected < aul2box_ctrl::kPluginCount) {
                wchar_t resp[256] = {};
                const int cmd = (id == kIdBtnAction0) ? aul2box_ctrl::kCtrlOpenUI : aul2box_ctrl::kCtrlEvictCache;
                const bool ok = aul2box_ctrl::call_plugin_control(m_selected, cmd, 0, resp, static_cast<int>(std::size(resp)));
                refresh_statuses();
                if (ok) {
                    set_toast(resp[0] ? std::wstring(resp) : tr(L"Toast Action Done"));
                } else {
                    set_toast(tr(L"Toast Action Failed"), true);
                }
            }
            return 0;
        }

        if (id >= kIdSettingBase && m_selected >= 0 && m_selected < aul2box_ctrl::kPluginCount) {
            const int rel     = id - kIdSettingBase;
            const int row_idx = rel / 4;
            const int sub     = rel % 4;
            if (row_idx >= 0 && row_idx < static_cast<int>(m_rows.size())) {
                const auto& r  = m_rows[static_cast<size_t>(row_idx)];
                const auto& sp = aul2box_ctrl::kAllPlugins[m_selected].settings[r.setting_idx];
                if (sub == 0 && sp.kind == aul2box_ctrl::SettingKind::Bool && code == BN_CLICKED) {
                    const bool on = (::SendMessageW(r.ctrl_main, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    const std::wstring lbl = on ? tr(L"Toggle On") : tr(L"Toggle Off");
                    if (r.lbl_unit) ::SetWindowTextW(r.lbl_unit, lbl.c_str());
                    return 0;
                }
                if ((sub == 1 || sub == 2) && sp.kind == aul2box_ctrl::SettingKind::Int && code == BN_CLICKED) {
                    int v = parse_edit_int(r.ctrl_main, sp.def_val, sp.min_val, sp.max_val);
                    v += (sub == 1) ? -sp.step : sp.step;
                    v = std::clamp(v, sp.min_val, sp.max_val);
                    wchar_t out[32] = {};
                    swprintf_s(out, L"%d", v);
                    ::SetWindowTextW(r.ctrl_main, out);
                    return 0;
                }
            }
        }
        break;
    }

    default:
        break;
    }
    return ::DefWindowProcW(m_hwnd, msg, wp, lp);
}

} // namespace qfx
