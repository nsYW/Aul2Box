#include "popup_ui.hpp"
#include "host_actions.hpp"
#include "indexer.hpp"
#include "pinyin_fuzzy.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>

namespace qfx {

namespace {

constexpr wchar_t  kPopupClassName[]  = L"Aul2Box_QuickFX_PopupWindow";
constexpr wchar_t  kDialogClassName[] = L"Aul2Box_QuickFX_SaveDialog";
constexpr int      kEditControlId     = 1001;
constexpr UINT_PTR kSavePromptTimerId = 0x5146;

// Dark Slate Palette (AE FX Console inspired)
constexpr COLORREF kColBg           = RGB(0x18, 0x1B, 0x22);
constexpr COLORREF kColTitleBg      = RGB(0x13, 0x16, 0x1E);
constexpr COLORREF kColCloseHover   = RGB(0xC9, 0x3C, 0x47);
constexpr COLORREF kColBorder       = RGB(0x34, 0x3C, 0x4E);
constexpr COLORREF kColInputBg      = RGB(0x25, 0x2A, 0x36);
constexpr COLORREF kColInputFocus   = RGB(0x3B, 0x82, 0xF6);
constexpr COLORREF kColSelRow       = RGB(0x2D, 0x4A, 0x77);
constexpr COLORREF kColHoverRow     = RGB(0x1F, 0x25, 0x30);
constexpr COLORREF kColFolderBg     = RGB(0x1D, 0x22, 0x2D);
constexpr COLORREF kColFolderHover  = RGB(0x23, 0x2A, 0x38);
constexpr COLORREF kColFolderSel    = RGB(0x28, 0x40, 0x66);
constexpr COLORREF kColAccentBar    = RGB(0x60, 0xA5, 0xFA);
constexpr COLORREF kColTextPrimary  = RGB(0xE8, 0xED, 0xF5);
constexpr COLORREF kColTextSub      = RGB(0x94, 0xA3, 0xB8);
constexpr COLORREF kColTextMuted    = RGB(0x64, 0x74, 0x8B);
constexpr COLORREF kColStatusBg     = RGB(0x13, 0x16, 0x1C);
constexpr COLORREF kColDivider      = RGB(0x26, 0x2C, 0x3A);
constexpr COLORREF kColChipBg       = RGB(0x20, 0x25, 0x31);
constexpr COLORREF kColChipActiveBg = RGB(0x27, 0x43, 0x6B);
constexpr COLORREF kColChipActiveBd = RGB(0x4F, 0x85, 0xD6);
constexpr COLORREF kColScrollThumb  = RGB(0x47, 0x55, 0x69);

struct BadgeStyle {
    COLORREF bg;
    COLORREF fg;
};

BadgeStyle badge_style_for(ItemKind kind) noexcept {
    switch (kind) {
        case ItemKind::FilterEffect: return { RGB(0x1E, 0x3A, 0x5F), RGB(0x7D, 0xBD, 0xFF) };
        case ItemKind::CustomObject: return { RGB(0x1B, 0x3D, 0x34), RGB(0x4A, 0xDE, 0x9F) };
        case ItemKind::PresetObject: return { RGB(0x3E, 0x26, 0x56), RGB(0xC9, 0x96, 0xFF) };
        case ItemKind::NativePlugin: return { RGB(0x48, 0x32, 0x17), RGB(0xFB, 0xBF, 0x24) };
        case ItemKind::Camera:       return { RGB(0x43, 0x23, 0x3B), RGB(0xF4, 0x72, 0xB6) };
        case ItemKind::ChangedItem:  return { RGB(69,39,34), RGB(255,179,122) };
        case ItemKind::Shortcut:     return { RGB(23,55,63), RGB(105,231,228) };
        case ItemKind::Scene:        return { RGB(0x1B, 0x38, 0x46), RGB(0x38, 0xBD, 0xF8) };
    }
    return { RGB(0x1E, 0x3A, 0x5F), RGB(0x7D, 0xBD, 0xFF) };
}

// Track live popup/dock instances so we only unregister window classes when the last instance shuts down.
std::atomic<int> g_qfx_window_instances{ 0 };

struct ChipDef {
    FilterMode     mode;
    const wchar_t* lang_key;
    const wchar_t* fallback;
};

constexpr ChipDef kChips[5] = {
    { FilterMode::All,     L"ChipAll",     L"\u5168\u90E8" },     // 全部
    { FilterMode::Effects, L"ChipEffects", L"\u6548\u679C" },     // 效果
    { FilterMode::Objects, L"ChipObjects", L"@\u7269\u4EF6" },    // @物件
    { FilterMode::Presets, L"ChipPresets", L"#\u9884\u8BBE" },    // #预设
    { FilterMode::Plugins, L"ChipPlugins", L"!\u63D2\u4EF6" },    // !插件
};

void try_enable_win11_rounded_corners(HWND hwnd) noexcept {
    // Dynamically probe dwmapi.dll (zero hard IAT dependency)
    HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
    if (!dwm) return;
    using DwmSetWindowAttributeFn = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
    auto fn = reinterpret_cast<DwmSetWindowAttributeFn>(
        GetProcAddress(dwm, "DwmSetWindowAttribute"));
    if (fn) {
        constexpr DWORD kDwmwaWindowCornerPreference = 33;
        constexpr DWORD kDwmwcpRound                 = 2;
        fn(hwnd, kDwmwaWindowCornerPreference, &kDwmwcpRound, sizeof(kDwmwcpRound));

        constexpr DWORD kDwmwaUseImmersiveDarkMode = 20;
        const BOOL dark = TRUE;
        fn(hwnd, kDwmwaUseImmersiveDarkMode, &dark, sizeof(dark));
    }
    FreeLibrary(dwm);
}

UINT query_window_dpi(HWND hwnd) noexcept {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32) {
        using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
        auto fn = reinterpret_cast<GetDpiForWindowFn>(GetProcAddress(user32, "GetDpiForWindow"));
        if (fn && hwnd) {
            const UINT d = fn(hwnd);
            if (d >= 72 && d <= 480) return d;
        }
    }
    HDC hdc = GetDC(hwnd);
    UINT dpi = 96;
    if (hdc) {
        const int logy = GetDeviceCaps(hdc, LOGPIXELSY);
        if (logy >= 72 && logy <= 480) dpi = static_cast<UINT>(logy);
        ReleaseDC(hwnd, hdc);
    }
    return dpi;
}

void fill_rounded_rect(HDC hdc, const RECT& r, int radius, COLORREF fill, COLORREF border, bool draw_border) {
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, 1, draw_border ? border : fill);
    HGDIOBJ old_br = SelectObject(hdc, br);
    HGDIOBJ old_pen = SelectObject(hdc, pen);
    RoundRect(hdc, r.left, r.top, r.right, r.bottom, radius, radius);
    SelectObject(hdc, old_pen);
    SelectObject(hdc, old_br);
    DeleteObject(pen);
    DeleteObject(br);
}

void fill_solid_rect(HDC hdc, const RECT& r, COLORREF color) {
    HBRUSH br = CreateSolidBrush(color);
    FillRect(hdc, &r, br);
    DeleteObject(br);
}

// ---------------------------------------------------------------------------
// Minimal dark-mode modal prompt dialog for saving .object presets
// ---------------------------------------------------------------------------
struct SaveDialogState {
    HWND         hwnd          = nullptr;
    HWND         edit_hwnd     = nullptr;
    WNDPROC      orig_edit     = nullptr;
    HFONT        font_title    = nullptr;
    HFONT        font_input    = nullptr;
    HFONT        font_btn      = nullptr;
    HBRUSH       brush_input   = nullptr;
    std::wstring result_name;
    std::wstring txt_title;
    std::wstring txt_subtitle;
    std::wstring txt_ok;
    std::wstring txt_cancel;
    bool         accepted      = false;
    bool         done          = false;
    bool         tracking      = false;
    float        dpi_scale     = 1.0f;
    RECT         ok_rect       = {};
    RECT         cancel_rect   = {};
    int          hover_btn     = 0; // 1=OK, 2=Cancel
};

LRESULT CALLBACK save_dlg_edit_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<SaveDialogState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (st && msg == WM_KEYDOWN) {
        if (wp == VK_RETURN) {
            wchar_t buf[256] = {};
            GetWindowTextW(hwnd, buf, 255);
            st->result_name = buf;
            st->accepted = true;
            st->done = true;
            return 0;
        }
        if (wp == VK_ESCAPE) {
            st->accepted = false;
            st->done = true;
            return 0;
        }
    }
    if (st && msg == WM_CHAR && (wp == VK_RETURN || wp == VK_ESCAPE)) {
        return 0;
    }
    return st && st->orig_edit
        ? CallWindowProcW(st->orig_edit, hwnd, msg, wp, lp)
        : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT CALLBACK save_dlg_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<SaveDialogState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_NCCREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return TRUE;
        }
        case WM_CTLCOLOREDIT: {
            if (st) {
                HDC hdc = reinterpret_cast<HDC>(wp);
                SetTextColor(hdc, kColTextPrimary);
                SetBkColor(hdc, kColInputBg);
                return reinterpret_cast<LRESULT>(st->brush_input);
            }
            break;
        }
        case WM_PAINT: {
            if (!st) break;
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc{};
            GetClientRect(hwnd, &rc);

            fill_solid_rect(hdc, rc, kColBg);
            // Outer border
            HPEN pen = CreatePen(PS_SOLID, 1, kColBorder);
            HGDIOBJ old_p = SelectObject(hdc, pen);
            HGDIOBJ old_b = SelectObject(hdc, GetStockObject(NULL_BRUSH));
            Rectangle(hdc, rc.left, rc.top, rc.right, rc.bottom);
            SelectObject(hdc, old_b);
            SelectObject(hdc, old_p);
            DeleteObject(pen);

            auto spx = [&](int v) { return static_cast<int>(std::lround(v * st->dpi_scale)); };
            SetBkMode(hdc, TRANSPARENT);
            HGDIOBJ old_font = GetCurrentObject(hdc, OBJ_FONT);

            // Title
            SelectObject(hdc, st->font_title);
            SetTextColor(hdc, kColTextPrimary);
            RECT tr{ spx(16), spx(14), rc.right - spx(16), spx(38) };
            DrawTextW(hdc, st->txt_title.c_str(), -1, &tr,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

            // Subtitle
            SelectObject(hdc, st->font_btn);
            SetTextColor(hdc, kColTextSub);
            RECT sr{ spx(16), spx(38), rc.right - spx(16), spx(56) };
            DrawTextW(hdc, st->txt_subtitle.c_str(), -1, &sr,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

            // Input box frame
            RECT ir{ spx(16), spx(64), rc.right - spx(16), spx(96) };
            fill_rounded_rect(hdc, ir, spx(6), kColInputBg, kColInputFocus, true);

            // Buttons
            fill_rounded_rect(hdc, st->ok_rect, spx(6),
                st->hover_btn == 1 ? RGB(0x3B, 0x67, 0xA8) : kColSelRow, kColAccentBar, true);
            fill_rounded_rect(hdc, st->cancel_rect, spx(6),
                st->hover_btn == 2 ? kColHoverRow : kColChipBg, kColBorder, true);

            SelectObject(hdc, st->font_btn);
            SetTextColor(hdc, kColTextPrimary);
            DrawTextW(hdc, st->txt_ok.c_str(), -1, &st->ok_rect, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            SetTextColor(hdc, kColTextSub);
            DrawTextW(hdc, st->txt_cancel.c_str(), -1, &st->cancel_rect, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

            SelectObject(hdc, old_font);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (!st) break;
            POINT pt{ static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp)) };
            int nh = 0;
            if (PtInRect(&st->ok_rect, pt)) nh = 1;
            else if (PtInRect(&st->cancel_rect, pt)) nh = 2;
            if (nh != st->hover_btn) {
                st->hover_btn = nh;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            if (!st->tracking) {
                TRACKMOUSEEVENT tme{};
                tme.cbSize    = sizeof(tme);
                tme.dwFlags   = TME_LEAVE;
                tme.hwndTrack = hwnd;
                TrackMouseEvent(&tme);
                st->tracking = true;
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            if (st) {
                st->tracking = false;
                if (st->hover_btn != 0) {
                    st->hover_btn = 0;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return 0;
        case WM_LBUTTONDOWN: {
            if (!st) break;
            POINT pt{ static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp)) };
            if (PtInRect(&st->ok_rect, pt)) {
                wchar_t buf[256] = {};
                GetWindowTextW(st->edit_hwnd, buf, 255);
                st->result_name = buf;
                st->accepted = true;
                st->done = true;
                return 0;
            }
            if (PtInRect(&st->cancel_rect, pt)) {
                st->accepted = false;
                st->done = true;
                return 0;
            }
            break;
        }
        case WM_CLOSE:
            if (st) {
                st->accepted = false;
                st->done = true;
            }
            return 0;
        case WM_DESTROY:
            if (st) {
                st->done = true;
                st->hwnd = nullptr;
            }
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

QuickFxPopup::~QuickFxPopup() {
    shutdown();
}

int QuickFxPopup::px(int dip) const noexcept {
    return static_cast<int>(std::lround(static_cast<double>(dip) * dpi_scale_));
}

bool QuickFxPopup::initialize(
    HINSTANCE hinst,
    HWND host_hwnd,
    CatalogIndex* catalog,
    ApplyCallback on_apply,
    RefreshCallback on_refresh,
    CONFIG_HANDLE* config)
{
    return create_common(hinst, host_hwnd, catalog, std::move(on_apply), std::move(on_refresh), config, false);
}

bool QuickFxPopup::initialize_docked(
    HINSTANCE hinst,
    HWND host_hwnd,
    CatalogIndex* catalog,
    ApplyCallback on_apply,
    RefreshCallback on_refresh,
    CONFIG_HANDLE* config)
{
    return create_common(hinst, host_hwnd, catalog, std::move(on_apply), std::move(on_refresh), config, true);
}

bool QuickFxPopup::create_common(
    HINSTANCE hinst,
    HWND host_hwnd,
    CatalogIndex* catalog,
    ApplyCallback on_apply,
    RefreshCallback on_refresh,
    CONFIG_HANDLE* config,
    bool docked)
{
    if (hwnd_) return true;
    hinst_      = hinst;
    host_hwnd_  = host_hwnd;
    catalog_    = catalog;
    on_apply_   = std::move(on_apply);
    on_refresh_ = std::move(on_refresh);
    config_     = config;
    docked_     = docked;

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc   = &QuickFxPopup::wnd_proc_static;
    wc.hInstance     = hinst_;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kPopupClassName;
    RegisterClassExW(&wc);

    WNDCLASSEXW dwc{};
    dwc.cbSize        = sizeof(dwc);
    dwc.style         = CS_HREDRAW | CS_VREDRAW;
    dwc.lpfnWndProc   = &save_dlg_wnd_proc;
    dwc.hInstance     = hinst_;
    dwc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    dwc.lpszClassName = kDialogClassName;
    RegisterClassExW(&dwc);

    brush_edit_bg_ = CreateSolidBrush(kColInputBg);

    if (docked_) {
        hwnd_ = CreateWindowExW(
            0,
            kPopupClassName,
            L"Aul2Box QuickFX",
            WS_POPUP | WS_CLIPCHILDREN,
            CW_USEDEFAULT, CW_USEDEFAULT, 360, 460,
            nullptr,
            nullptr,
            hinst_,
            this);
    } else {
        hwnd_ = CreateWindowExW(
            WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
            kPopupClassName,
            L"Aul2Box QuickFX",
            WS_POPUP | WS_CLIPCHILDREN,
            0, 0, 580, 476,
            host_hwnd_,
            nullptr,
            hinst_,
            this);
    }

    if (!hwnd_) {
        if (brush_edit_bg_) { DeleteObject(brush_edit_bg_); brush_edit_bg_ = nullptr; }
        return false;
    }

    g_qfx_window_instances.fetch_add(1, std::memory_order_relaxed);
    registered_instance_ = true;
    if (!docked_) {
        try_enable_win11_rounded_corners(hwnd_);
    }

    edit_hwnd_ = CreateWindowExW(
        0,
        L"EDIT",
        L"",
        WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | ES_LEFT,
        0, 0, 100, 24,
        hwnd_,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kEditControlId)),
        hinst_,
        nullptr);

    if (edit_hwnd_) {
        SetWindowLongPtrW(edit_hwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        orig_edit_proc_ = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrW(edit_hwnd_, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&QuickFxPopup::edit_proc_static)));
    }

    update_dpi_metrics();
    recreate_fonts();
    layout_children();
    if (docked_) {
        recompute_results();
    }
    return true;
}

void QuickFxPopup::shutdown() {
    if (edit_hwnd_ && orig_edit_proc_) {
        if (IsWindow(edit_hwnd_)) {
            SetWindowLongPtrW(edit_hwnd_, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(orig_edit_proc_));
        }
        orig_edit_proc_ = nullptr;
    }
    if (hwnd_) {
        if (IsWindow(hwnd_)) {
            DestroyWindow(hwnd_);
        }
        hwnd_ = nullptr;
        edit_hwnd_ = nullptr;
    }
    if (font_search_) { DeleteObject(font_search_); font_search_ = nullptr; }
    if (font_title_)  { DeleteObject(font_title_);  font_title_  = nullptr; }
    if (font_sub_)    { DeleteObject(font_sub_);    font_sub_    = nullptr; }
    if (font_badge_)  { DeleteObject(font_badge_);  font_badge_  = nullptr; }
    if (brush_edit_bg_) { DeleteObject(brush_edit_bg_); brush_edit_bg_ = nullptr; }

    if (registered_instance_) {
        registered_instance_ = false;
        const int rem = g_qfx_window_instances.fetch_sub(1, std::memory_order_relaxed) - 1;
        if (rem <= 0 && hinst_) {
            UnregisterClassW(kPopupClassName, hinst_);
            UnregisterClassW(kDialogClassName, hinst_);
        }
    }
}

bool QuickFxPopup::post_reload_language() noexcept {
    if (!hwnd_ || !IsWindow(hwnd_)) return false;
    return PostMessageW(hwnd_, WM_QFX_RELOAD_LANG, 0, 0) != FALSE;
}

std::wstring QuickFxPopup::tr(const wchar_t* key, const wchar_t* fallback) const {
    if (config_ && config_->get_language_text && key && key[0]) {
        LPCWSTR txt = config_->get_language_text(config_, L"Aul2Box.QuickFX", key);
        if (txt && txt[0] && wcscmp(txt, key) != 0) {
            return std::wstring(txt);
        }
    }
    return fallback ? std::wstring(fallback) : std::wstring();
}

std::wstring QuickFxPopup::localized_badge(ItemKind kind) const {
    switch (kind) {
        case ItemKind::FilterEffect: return tr(L"BadgeEffect", item_kind_badge(kind));
        case ItemKind::CustomObject: return tr(L"BadgeObject", item_kind_badge(kind));
        case ItemKind::PresetObject: return tr(L"BadgePreset", item_kind_badge(kind));
        case ItemKind::NativePlugin: return tr(L"BadgePlugin", item_kind_badge(kind));
        case ItemKind::Camera:       return tr(L"BadgeCamera", item_kind_badge(kind));
        case ItemKind::ChangedItem:  return tr(L"BadgeReset", item_kind_badge(kind));
        case ItemKind::Shortcut:     return tr(L"BadgeCommand", item_kind_badge(kind));
        case ItemKind::Scene:        return tr(L"BadgeScene",  item_kind_badge(kind));
    }
    return tr(L"BadgeEffect", item_kind_badge(kind));
}

std::wstring QuickFxPopup::localized_chip_label(int index) const {
    if (index < 0 || index >= 5) return {};
    return tr(kChips[index].lang_key, kChips[index].fallback);
}

std::wstring QuickFxPopup::localized_folder_title(const DisplayRow& row) const {
    if (row.folder_key == L"F:PLUGIN")      return tr(L"FolderPlugin",     row.folder_title.c_str());
    if (row.folder_key == L"F:PRESET")      return tr(L"FolderPreset",     row.folder_title.c_str());
    if (row.folder_key == L"F:CAMERA")      return tr(L"FolderCamera",     row.folder_title.c_str());
    if (row.folder_key == L"F:SCENE")       return tr(L"FolderScene",      row.folder_title.c_str());
    if (row.folder_key == L"F:OBJ:BUILTIN") return tr(L"FolderObjBuiltin", row.folder_title.c_str());
    if (row.folder_key == L"F:OBJ:CUSTOM")  return tr(L"FolderObjCustom",  row.folder_title.c_str());
    if (row.folder_key == L"F:FX:BUILTIN")  return tr(L"FolderFxBuiltin",  row.folder_title.c_str());
    if (row.folder_key == L"F:FX:OTHER")    return tr(L"FolderFxOther",    row.folder_title.c_str());
    return row.folder_title;
}

void QuickFxPopup::update_dpi_metrics() {
    const UINT dpi = query_window_dpi(hwnd_ ? hwnd_ : host_hwnd_);
    dpi_scale_ = static_cast<float>(dpi) / 96.0f;
    if (dpi_scale_ < 0.75f) dpi_scale_ = 1.0f;
    if (dpi_scale_ > 3.5f)  dpi_scale_ = 3.5f;

    if (docked_ && hwnd_) {
        RECT rc{};
        GetClientRect(hwnd_, &rc);
        win_w_ = std::max(px(220), static_cast<int>(rc.right - rc.left));
        win_h_ = std::max(px(200), static_cast<int>(rc.bottom - rc.top));
        title_bar_h_ = 0;
    } else {
        win_w_       = px(580);
        win_h_       = px(476);
        title_bar_h_ = px(30);
    }
    search_bar_h_ = px(48);
    chip_bar_h_   = px(30);
    status_bar_h_ = px(30);
    row_h_        = px(36);
}

void QuickFxPopup::recreate_fonts() {
    auto make_font = [&](int dip_height, int weight) -> HFONT {
        return CreateFontW(
            -px(dip_height), 0, 0, 0, weight, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS,
            L"Microsoft YaHei UI");
    };

    if (font_search_) DeleteObject(font_search_);
    if (font_title_)  DeleteObject(font_title_);
    if (font_sub_)    DeleteObject(font_sub_);
    if (font_badge_)  DeleteObject(font_badge_);

    font_search_ = make_font(15, FW_NORMAL);
    font_title_  = make_font(13, FW_SEMIBOLD);
    font_sub_    = make_font(11, FW_NORMAL);
    font_badge_  = make_font(11, FW_BOLD);

    if (edit_hwnd_ && font_search_) {
        SendMessageW(edit_hwnd_, WM_SETFONT, reinterpret_cast<WPARAM>(font_search_), TRUE);
    }
}

void QuickFxPopup::layout_chips() {
    const int pad      = px(10);
    const int chip_top = search_box_rect_.bottom + px(6);
    const int chip_h   = px(22);
    const int gap      = px(5);
    const int avail_w  = std::max(px(160), win_w_ - pad * 2);

    int widths[5] = {};
    int total_w = 0;
    HDC hdc = hwnd_ ? GetDC(hwnd_) : nullptr;
    HGDIOBJ old_f = (hdc && font_sub_) ? SelectObject(hdc, font_sub_) : nullptr;
    for (int i = 0; i < 5; ++i) {
        const std::wstring lbl = localized_chip_label(i);
        int cw = (i == 0 || i == 1) ? px(52) : px(68);
        if (hdc && !lbl.empty()) {
            SIZE sz{};
            if (GetTextExtentPoint32W(hdc, lbl.c_str(), static_cast<int>(lbl.size()), &sz)) {
                cw = std::max(px(40), static_cast<int>(sz.cx) + px(16));
            }
        }
        widths[i] = cw;
        total_w += cw;
    }
    if (hdc) {
        if (old_f) SelectObject(hdc, old_f);
        ReleaseDC(hwnd_, hdc);
    }

    const int max_sum = avail_w - gap * 4;
    if (total_w > max_sum && total_w > 0) {
        const float scale = static_cast<float>(max_sum) / static_cast<float>(total_w);
        for (int i = 0; i < 5; ++i) {
            widths[i] = std::max(px(30), static_cast<int>(std::floor(widths[i] * scale)));
        }
    }

    int cx = pad;
    for (int i = 0; i < 5; ++i) {
        chip_rects_[i] = { cx, chip_top, cx + widths[i], chip_top + chip_h };
        cx += widths[i] + gap;
    }
}

void QuickFxPopup::layout_children() {
    if (docked_ && hwnd_) {
        RECT rc{};
        GetClientRect(hwnd_, &rc);
        win_w_ = std::max(px(220), static_cast<int>(rc.right - rc.left));
        win_h_ = std::max(px(200), static_cast<int>(rc.bottom - rc.top));
        title_bar_h_ = 0;
    }

    const int pad = px(10);

    // Top draggable title bar + right close button (hidden in docked mode)
    if (docked_) {
        title_bar_rect_ = { 0, 0, 0, 0 };
        close_btn_rect_ = { 0, 0, 0, 0 };
    } else {
        title_bar_rect_ = { 1, 1, win_w_ - 1, title_bar_h_ };
        close_btn_rect_ = { win_w_ - px(36) - 1, 1, win_w_ - 1, title_bar_h_ - 1 };
    }

    const int search_top = title_bar_h_ + px(8);
    search_box_rect_ = { pad, search_top, win_w_ - pad, search_top + px(36) };

    const int icon_w  = px(32);
    const int count_w = px(74);
    const int edit_h  = px(22);
    const int edit_y  = search_box_rect_.top + (px(36) - edit_h) / 2;

    if (edit_hwnd_) {
        MoveWindow(
            edit_hwnd_,
            search_box_rect_.left + icon_w,
            edit_y,
            std::max<int>(px(60), static_cast<int>(search_box_rect_.right - search_box_rect_.left) - icon_w - count_w),
            edit_h,
            TRUE);
    }

    layout_chips();

    const int chip_bottom = chip_rects_[0].bottom;
    list_rect_ = {
        px(6),
        chip_bottom + px(6),
        win_w_ - px(6),
        std::max(chip_bottom + px(40), win_h_ - status_bar_h_ - px(4))
    };
}

void QuickFxPopup::save_dragged_position() {
    if (!hwnd_) return;
    RECT rc{};
    if (GetWindowRect(hwnd_, &rc)) {
        user_pos_.x   = rc.left;
        user_pos_.y   = rc.top;
        has_user_pos_ = true;
    }
}

void QuickFxPopup::position_popup_window() {
    int x = 0;
    int y = 0;
    RECT work{ 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };

    if (has_user_pos_) {
        x = user_pos_.x;
        y = user_pos_.y;
        POINT center{ x + win_w_ / 2, y + win_h_ / 2 };
        HMONITOR mon = MonitorFromPoint(center, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (mon && GetMonitorInfoW(mon, &mi)) {
            work = mi.rcWork;
        }
    } else {
        POINT anchor{};
        GetCursorPos(&anchor);

        HMONITOR mon = MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (mon && GetMonitorInfoW(mon, &mi)) {
            work = mi.rcWork;
        }

        // Center near cursor horizontally, slightly below cursor vertically
        x = anchor.x - win_w_ / 2;
        y = anchor.y - px(24);

        // If host window is visible and cursor is far outside host, center over host
        if (host_hwnd_ && IsWindow(host_hwnd_) && IsWindowVisible(host_hwnd_)) {
            RECT hrc{};
            if (GetWindowRect(host_hwnd_, &hrc)) {
                if (!PtInRect(&hrc, anchor)) {
                    x = (hrc.left + hrc.right - win_w_) / 2;
                    y = hrc.top + (hrc.bottom - hrc.top) / 4;
                }
            }
        }
    }

    const int margin = px(12);
    if (x + win_w_ > work.right - margin)  x = work.right - margin - win_w_;
    if (y + win_h_ > work.bottom - margin) y = work.bottom - margin - win_h_;
    if (x < work.left + margin) x = work.left + margin;
    if (y < work.top + margin)  y = work.top + margin;

    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, win_w_, win_h_, SWP_NOACTIVATE);
}

void QuickFxPopup::show_popup() {
    if (!hwnd_ || !max_results_ || in_modal_prompt_) return;

    if (catalog_dirty_ && on_refresh_) {
        on_refresh_();
        catalog_dirty_ = false;
    }

    update_dpi_metrics();
    recreate_fonts();
    layout_children();
    position_popup_window();

    chip_mode_   = default_mode_;
    query_text_.clear();
    selected_    = 0;
    hover_row_   = -1;
    hover_close_ = false;
    is_dragging_ = false;
    scroll_top_  = 0;

    if (edit_hwnd_) {
        SetWindowTextW(edit_hwnd_, L"");
    }
    recompute_results();

    suppress_hide_ = true;
    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_);
    if (edit_hwnd_) {
        SetFocus(edit_hwnd_);
    }
    suppress_hide_ = false;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void QuickFxPopup::hide_popup() {
    if (!hwnd_ || !IsWindowVisible(hwnd_)) return;
    ShowWindow(hwnd_, SW_HIDE);
}

void QuickFxPopup::toggle_popup() {
    if (is_visible()) {
        hide_popup();
    } else {
        show_popup();
    }
}

bool QuickFxPopup::is_visible() const noexcept {
    return hwnd_ != nullptr && IsWindowVisible(hwnd_) != FALSE;
}

void QuickFxPopup::set_actions(EDIT_HANDLE* api, DWORD version) noexcept {
    actions_version_=version;
    actions_api_=version>=actions::first_version ? api : nullptr;
}

const std::vector<CatalogItem>& QuickFxPopup::current_items() const {
    return prefix_ ? actions_ : catalog_->items();
}

void QuickFxPopup::recompute_results(bool preserve_folder_focus, const std::wstring& focus_folder_key) {
    if (!catalog_) {
        display_rows_.clear();
        total_match_items_ = 0;
        selected_ = 0;
        scroll_top_ = 0;
        return;
    }

    auto text=trim_ws(query_text_);
    const wchar_t mode=actions_api_ && !text.empty() && (text.front()==L'>' || text.front()==L'?')
        ? text.front() : 0;
    if (mode!=prefix_) {
        actions_.clear();
        prefix_=mode;
        if (mode==L'>') {
            std::string keys;
            if (config_ && config_->app_data_path)
                CatalogIndex::read_utf8_file(std::filesystem::path(config_->app_data_path)/L"keyboard.ini",keys);
            actions::append_commands(actions_,config_,keys);
        } else if (mode==L'?') {
            if (!actions::list_changes(actions_api_,actions_version_,actions_)) actions_.clear();
        }
    }
    if (mode) text.erase(0,1);
    const auto filter=mode ? FilterMode::All : chip_mode_;
    const QuerySpec spec = parse_query_prefix(text,filter);
    if (!mode && spec.clean_query.empty()) {
        folder_view_ = true;
        display_rows_ = build_folder_display_rows(
            current_items(),
            spec.mode,
            folder_overrides_,
            catalog_->mru_ranks(),
            &total_match_items_);
    } else {
        folder_view_ = false;
        const auto ranked = rank_catalog(
            current_items(),
            text,
            filter,
            catalog_->mru_ranks(),
            max_results_);
        total_match_items_ = ranked.size();
        display_rows_.clear();
        display_rows_.reserve(ranked.size());
        for (const auto& r : ranked) {
            DisplayRow row;
            row.is_folder  = false;
            row.item_index = r.item_index;
            row.score      = r.score;
            display_rows_.push_back(std::move(row));
        }
    }

    if (preserve_folder_focus && !focus_folder_key.empty()) {
        int found_idx = -1;
        for (size_t i = 0; i < display_rows_.size(); ++i) {
            if (display_rows_[i].is_folder && display_rows_[i].folder_key == focus_folder_key) {
                found_idx = static_cast<int>(i);
                break;
            }
        }
        if (found_idx >= 0) {
            selected_ = found_idx;
        } else if (!display_rows_.empty()) {
            selected_ = std::clamp(selected_, 0, static_cast<int>(display_rows_.size()) - 1);
        } else {
            selected_ = 0;
        }
        ensure_selection_visible();
    } else {
        selected_   = 0;
        scroll_top_ = 0;
        hover_row_  = -1;
    }

    if (hwnd_) {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void QuickFxPopup::toggle_folder_at(int row_idx, int force_state) {
    if (row_idx < 0 || row_idx >= static_cast<int>(display_rows_.size())) return;
    const DisplayRow& row = display_rows_[static_cast<size_t>(row_idx)];
    if (!row.is_folder) return;

    const bool next_expanded = (force_state < 0) ? !row.expanded : (force_state != 0);
    if (next_expanded == row.expanded) return;

    const std::wstring key = row.folder_key;
    folder_overrides_[key] = next_expanded;
    recompute_results(true, key);
}

int QuickFxPopup::visible_row_count() const noexcept {
    const int h = list_rect_.bottom - list_rect_.top;
    if (h <= 0 || row_h_ <= 0) return 1;
    return std::max(1, h / row_h_);
}

void QuickFxPopup::ensure_selection_visible() {
    const int vis = visible_row_count();
    if (selected_ < scroll_top_) {
        scroll_top_ = selected_;
    } else if (selected_ >= scroll_top_ + vis) {
        scroll_top_ = selected_ - vis + 1;
    }
    const int max_scroll = std::max(0, static_cast<int>(display_rows_.size()) - vis);
    if (scroll_top_ > max_scroll) scroll_top_ = max_scroll;
    if (scroll_top_ < 0) scroll_top_ = 0;
}

void QuickFxPopup::apply_selected() {
    if (!catalog_ || display_rows_.empty()) {
        if (!docked_) hide_popup();
        return;
    }
    const int idx = std::clamp(selected_, 0, static_cast<int>(display_rows_.size()) - 1);
    const DisplayRow& row = display_rows_[static_cast<size_t>(idx)];
    if (row.is_folder) {
        toggle_folder_at(idx);
        return;
    }

    if (row.item_index >= current_items().size()) return;
    const CatalogItem chosen = current_items()[row.item_index];
    if (!prefix_) catalog_->record_mru(chosen.effect_name);

    if (!docked_) {
        hide_popup();
    }
    if (chosen.kind==ItemKind::Shortcut) {
        if (!actions::execute(actions_api_,actions_version_,chosen.effect_name))
            MessageBoxW(host_hwnd_,tr(L"CommandMissing",L"宿主中找不到此命令").c_str(),
                        L"QuickFX",MB_ICONINFORMATION);
    } else if (chosen.kind==ItemKind::ChangedItem && chosen.change) {
        auto prompt=chosen.display_zh+L"\n"+chosen.category+L"\n\n"+
            tr(L"ConfirmReset",L"恢复这一项的当前默认值？此项的关键帧也会被替换。");
        if (MessageBoxW(host_hwnd_,prompt.c_str(),L"QuickFX",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)==IDYES) {
            if (!actions::reset(actions_api_,actions_version_,*chosen.change))
                MessageBoxW(host_hwnd_,tr(L"ResetFailed",L"无法重置，请检查所选物件和锁定状态，按 F5 刷新。").c_str(),
                            L"QuickFX",MB_ICONINFORMATION);
            if (docked_) { prefix_=0; recompute_results(); }
        }
    } else if (on_apply_) {
        on_apply_(chosen);
    }
}

int QuickFxPopup::hit_test_row(int x, int y) const noexcept {
    if (x < list_rect_.left || x >= list_rect_.right ||
        y < list_rect_.top  || y >= list_rect_.bottom) {
        return -1;
    }
    const int rel = (y - list_rect_.top) / row_h_;
    const int row = scroll_top_ + rel;
    if (row < 0 || row >= static_cast<int>(display_rows_.size())) return -1;
    return row;
}

int QuickFxPopup::hit_test_chip(int x, int y) const noexcept {
    POINT pt{ x, y };
    for (int i = 0; i < 5; ++i) {
        if (PtInRect(&chip_rects_[i], pt)) return i;
    }
    return -1;
}

bool QuickFxPopup::hit_test_close_btn(int x, int y) const noexcept {
    POINT pt{ x, y };
    return PtInRect(&close_btn_rect_, pt) != FALSE;
}

bool QuickFxPopup::hit_test_title_bar(int x, int y) const noexcept {
    POINT pt{ x, y };
    return PtInRect(&title_bar_rect_, pt) != FALSE && !PtInRect(&close_btn_rect_, pt);
}

void QuickFxPopup::paint_title_bar(HDC hdc, const RECT& area) {
    fill_solid_rect(hdc, area, kColTitleBg);

    // Subtle 1px divider below title bar
    RECT div{ area.left, area.bottom - 1, area.right, area.bottom };
    fill_solid_rect(hdc, div, kColDivider);

    // Subtle accent indicator bar on left
    const int dot_y = (area.top + area.bottom) / 2;
    RECT dot_rc{ area.left + px(10), dot_y - px(5), area.left + px(13), dot_y + px(5) };
    fill_rounded_rect(hdc, dot_rc, px(2), kColAccentBar, kColAccentBar, false);

    SetBkMode(hdc, TRANSPARENT);
    SelectObject(hdc, font_title_);
    SetTextColor(hdc, kColTextPrimary);
    const std::wstring title = tr(L"Title", L"QuickFX \u6781\u901F\u641C\u7D22");
    RECT title_rc{ area.left + px(19), area.top, close_btn_rect_.left - px(140), area.bottom - 1 };
    DrawTextW(hdc, title.c_str(), -1, &title_rc,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    // Subtle shortcut hint on right of title bar before close button
    SelectObject(hdc, font_sub_);
    SetTextColor(hdc, kColTextMuted);
    RECT hint_rc{ close_btn_rect_.left - px(148), area.top, close_btn_rect_.left - px(8), area.bottom - 1 };
    DrawTextW(hdc, L"Ctrl+Shift+Space / Alt+Q", -1, &hint_rc,
              DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    // Close '×' button with crimson hover highlight (#c93c47)
    if (hover_close_) {
        fill_solid_rect(hdc, close_btn_rect_, kColCloseHover);
    }
    const int cx = (close_btn_rect_.left + close_btn_rect_.right) / 2;
    const int cy = (close_btn_rect_.top + close_btn_rect_.bottom) / 2;
    const int hr = px(4);
    HPEN xpen = CreatePen(PS_SOLID, std::max(1, px(1)), hover_close_ ? RGB(0xFF, 0xFF, 0xFF) : kColTextSub);
    HGDIOBJ old_p = SelectObject(hdc, xpen);
    MoveToEx(hdc, cx - hr, cy - hr, nullptr);
    LineTo(hdc, cx + hr + 1, cy + hr + 1);
    MoveToEx(hdc, cx + hr, cy - hr, nullptr);
    LineTo(hdc, cx - hr - 1, cy + hr + 1);
    SelectObject(hdc, old_p);
    DeleteObject(xpen);
}

void QuickFxPopup::paint_chip_bar(HDC hdc, const RECT&) {
    const QuerySpec effective = parse_query_prefix(query_text_, chip_mode_);
    SelectObject(hdc, font_sub_);
    SetBkMode(hdc, TRANSPARENT);

    for (int i = 0; i < 5; ++i) {
        const bool active = (effective.mode == kChips[i].mode);
        fill_rounded_rect(
            hdc, chip_rects_[i], px(6),
            active ? kColChipActiveBg : kColChipBg,
            active ? kColChipActiveBd : kColDivider,
            true);
        SetTextColor(hdc, active ? kColTextPrimary : kColTextSub);
        RECT tr = chip_rects_[i];
        const std::wstring lbl = localized_chip_label(i);
        DrawTextW(hdc, lbl.c_str(), -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
}

void QuickFxPopup::paint_list_area(HDC hdc, const RECT& area) {
    if (!catalog_ || display_rows_.empty()) {
        SelectObject(hdc, font_sub_);
        SetTextColor(hdc, kColTextMuted);
        SetBkMode(hdc, TRANSPARENT);
        RECT er = area;
        const std::wstring empty_txt = prefix_==L'?' ?
            tr(L"NoChanges",L"未找到可重置的修改项，选中物件后按 F5 刷新") : tr(
            L"EmptyHint",
            L"\u65E0\u5339\u914D\u7ED3\u679C \u2014 \u53EF\u8F93\u5165\u4E2D\u6587 / \u62FC\u97F3\u9996\u5B57\u6BCD (mh, gy, lz) \u6216 @\u7269\u4EF6  #\u9884\u8BBE  !\u63D2\u4EF6");
        DrawTextW(hdc, empty_txt.c_str(), -1, &er, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        return;
    }

    const int vis = visible_row_count();
    const bool has_scroll = static_cast<int>(display_rows_.size()) > vis;
    const int sb_reserve  = has_scroll ? px(10) : px(2);

    const auto& items = current_items();
    SetBkMode(hdc, TRANSPARENT);

    for (int i = 0; i < vis; ++i) {
        const int row_idx = scroll_top_ + i;
        if (row_idx >= static_cast<int>(display_rows_.size())) break;

        const DisplayRow& row = display_rows_[static_cast<size_t>(row_idx)];
        const RECT row_rc{
            area.left + px(4),
            area.top + i * row_h_,
            area.right - sb_reserve,
            area.top + (i + 1) * row_h_ - px(2)
        };

        const bool is_sel = (row_idx == selected_);
        const bool is_hov = (row_idx == hover_row_);

        if (row.is_folder) {
            const COLORREF bg = is_sel ? kColFolderSel : (is_hov ? kColFolderHover : kColFolderBg);
            fill_rounded_rect(hdc, row_rc, px(6), bg, is_sel ? kColChipActiveBd : kColDivider, true);
            if (is_sel) {
                RECT accent{ row_rc.left, row_rc.top + px(5), row_rc.left + px(3), row_rc.bottom - px(5) };
                fill_solid_rect(hdc, accent, kColAccentBar);
            }

            // Crisp chevron (▾ expanded / ▸ collapsed)
            RECT chev_rc{ row_rc.left + px(8), row_rc.top, row_rc.left + px(24), row_rc.bottom };
            SelectObject(hdc, font_title_);
            SetTextColor(hdc, row.expanded ? kColAccentBar : kColTextSub);
            DrawTextW(hdc, row.expanded ? L"\u25BE" : L"\u25B8", -1, &chev_rc,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE);

            // Stylized mini folder icon tinted by folder_kind
            const BadgeStyle bs = badge_style_for(row.folder_kind);
            const int fx = chev_rc.right + px(3);
            const int fy = row_rc.top + ((row_rc.bottom - row_rc.top) - px(12)) / 2;
            RECT ftab{ fx, fy, fx + px(7), fy + px(4) };
            RECT fbody{ fx, fy + px(2), fx + px(15), fy + px(12) };
            fill_rounded_rect(hdc, ftab, px(2), bs.fg, bs.fg, false);
            fill_rounded_rect(hdc, fbody, px(3), bs.bg, bs.fg, true);

            // Right-aligned item count "(N)"
            wchar_t cnt_buf[32] = {};
            swprintf_s(cnt_buf, L"(%zu)", row.folder_count);
            RECT cnt_rc{ row_rc.right - px(62), row_rc.top, row_rc.right - px(10), row_rc.bottom };
            SelectObject(hdc, font_sub_);
            SetTextColor(hdc, is_sel ? kColTextPrimary : kColTextMuted);
            DrawTextW(hdc, cnt_buf, -1, &cnt_rc, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

            // Folder category title
            RECT title_rc{ fbody.right + px(8), row_rc.top, cnt_rc.left - px(8), row_rc.bottom };
            SelectObject(hdc, font_title_);
            SetTextColor(hdc, kColTextPrimary);
            const std::wstring ftitle = localized_folder_title(row);
            DrawTextW(hdc, ftitle.c_str(), -1, &title_rc,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
            continue;
        }

        // Standard item row (slightly indented when inside an expanded folder)
        const int indent = folder_view_ ? px(12) : 0;
        const RECT item_rc{ row_rc.left + indent, row_rc.top, row_rc.right, row_rc.bottom };

        if (is_sel) {
            fill_rounded_rect(hdc, item_rc, px(6), kColSelRow, kColSelRow, false);
            RECT accent{ item_rc.left, item_rc.top + px(5), item_rc.left + px(3), item_rc.bottom - px(5) };
            fill_solid_rect(hdc, accent, kColAccentBar);
        } else if (is_hov) {
            fill_rounded_rect(hdc, item_rc, px(6), kColHoverRow, kColHoverRow, false);
        }

        if (row.item_index >= items.size()) continue;
        const CatalogItem& item = items[row.item_index];

        // Badge pill on left
        const BadgeStyle bs = badge_style_for(item.kind);
        const int badge_w = px(44);
        const int badge_h = px(20);
        const int badge_y = item_rc.top + ((item_rc.bottom - item_rc.top) - badge_h) / 2;
        RECT badge_rc{ item_rc.left + px(10), badge_y, item_rc.left + px(10) + badge_w, badge_y + badge_h };
        fill_rounded_rect(hdc, badge_rc, px(5), bs.bg, bs.bg, false);

        SelectObject(hdc, font_badge_);
        SetTextColor(hdc, bs.fg);
        const std::wstring badge_txt = localized_badge(item.kind);
        DrawTextW(hdc, badge_txt.c_str(), -1, &badge_rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

        // Right-aligned subtle category / secondary tag (collapses gracefully in narrow docks)
        const int item_w = item_rc.right - item_rc.left;
        const int right_col_w = item_w >= px(380) ? px(165) : (item_w >= px(280) ? px(95) : 0);
        RECT cat_rc{
            item_rc.right - right_col_w - px(8),
            item_rc.top,
            item_rc.right - px(8),
            item_rc.bottom
        };
        if (right_col_w > 0) {
            const std::wstring& sub_label = !item.category.empty() ? item.category : item.effect_name;
            SelectObject(hdc, font_sub_);
            SetTextColor(hdc, is_sel ? RGB(0xCB, 0xD5, 0xE1) : kColTextSub);
            DrawTextW(hdc, sub_label.c_str(), -1, &cat_rc,
                      DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        }

        // Primary display title
        RECT title_rc{
            badge_rc.right + px(10),
            item_rc.top,
            right_col_w > 0 ? (cat_rc.left - px(8)) : (item_rc.right - px(8)),
            item_rc.bottom
        };
        SelectObject(hdc, font_title_);
        SetTextColor(hdc, kColTextPrimary);
        DrawTextW(hdc, item.display_zh.c_str(), -1, &title_rc,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    }

    // Minimal dark scrollbar thumb
    if (has_scroll) {
        const int total = static_cast<int>(display_rows_.size());
        const int track_h = area.bottom - area.top - px(4);
        const int thumb_h = std::max(px(22), (track_h * vis) / total);
        const int max_scroll = std::max(1, total - vis);
        const int thumb_y = area.top + px(2) + ((track_h - thumb_h) * scroll_top_) / max_scroll;
        RECT sb_rc{ area.right - px(6), thumb_y, area.right - px(2), thumb_y + thumb_h };
        fill_rounded_rect(hdc, sb_rc, px(3), kColScrollThumb, kColScrollThumb, false);
    }
}

void QuickFxPopup::paint_status_bar(HDC hdc, const RECT& area) {
    fill_solid_rect(hdc, area, kColStatusBg);
    RECT line{ area.left + 1, area.top, area.right - 1, area.top + 1 };
    fill_solid_rect(hdc, line, kColDivider);

    SetBkMode(hdc, TRANSPARENT);
    SelectObject(hdc, font_sub_);

    const int area_w = area.right - area.left;
    const int hint_w = area_w >= px(420) ? px(215) : 0;
    RECT hint_rc{ area.right - hint_w - px(10), area.top, area.right - px(10), area.bottom };
    if (hint_w > 0) {
        SetTextColor(hdc, kColTextMuted);
        const std::wstring footer_hint = actions_api_ ?
            tr(L"ActionHint",L"> 命令 · ? 已修改 · F5 刷新") : tr(
            L"FooterHint",
            L"Enter \u5E94\u7528/\u5C55\u5F00 \u00B7 Tab \u7B5B\u9009 \u00B7 F5 \u5237\u65B0");
        DrawTextW(hdc, footer_hint.c_str(), -1, &hint_rc,
                  DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }

    RECT info_rc{ area.left + px(12), area.top, hint_w > 0 ? (hint_rc.left - px(8)) : (area.right - px(10)), area.bottom };
    SetTextColor(hdc, kColTextSub);
    if (catalog_ && !display_rows_.empty()) {
        const int idx = std::clamp(selected_, 0, static_cast<int>(display_rows_.size()) - 1);
        const DisplayRow& row = display_rows_[static_cast<size_t>(idx)];
        if (row.is_folder) {
            const std::wstring ftitle = localized_folder_title(row);
            const std::wstring csuf   = tr(L"CountSuffix", L"\u9879");
            const std::wstring fhint  = tr(
                L"FolderHint",
                L"\u70B9\u51FB\u6216\u6309 Enter / \u2190 \u2192 \u5C55\u5F00\u6298\u53E0");
            wchar_t fbuf[256] = {};
            swprintf_s(
                fbuf,
                L"%s (%zu %s)  \u2014  %s",
                ftitle.c_str(),
                row.folder_count,
                csuf.c_str(),
                fhint.c_str());
            DrawTextW(hdc, fbuf, -1, &info_rc,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        } else if (row.item_index < current_items().size()) {
            const CatalogItem& item = current_items()[row.item_index];
            std::wstring status = item.effect_name;
            if (!item.tooltip.empty()) {
                status += L"  \u2014  ";
                status += item.tooltip;
            }
            DrawTextW(hdc, status.c_str(), -1, &info_rc,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        }
    } else {
        DrawTextW(hdc, L"Aul2Box QuickFX", -1, &info_rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }
}

void QuickFxPopup::paint_window(HDC hdc) {
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return;

    // Double-buffered offscreen paint for zero flicker
    HDC memdc = CreateCompatibleDC(hdc);
    if (!memdc) return;
    HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
    if (!bmp) {
        DeleteDC(memdc);
        return;
    }
    HGDIOBJ old_bmp  = SelectObject(memdc, bmp);
    HGDIOBJ old_font = GetCurrentObject(memdc, OBJ_FONT);

    // 1. Background
    fill_solid_rect(memdc, rc, kColBg);

    // 1b. Sleek draggable title bar with close button (floating popup only)
    if (!docked_) {
        paint_title_bar(memdc, title_bar_rect_);
    }

    // 2. Search bar container
    fill_rounded_rect(memdc, search_box_rect_, px(8), kColInputBg, kColInputFocus, true);

    // Draw crisp vector magnifying glass icon inside search bar left
    {
        const int cx = search_box_rect_.left + px(15);
        const int cy = search_box_rect_.top + px(16);
        const int r  = px(5);
        HPEN pen = CreatePen(PS_SOLID, std::max(1, px(2)), kColAccentBar);
        HGDIOBJ old_p = SelectObject(memdc, pen);
        HGDIOBJ old_b = SelectObject(memdc, GetStockObject(NULL_BRUSH));
        Ellipse(memdc, cx - r, cy - r, cx + r, cy + r);
        MoveToEx(memdc, cx + r - 1, cy + r - 1, nullptr);
        LineTo(memdc, cx + r + px(4), cy + r + px(4));
        SelectObject(memdc, old_b);
        SelectObject(memdc, old_p);
        DeleteObject(pen);
    }

    // Result count badge inside search bar right
    {
        const std::wstring csuf = tr(L"CountSuffix", L"\u9879");
        wchar_t count_buf[64] = {};
        swprintf_s(count_buf, L"%zu %s", total_match_items_, csuf.c_str());
        RECT cnt_rc{
            search_box_rect_.right - px(70),
            search_box_rect_.top,
            search_box_rect_.right - px(10),
            search_box_rect_.bottom
        };
        SetBkMode(memdc, TRANSPARENT);
        SelectObject(memdc, font_sub_);
        SetTextColor(memdc, kColTextMuted);
        DrawTextW(memdc, count_buf, -1, &cnt_rc, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }

    // 3. Filter chip bar
    paint_chip_bar(memdc, rc);

    // 4. Scrollable results list
    paint_list_area(memdc, list_rect_);

    // 5. Status bar
    RECT status_rc{ 1, h - status_bar_h_ - 1, w - 1, h - 1 };
    paint_status_bar(memdc, status_rc);

    // 6. Crisp 1px outer frame
    {
        HPEN pen = CreatePen(PS_SOLID, 1, kColBorder);
        HGDIOBJ old_p = SelectObject(memdc, pen);
        HGDIOBJ old_b = SelectObject(memdc, GetStockObject(NULL_BRUSH));
        Rectangle(memdc, 0, 0, w, h);
        SelectObject(memdc, old_b);
        SelectObject(memdc, old_p);
        DeleteObject(pen);
    }

    BitBlt(hdc, 0, 0, w, h, memdc, 0, 0, SRCCOPY);
    SelectObject(memdc, old_font);
    SelectObject(memdc, old_bmp);
    DeleteObject(bmp);
    DeleteDC(memdc);
}

LRESULT CALLBACK QuickFxPopup::wnd_proc_static(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    QuickFxPopup* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = static_cast<QuickFxPopup*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<QuickFxPopup*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) {
        return self->handle_message(hwnd, msg, wp, lp);
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT CALLBACK QuickFxPopup::edit_proc_static(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<QuickFxPopup*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self) {
        return self->handle_edit_message(hwnd, msg, wp, lp);
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT QuickFxPopup::handle_edit_message(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_KEYDOWN) {
        const int count = static_cast<int>(display_rows_.size());
        if (wp == VK_DOWN) {
            if (count > 0) {
                selected_ = (selected_ + 1) % count;
                ensure_selection_visible();
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }
        if (wp == VK_UP) {
            if (count > 0) {
                selected_ = (selected_ - 1 + count) % count;
                ensure_selection_visible();
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }
        if (wp == VK_RIGHT && folder_view_ && query_text_.empty() && count > 0) {
            const int idx = std::clamp(selected_, 0, count - 1);
            const DisplayRow& row = display_rows_[static_cast<size_t>(idx)];
            if (row.is_folder) {
                if (!row.expanded) {
                    toggle_folder_at(idx, 1);
                } else if (idx + 1 < count && !display_rows_[static_cast<size_t>(idx + 1)].is_folder) {
                    selected_ = idx + 1;
                    ensure_selection_visible();
                    InvalidateRect(hwnd_, nullptr, FALSE);
                }
            }
            return 0;
        }
        if (wp == VK_LEFT && folder_view_ && query_text_.empty() && count > 0) {
            const int idx = std::clamp(selected_, 0, count - 1);
            const DisplayRow& row = display_rows_[static_cast<size_t>(idx)];
            if (row.is_folder) {
                if (row.expanded) {
                    toggle_folder_at(idx, 0);
                }
            } else {
                // Jump up to parent folder header
                for (int p = idx - 1; p >= 0; --p) {
                    if (display_rows_[static_cast<size_t>(p)].is_folder) {
                        selected_ = p;
                        ensure_selection_visible();
                        InvalidateRect(hwnd_, nullptr, FALSE);
                        break;
                    }
                }
            }
            return 0;
        }
        if (wp == VK_NEXT) {
            if (count > 0) {
                selected_ = std::min(count - 1, selected_ + visible_row_count());
                ensure_selection_visible();
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }
        if (wp == VK_PRIOR) {
            if (count > 0) {
                selected_ = std::max(0, selected_ - visible_row_count());
                ensure_selection_visible();
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }
        if (wp == VK_RETURN) {
            apply_selected();
            return 0;
        }
        if (wp == VK_ESCAPE) {
            if (docked_) {
                if (!query_text_.empty() && edit_hwnd_) {
                    SetWindowTextW(edit_hwnd_, L"");
                    query_text_.clear();
                    recompute_results();
                }
            } else {
                hide_popup();
            }
            return 0;
        }
        if (wp == VK_TAB) {
            int cur = 0;
            for (int i = 0; i < 5; ++i) {
                if (kChips[i].mode == chip_mode_) { cur = i; break; }
            }
            chip_mode_ = kChips[(cur + 1) % 5].mode;
            recompute_results();
            return 0;
        }
        if (wp == VK_F5) {
            prefix_=0;
            if (on_refresh_) {
                on_refresh_();
                catalog_dirty_ = false;
                recompute_results();
            }
            return 0;
        }
    }
    if (msg == WM_CHAR && (wp == VK_RETURN || wp == VK_ESCAPE || wp == VK_TAB)) {
        return 0; // Suppress system beep
    }
    return CallWindowProcW(orig_edit_proc_, hwnd, msg, wp, lp);
}

LRESULT QuickFxPopup::handle_message(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            paint_window(hdc);
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_CTLCOLOREDIT: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            SetTextColor(hdc, kColTextPrimary);
            SetBkColor(hdc, kColInputBg);
            return reinterpret_cast<LRESULT>(brush_edit_bg_);
        }

        case WM_COMMAND: {
            if (LOWORD(wp) == kEditControlId && HIWORD(wp) == EN_CHANGE && edit_hwnd_) {
                const int len = GetWindowTextLengthW(edit_hwnd_);
                std::wstring buf(static_cast<size_t>(std::max(0, len)), L'\0');
                if (len > 0) {
                    GetWindowTextW(edit_hwnd_, buf.data(), len + 1);
                }
                if (buf != query_text_) {
                    query_text_ = std::move(buf);
                    recompute_results();
                }
                return 0;
            }
            break;
        }

        case WM_SIZE: {
            if (docked_) {
                update_dpi_metrics();
                layout_children();
                if (catalog_dirty_ && on_refresh_) {
                    on_refresh_();
                    catalog_dirty_ = false;
                    recompute_results();
                }
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_SHOWWINDOW: {
            if (docked_ && wp != FALSE) {
                update_dpi_metrics();
                layout_children();
                if (catalog_dirty_ && on_refresh_) {
                    on_refresh_();
                    catalog_dirty_ = false;
                }
                recompute_results();
            }
            break;
        }

        case WM_ENTERSIZEMOVE:
            is_dragging_ = true;
            return 0;

        case WM_EXITSIZEMOVE:
            is_dragging_ = false;
            if (!docked_) save_dragged_position();
            return 0;

        case WM_ACTIVATE: {
            if (!docked_ && LOWORD(wp) == WA_INACTIVE && !suppress_hide_ && !is_dragging_) {
                hide_popup();
            }
            return 0;
        }

        case WM_MOUSEMOVE: {
            const int x = static_cast<short>(LOWORD(lp));
            const int y = static_cast<short>(HIWORD(lp));
            const bool hov_close = hit_test_close_btn(x, y);
            const int  row       = hit_test_row(x, y);
            if (hov_close != hover_close_ || row != hover_row_) {
                hover_close_ = hov_close;
                hover_row_   = row;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            if (!tracking_mouse_) {
                TRACKMOUSEEVENT tme{};
                tme.cbSize    = sizeof(tme);
                tme.dwFlags   = TME_LEAVE;
                tme.hwndTrack = hwnd;
                TrackMouseEvent(&tme);
                tracking_mouse_ = true;
            }
            return 0;
        }

        case WM_MOUSELEAVE: {
            tracking_mouse_ = false;
            if (hover_row_ != -1 || hover_close_) {
                hover_row_   = -1;
                hover_close_ = false;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_LBUTTONDOWN: {
            const int x = static_cast<short>(LOWORD(lp));
            const int y = static_cast<short>(HIWORD(lp));

            if (!docked_ && hit_test_close_btn(x, y)) {
                hide_popup();
                return 0;
            }
            if (!docked_ && hit_test_title_bar(x, y)) {
                is_dragging_ = true;
                ReleaseCapture();
                SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
                if (!IsWindow(hwnd)) return 0;
                is_dragging_ = false;
                save_dragged_position();
                if (edit_hwnd_ && IsWindowVisible(hwnd)) {
                    SetFocus(edit_hwnd_);
                }
                return 0;
            }

            const int chip = hit_test_chip(x, y);
            if (chip >= 0) {
                chip_mode_ = kChips[chip].mode;
                recompute_results();
                if (edit_hwnd_) SetFocus(edit_hwnd_);
                return 0;
            }
            const int row = hit_test_row(x, y);
            if (row >= 0) {
                selected_ = row;
                if (display_rows_[static_cast<size_t>(row)].is_folder) {
                    toggle_folder_at(row);
                } else {
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                if (edit_hwnd_) SetFocus(edit_hwnd_);
                return 0;
            }
            break;
        }

        case WM_LBUTTONDBLCLK: {
            const int x = static_cast<short>(LOWORD(lp));
            const int y = static_cast<short>(HIWORD(lp));
            const int row = hit_test_row(x, y);
            if (row >= 0) {
                selected_ = row;
                apply_selected();
                return 0;
            }
            break;
        }

        case WM_MOUSEWHEEL: {
            const int delta = GET_WHEEL_DELTA_WPARAM(wp);
            const int step  = (delta > 0) ? -3 : 3;
            const int vis   = visible_row_count();
            const int max_s = std::max(0, static_cast<int>(display_rows_.size()) - vis);
            scroll_top_ = std::clamp(scroll_top_ + step, 0, max_s);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        case WM_DPICHANGED: {
            if (!docked_) {
                update_dpi_metrics();
                recreate_fonts();
                layout_children();
                if (auto* pr = reinterpret_cast<const RECT*>(lp)) {
                    SetWindowPos(hwnd, nullptr, pr->left, pr->top, win_w_, win_h_,
                                 SWP_NOZORDER | SWP_NOACTIVATE);
                }
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_NCDESTROY:
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            hwnd_ = nullptr;
            edit_hwnd_ = nullptr;
            orig_edit_proc_ = nullptr;
            tracking_mouse_ = false;
            return 0;

        case WM_QFX_TOGGLE_POPUP:
            if (!docked_) toggle_popup();
            return 0;

        case WM_QFX_SAVE_PRESET:
            if (!docked_) {
                SetTimer(hwnd, kSavePromptTimerId, 15, nullptr);
            }
            return 0;

        case WM_TIMER:
            if (wp == kSavePromptTimerId) {
                KillTimer(hwnd, kSavePromptTimerId);
                if (on_save_request_) on_save_request_();
                return 0;
            }
            break;

        case WM_QFX_SEARCH_OPTIONS:
            default_mode_ = kChips[wp < std::size(kChips) ? wp : 0].mode;
            max_results_ = lp > 0 ? static_cast<size_t>(std::clamp<LPARAM>(lp, 20, 200)) : 0;
            if (!max_results_) {
                if (!docked_) hide_popup();
            } else if (is_visible() || docked_) {
                recompute_results();
            }
            return 0;

        case WM_QFX_MARK_DIRTY:
            catalog_dirty_ = true;
            if ((wp != 0 || is_visible()) && on_refresh_) {
                on_refresh_();
                catalog_dirty_ = false;
                layout_chips();
                recompute_results();
            }
            return 0;

        case WM_QFX_RELOAD_LANG:
            prefix_=0;
            catalog_dirty_ = true;
            layout_chips();
            if ((wp != 0 || is_visible()) && on_refresh_) {
                on_refresh_();
                catalog_dirty_ = false;
            }
            recompute_results();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;

        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void QuickFxPopup::prompt_save_preset(
    const std::wstring& suggested_name,
    const SaveCallback& on_save)
{
    if (in_modal_prompt_) return;
    in_modal_prompt_ = true;
    struct ModalReset {
        bool& flag;
        ~ModalReset() noexcept { flag = false; }
    } modal_guard{ in_modal_prompt_ };

    hide_popup();

    SaveDialogState st;
    st.txt_title    = tr(L"SaveTitle",    L"\u4FDD\u5B58\u5F53\u524D\u7269\u4EF6\u4E3A\u9884\u8BBE (.object)");
    st.txt_subtitle = tr(L"SaveSubtitle", L"\u4FDD\u5B58\u81F3 Alias\\Aul2Box\\<\u540D\u79F0>.object");
    st.txt_ok       = tr(L"SaveOk",       L"\u4FDD\u5B58 (Enter)");
    st.txt_cancel   = tr(L"SaveCancel",   L"\u53D6\u6D88 (Esc)");
    st.dpi_scale = static_cast<float>(query_window_dpi(host_hwnd_ ? host_hwnd_ : hwnd_)) / 96.0f;
    if (st.dpi_scale < 0.75f) st.dpi_scale = 1.0f;
    auto spx = [&](int v) { return static_cast<int>(std::lround(v * st.dpi_scale)); };

    const int dlg_w = spx(420);
    const int dlg_h = spx(156);

    RECT parent_rc{ 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    const bool valid_host = host_hwnd_ && IsWindow(host_hwnd_) && !IsIconic(host_hwnd_);
    if (valid_host) {
        GetWindowRect(host_hwnd_, &parent_rc);
    }
    int x = (parent_rc.left + parent_rc.right - dlg_w) / 2;
    int y = (parent_rc.top + parent_rc.bottom - dlg_h) / 2;
    {
        RECT work{ 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
        POINT anchor{ (parent_rc.left + parent_rc.right) / 2, (parent_rc.top + parent_rc.bottom) / 2 };
        HMONITOR mon = MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (mon && GetMonitorInfoW(mon, &mi)) {
            work = mi.rcWork;
        }
        if (x + dlg_w > work.right)  x = work.right - dlg_w;
        if (y + dlg_h > work.bottom) y = work.bottom - dlg_h;
        if (x < work.left) x = work.left;
        if (y < work.top)  y = work.top;
    }

    st.font_title  = CreateFontW(-spx(15), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                 DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                 CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
    st.font_input  = CreateFontW(-spx(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                 DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                 CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
    st.font_btn    = CreateFontW(-spx(12), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                 DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                 CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
    st.brush_input = CreateSolidBrush(kColInputBg);

    st.cancel_rect = { dlg_w - spx(112), dlg_h - spx(44), dlg_w - spx(16), dlg_h - spx(14) };
    st.ok_rect     = { st.cancel_rect.left - spx(116), dlg_h - spx(44), st.cancel_rect.left - spx(10), dlg_h - spx(14) };

    st.hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        kDialogClassName,
        L"Save Preset (.object)",
        WS_POPUP | WS_CLIPCHILDREN,
        x, y, dlg_w, dlg_h,
        host_hwnd_,
        nullptr,
        hinst_,
        &st);

    if (st.hwnd) {
        try_enable_win11_rounded_corners(st.hwnd);

        st.edit_hwnd = CreateWindowExW(
            0, L"EDIT", suggested_name.c_str(),
            WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
            spx(24), spx(70), dlg_w - spx(48), spx(22),
            st.hwnd, nullptr, hinst_, nullptr);

        if (st.edit_hwnd) {
            SendMessageW(st.edit_hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(st.font_input), TRUE);
            SetWindowLongPtrW(st.edit_hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&st));
            st.orig_edit = reinterpret_cast<WNDPROC>(
                SetWindowLongPtrW(st.edit_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&save_dlg_edit_proc)));
            SendMessageW(st.edit_hwnd, EM_SETSEL, 0, -1);
        }

        const bool disabled_host = (host_hwnd_ && IsWindow(host_hwnd_) && IsWindowEnabled(host_hwnd_));
        if (disabled_host) {
            EnableWindow(host_hwnd_, FALSE);
        }

        ShowWindow(st.hwnd, SW_SHOW);
        SetForegroundWindow(st.hwnd);
        if (st.edit_hwnd) SetFocus(st.edit_hwnd);

        MSG msg{};
        while (!st.done) {
            const BOOL gm = GetMessageW(&msg, nullptr, 0, 0);
            if (gm == 0) {
                PostQuitMessage(static_cast<int>(msg.wParam));
                break;
            }
            if (gm < 0) break;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        if (disabled_host && IsWindow(host_hwnd_)) {
            EnableWindow(host_hwnd_, TRUE);
            SetForegroundWindow(host_hwnd_);
        }

        if (st.edit_hwnd && st.orig_edit && IsWindow(st.edit_hwnd)) {
            SetWindowLongPtrW(st.edit_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(st.orig_edit));
        }
        if (st.hwnd && IsWindow(st.hwnd)) {
            DestroyWindow(st.hwnd);
        }
    }

    if (st.font_title)  DeleteObject(st.font_title);
    if (st.font_input)  DeleteObject(st.font_input);
    if (st.font_btn)    DeleteObject(st.font_btn);
    if (st.brush_input) DeleteObject(st.brush_input);

    if (st.accepted && on_save) {
        std::wstring saved_path;
        if (on_save(st.result_name, saved_path)) {
            catalog_dirty_ = true;
        }
    }
}

} // namespace qfx
