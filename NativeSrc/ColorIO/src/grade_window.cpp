#include "grade_window.hpp"
#include "gpu_engine.hpp"

#include <commdlg.h>
#include <windowsx.h>

namespace scio {

namespace {

constexpr float kPi = 3.14159265358979323846f;

constexpr COLORREF kColBg        = RGB(16, 19, 26);
constexpr COLORREF kColTopBar    = RGB(20, 24, 34);
constexpr COLORREF kColCard      = RGB(24, 29, 40);
constexpr COLORREF kColPlotBg    = RGB(10, 12, 17);
constexpr COLORREF kColBtnBg     = RGB(32, 39, 54);
constexpr COLORREF kColBtnActive = RGB(36, 94, 130);
constexpr COLORREF kColBorder    = RGB(48, 58, 76);
constexpr COLORREF kColGrid      = RGB(34, 42, 58);
constexpr COLORREF kColDiag      = RGB(64, 76, 98);
constexpr COLORREF kColText      = RGB(230, 236, 246);
constexpr COLORREF kColMuted     = RGB(144, 158, 178);
constexpr COLORREF kColCyan      = RGB(56, 189, 248);
constexpr COLORREF kColGreen     = RGB(52, 211, 153);
constexpr COLORREF kColAmber     = RGB(245, 158, 11);

constexpr COLORREF kChColors[4] = {
    RGB(238, 242, 250), // Master
    RGB(248,  96,  96), // R
    RGB( 68, 224, 132), // G
    RGB( 84, 156, 252), // B
};

constexpr COLORREF kChGhostColors[4] = {
    RGB(96, 102, 114),
    RGB(110, 48, 52),
    RGB( 40, 96, 66),
    RGB( 46, 72, 118),
};

void fill_rect_solid(HDC dc, const RECT& rc, COLORREF col) noexcept {
    if (rc.right <= rc.left || rc.bottom <= rc.top) return;
    HBRUSH br = CreateSolidBrush(col);
    if (br) {
        FillRect(dc, &rc, br);
        DeleteObject(br);
    }
}

void draw_frame(HDC dc, const RECT& rc, COLORREF col) noexcept {
    if (rc.right <= rc.left || rc.bottom <= rc.top) return;
    HPEN pen = CreatePen(PS_SOLID, 1, col);
    HGDIOBJ op = SelectObject(dc, pen);
    HGDIOBJ ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
    Rectangle(dc, rc.left, rc.top, rc.right, rc.bottom);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    if (pen) DeleteObject(pen);
}

void draw_line(HDC dc, int x0, int y0, int x1, int y1, COLORREF col, int style = PS_SOLID, int width = 1) noexcept {
    HPEN pen = CreatePen(style, width, col);
    HGDIOBJ op = SelectObject(dc, pen);
    MoveToEx(dc, x0, y0, nullptr);
    LineTo(dc, x1, y1);
    SelectObject(dc, op);
    if (pen) DeleteObject(pen);
}

void draw_pill(HDC dc, const RECT& rc, const wchar_t* text, bool active, COLORREF accent, HFONT font) noexcept {
    fill_rect_solid(dc, rc, active ? kColBtnActive : kColBtnBg);
    draw_frame(dc, rc, active ? accent : kColBorder);
    HGDIOBJ of = SelectObject(dc, font);
    SetTextColor(dc, active ? RGB(248, 252, 255) : kColText);
    RECT tr = rc;
    DrawTextW(dc, text, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    SelectObject(dc, of);
}

bool pt_in_rect(int x, int y, const RECT& rc) noexcept {
    return x >= rc.left && x < rc.right && y >= rc.top && y < rc.bottom;
}

uint32_t pack_bgra(uint8_t r, uint8_t g, uint8_t b) noexcept {
    return (0xFFu << 24) | (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
}

uint8_t to_u8(float v) noexcept {
    return static_cast<uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
}

int sc_px(int px, float dpi) noexcept {
    return static_cast<int>(std::lround(static_cast<double>(px) * dpi));
}

} // namespace

const wchar_t* GradeDockWindow::tr(const wchar_t* key) const noexcept {
    if (!key) return L"";
    if (g_config) {
        if (g_config->get_language_text) {
            LPCWSTR s = g_config->get_language_text(g_config, kWindowTitle, key);
            if (s && s[0] != L'\0') return s;
        }
        if (g_config->translate) {
            LPCWSTR s = g_config->translate(g_config, key);
            if (s && s[0] != L'\0') return s;
        }
    }
    return key;
}

float GradeDockWindow::query_dpi_scale(HWND hwnd) const noexcept {
    const DWORD ver = g_host_ver.load(std::memory_order_relaxed);
    if (ver >= kVerGetD3DDevice && g_edit_handle && g_edit_handle->get_high_dpi_ratio) {
        float r = g_edit_handle->get_high_dpi_ratio();
        if (std::isfinite(r) && r >= 0.5f && r <= 4.0f) return r;
    }
    HDC dc = GetDC(hwnd);
    float scale = 1.0f;
    if (dc) {
        int dpi = GetDeviceCaps(dc, LOGPIXELSX);
        if (dpi > 0) scale = std::clamp(static_cast<float>(dpi) / 96.0f, 0.75f, 3.5f);
        ReleaseDC(hwnd, dc);
    }
    return scale;
}

void GradeDockWindow::ensure_fonts(float dpi_scale) {
    if (m_font_title && std::abs(m_cached_dpi - dpi_scale) < 0.05f) return;

    auto mk = [&](int pt, int weight, const wchar_t* face) -> HFONT {
        int h = -static_cast<int>(std::lround(static_cast<double>(pt) * dpi_scale));
        return CreateFontW(h, 0, 0, 0, weight, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
    };

    HFONT new_title = mk(13, FW_SEMIBOLD, L"Segoe UI");
    HFONT new_ui    = mk(11, FW_NORMAL,   L"Segoe UI");
    HFONT new_mono  = mk(10, FW_NORMAL,   L"Consolas");

    if (new_title) { if (m_font_title) DeleteObject(m_font_title); m_font_title = new_title; }
    if (new_ui)    { if (m_font_ui)    DeleteObject(m_font_ui);    m_font_ui    = new_ui; }
    if (new_mono)  { if (m_font_mono)  DeleteObject(m_font_mono);  m_font_mono  = new_mono; }
    if (new_title || new_ui || new_mono) {
        m_cached_dpi = dpi_scale;
    }
}

void GradeDockWindow::release_fonts() {
    if (m_font_title) { DeleteObject(m_font_title); m_font_title = nullptr; }
    if (m_font_ui)    { DeleteObject(m_font_ui);    m_font_ui    = nullptr; }
    if (m_font_mono)  { DeleteObject(m_font_mono);  m_font_mono  = nullptr; }
    m_cached_dpi = 0.0f;
}

bool GradeDockWindow::create_and_register(HOST_APP_TABLE* host) {
    if (m_hwnd) return true;

    m_hinst = g_dll_module ? g_dll_module : GetModuleHandleW(nullptr);

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc   = &GradeDockWindow::static_wnd_proc;
    wc.hInstance     = m_hinst;
    wc.hCursor       = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kWindowClass;

    if (RegisterClassExW(&wc) != 0) {
        m_class_reg = true;
    } else if (GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }

    m_hwnd = CreateWindowExW(
        0,
        kWindowClass,
        kWindowTitle,
        WS_POPUP | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, 640, 420,
        nullptr,
        nullptr,
        m_hinst,
        this);

    if (!m_hwnd) {
        if (m_class_reg) {
            UnregisterClassW(kWindowClass, m_hinst);
            m_class_reg = false;
        }
        return false;
    }

    ensure_fonts(query_dpi_scale(m_hwnd));
    SetTimer(m_hwnd, kTimerId, kTimerMs, nullptr);

    if (host && host->register_window_client) {
        host->register_window_client(kWindowTitle, m_hwnd);
    }
    return true;
}

void GradeDockWindow::shutdown() {
    HWND hwnd = m_hwnd;
    if (hwnd && IsWindow(hwnd)) {
        KillTimer(hwnd, kTimerId);
        if (GetWindowThreadProcessId(hwnd, nullptr) == GetCurrentThreadId()) {
            DestroyWindow(hwnd);
        } else {
            SendMessageW(hwnd, kMsgDestroyPanel, 0, 0);
        }
    }
    m_hwnd = nullptr;
    m_wheel_dib.clear();
    m_wheel_dib_size = 0;
    release_fonts();
    if (m_class_reg && m_hinst) {
        UnregisterClassW(kWindowClass, m_hinst);
        m_class_reg = false;
    }
}

void GradeDockWindow::set_view_mode(int mode) noexcept {
    m_view_mode.store(clamp_i(mode, kViewCurves, kViewBoth), std::memory_order_relaxed);
    request_repaint();
}

void GradeDockWindow::set_active_slot(int slot_idx) noexcept {
    if (g_grade_store) {
        g_grade_store->set_active_ui_slot(slot_idx);
    }
    request_repaint();
}

int GradeDockWindow::active_slot() const noexcept {
    return g_grade_store ? g_grade_store->active_ui_slot() : 0;
}

void GradeDockWindow::request_repaint() noexcept {
    if (m_hwnd && IsWindow(m_hwnd)) {
        InvalidateRect(m_hwnd, nullptr, FALSE);
    }
}

void GradeDockWindow::notify_grade_changed(bool commit_disk) {
    // Official AviUtl2 SDK note: EDIT_HANDLE does not expose a direct preview-invalidation
    // callback without creating an edit transaction. Live sync occurs via GradeStateStore's
    // atomic per-slot version polled by Lua every rendered frame (zero hooks, zero private msgs).
    if (commit_disk && g_grade_store) {
        g_grade_store->save_if_dirty();
    }
    request_repaint();
}

GradeDockWindow::Layout GradeDockWindow::compute_layout(int client_w, int client_h, float dpi) const noexcept {
    Layout l{};
    const int pad   = sc_px(8, dpi);
    const int gap   = sc_px(6, dpi);
    const int bar_h = sc_px(32, dpi);
    const int ftr_h = sc_px(18, dpi);

    l.top_bar = { 0, 0, client_w, bar_h + pad };

    const int by0 = sc_px(6, dpi);
    const int by1 = by0 + sc_px(24, dpi);
    const int arrow_w = sc_px(22, dpi);
    const int slot_w  = sc_px(62, dpi);
    int x = pad;

    l.btn_slot_prev = { x, by0, x + arrow_w, by1 }; x += arrow_w + 2;
    l.rc_slot_label = { x, by0, x + slot_w,  by1 }; x += slot_w + 2;
    l.btn_slot_next = { x, by0, x + arrow_w, by1 }; x += arrow_w + sc_px(10, dpi);

    const int exp_w = sc_px(86, dpi);
    const int rst_w = sc_px(54, dpi);
    l.btn_export = { client_w - pad - exp_w, by0, client_w - pad, by1 };
    l.btn_reset  = { l.btn_export.left - gap - rst_w, by0, l.btn_export.left - gap, by1 };

    const int mode_avail = (std::max)(static_cast<int>(l.btn_reset.left) - x - sc_px(8, dpi), sc_px(90, dpi));
    const int mw = (std::min)(sc_px(68, dpi), (mode_avail - 4) / 3);
    for (int i = 0; i < 3; ++i) {
        l.btn_mode[i] = { x + i * (mw + 2), by0, x + i * (mw + 2) + mw, by1 };
    }

    RECT area{ pad, l.top_bar.bottom + sc_px(4, dpi), client_w - pad, client_h - ftr_h - sc_px(4, dpi) };
    l.footer = { pad, client_h - ftr_h - sc_px(2, dpi), client_w - pad, client_h - sc_px(2, dpi) };

    const int vm = m_view_mode.load(std::memory_order_relaxed);
    l.show_curves = (vm == kViewCurves || vm == kViewBoth);
    l.show_wheels = (vm == kViewWheels || vm == kViewBoth);

    if (l.show_curves && l.show_wheels) {
        const int aw = area.right - area.left;
        const int ah = area.bottom - area.top;
        if (aw >= sc_px(500, dpi) || aw >= ah + sc_px(40, dpi)) {
            const int c_w = static_cast<int>(aw * 0.44f);
            l.curves_card = { area.left, area.top, area.left + c_w - gap / 2, area.bottom };
            l.wheels_card = { l.curves_card.right + gap, area.top, area.right, area.bottom };
        } else {
            const int c_h = static_cast<int>(ah * 0.48f);
            l.curves_card = { area.left, area.top, area.right, area.top + c_h - gap / 2 };
            l.wheels_card = { area.left, l.curves_card.bottom + gap, area.right, area.bottom };
        }
    } else if (l.show_curves) {
        l.curves_card = area;
    } else {
        l.wheels_card = area;
    }

    // Curves card internals
    if (l.show_curves && l.curves_card.right > l.curves_card.left + 20) {
        const int cp = sc_px(8, dpi);
        const int ch_y0 = l.curves_card.top + cp;
        const int ch_y1 = ch_y0 + sc_px(22, dpi);
        const int pill_w = sc_px(46, dpi);
        const int small_w = sc_px(28, dpi);
        int cx = l.curves_card.left + cp;
        l.btn_ch[0] = { cx, ch_y0, cx + pill_w, ch_y1 }; cx += pill_w + 3;
        for (int i = 1; i < 4; ++i) {
            l.btn_ch[i] = { cx, ch_y0, cx + small_w, ch_y1 };
            cx += small_w + 3;
        }
        const int rch_w = sc_px(58, dpi);
        l.btn_reset_ch = { l.curves_card.right - cp - rch_w, ch_y0, l.curves_card.right - cp, ch_y1 };

        const int ro_y0 = ch_y1 + sc_px(4, dpi);
        const int ro_y1 = ro_y0 + sc_px(16, dpi);
        l.rc_curve_readout = { l.curves_card.left + cp, ro_y0, l.curves_card.right - cp, ro_y1 };

        const int avail_w = (l.curves_card.right - l.curves_card.left) - cp * 2;
        const int avail_h = (l.curves_card.bottom - ro_y1) - cp * 2;
        const int side = (std::max)(24, (std::min)(avail_w, avail_h));
        const int ox = l.curves_card.left + cp + (avail_w - side) / 2;
        const int oy = ro_y1 + sc_px(4, dpi) + (avail_h - side) / 2;
        l.curve_plot = { ox, oy, ox + side, oy + side };
    }

    // Wheels card internals
    if (l.show_wheels && l.wheels_card.right > l.wheels_card.left + 20) {
        const int wp = sc_px(8, dpi);
        const int slider_h = sc_px(20, dpi);
        const int sliders_total_h = slider_h * 4 + sc_px(12, dpi);
        const int wheel_hdr_h = sc_px(18, dpi);
        const int luma_bar_h  = sc_px(14, dpi);
        const int luma_gap    = sc_px(6, dpi);

        const int wheels_top = l.wheels_card.top + wp + wheel_hdr_h;
        const int wheels_bot = l.wheels_card.bottom - wp - sliders_total_h - luma_bar_h - luma_gap - sc_px(6, dpi);
        const int avail_w = (l.wheels_card.right - l.wheels_card.left) - wp * 2;
        const int avail_h = (std::max)(wheels_bot - wheels_top, sc_px(48, dpi));
        const int col_w = (avail_w - gap * 2) / 3;
        const int dia = (std::max)(32, (std::min)(col_w - sc_px(6, dpi), avail_h));

        for (int i = 0; i < 3; ++i) {
            const int col_x = l.wheels_card.left + wp + i * (col_w + gap);
            const int wx = col_x + (col_w - dia) / 2;
            const int wy = wheels_top + (avail_h - dia) / 2;
            l.wheel_rc[i] = { wx, wy, wx + dia, wy + dia };
            const int ly = wy + dia + luma_gap;
            l.wheel_luma_rc[i] = { col_x + sc_px(4, dpi), ly, col_x + col_w - sc_px(4, dpi), ly + luma_bar_h };
        }

        const int sy_base = l.wheels_card.bottom - wp - slider_h * 4;
        const int lbl_w = sc_px(72, dpi);
        const int val_w = sc_px(44, dpi);
        for (int i = 0; i < 4; ++i) {
            const int y0 = sy_base + i * slider_h;
            const int y1 = y0 + slider_h - sc_px(2, dpi);
            l.slider_row[i] = { l.wheels_card.left + wp, y0, l.wheels_card.right - wp, y1 };
            l.slider_rc[i]  = { l.wheels_card.left + wp + lbl_w, y0 + sc_px(3, dpi),
                                l.wheels_card.right - wp - val_w, y1 - sc_px(3, dpi) };
        }
    }

    return l;
}

void GradeDockWindow::ensure_wheel_dib(int diameter) {
    diameter = (std::max)(diameter, 16);
    if (m_wheel_dib_size == diameter && m_wheel_dib.size() == static_cast<size_t>(diameter) * diameter) {
        return;
    }
    m_wheel_dib_size = diameter;
    m_wheel_dib.assign(static_cast<size_t>(diameter) * diameter, 0u);

    const float half = static_cast<float>(diameter) * 0.5f;
    const float rad  = half - 1.5f;
    const uint8_t card_r = static_cast<uint8_t>(kColCard & 0xFFu);
    const uint8_t card_g = static_cast<uint8_t>((kColCard >> 8) & 0xFFu);
    const uint8_t card_b = static_cast<uint8_t>((kColCard >> 16) & 0xFFu);
    const float bg_r = static_cast<float>(card_r) / 255.0f;
    const float bg_g = static_cast<float>(card_g) / 255.0f;
    const float bg_b = static_cast<float>(card_b) / 255.0f;

    for (int y = 0; y < diameter; ++y) {
        const float dy = (static_cast<float>(y) + 0.5f - half) / rad;
        for (int x = 0; x < diameter; ++x) {
            const float dx = (static_cast<float>(x) + 0.5f - half) / rad;
            const float d  = std::sqrt(dx * dx + dy * dy);
            const float edge_px = (d - 1.0f) * rad;

            if (edge_px >= 1.2f) {
                m_wheel_dib[static_cast<size_t>(y) * diameter + x] = pack_bgra(card_r, card_g, card_b);
                continue;
            }

            float hue = std::atan2(-dy, dx) / (2.0f * kPi);
            if (hue < 0.0f) hue += 1.0f;
            const float sat = std::clamp(d, 0.0f, 1.0f);

            float hr = 0.0f, hg = 0.0f, hb = 0.0f;
            hsv_to_rgb_f(hue, 1.0f, 1.0f, hr, hg, hb);

            // Dark neutral studio center blending smoothly into HSV hue ring
            const float blend = std::pow(sat, 0.85f);
            const float ctr = 0.13f;
            float r = ctr + (hr * 0.86f - ctr) * blend;
            float g = ctr + (hg * 0.86f - ctr) * blend;
            float b = ctr + (hb * 0.86f - ctr) * blend;

            // Subtle 50% concentric ring and crosshair guide
            if (std::abs(d - 0.5f) * rad < 0.65f ||
                (std::abs(dx) * rad < 0.55f && d < 0.96f) ||
                (std::abs(dy) * rad < 0.55f && d < 0.96f)) {
                r = r * 0.82f + 0.28f * 0.18f;
                g = g * 0.82f + 0.34f * 0.18f;
                b = b * 0.82f + 0.44f * 0.18f;
            }

            // Crisp outer border anti-aliasing
            const float border_dist = std::abs(edge_px);
            if (border_dist < 1.1f) {
                const float bt = 1.0f - border_dist / 1.1f;
                r = r * (1.0f - bt * 0.65f) + 0.35f * bt * 0.65f;
                g = g * (1.0f - bt * 0.65f) + 0.42f * bt * 0.65f;
                b = b * (1.0f - bt * 0.65f) + 0.55f * bt * 0.65f;
            }

            const float alpha = std::clamp(1.0f - (edge_px + 0.2f), 0.0f, 1.0f);
            r = bg_r + (r - bg_r) * alpha;
            g = bg_g + (g - bg_g) * alpha;
            b = bg_b + (b - bg_b) * alpha;

            m_wheel_dib[static_cast<size_t>(y) * diameter + x] = pack_bgra(to_u8(r), to_u8(g), to_u8(b));
        }
    }
}

void GradeDockWindow::draw_top_bar(HDC dc, const Layout& lay, const BakedGradeSlot& baked, float dpi) {
    fill_rect_solid(dc, lay.top_bar, kColTopBar);
    draw_line(dc, lay.top_bar.left, lay.top_bar.bottom - 1, lay.top_bar.right, lay.top_bar.bottom - 1, kColBorder);

    draw_pill(dc, lay.btn_slot_prev, L"<", false, kColCyan, m_font_ui);
    draw_pill(dc, lay.btn_slot_next, L">", false, kColCyan, m_font_ui);

    fill_rect_solid(dc, lay.rc_slot_label, kColCard);
    draw_frame(dc, lay.rc_slot_label, baked.active ? kColCyan : kColBorder);
    {
        wchar_t sbuf[48];
        std::swprintf(sbuf, 48, L"%ls %d", tr(L"Slot"), active_slot() + 1);
        HGDIOBJ of = SelectObject(dc, m_font_title);
        SetTextColor(dc, baked.active ? kColCyan : kColText);
        RECT trc = lay.rc_slot_label;
        DrawTextW(dc, sbuf, -1, &trc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(dc, of);
        if (baked.active) {
            const int d = sc_px(5, dpi);
            RECT dot{ lay.rc_slot_label.right - d - 3, lay.rc_slot_label.top + 3,
                      lay.rc_slot_label.right - 3, lay.rc_slot_label.top + 3 + d };
            fill_rect_solid(dc, dot, kColGreen);
        }
    }

    const int vm = m_view_mode.load(std::memory_order_relaxed);
    const wchar_t* mode_keys[3] = { L"Curves", L"Wheels", L"Both" };
    for (int i = 0; i < 3; ++i) {
        draw_pill(dc, lay.btn_mode[i], tr(mode_keys[i]), vm == i, kColCyan, m_font_ui);
    }

    draw_pill(dc, lay.btn_reset,  tr(L"Reset"),       false, kColAmber, m_font_ui);
    draw_pill(dc, lay.btn_export, tr(L"Export .cube"), false, kColGreen, m_font_ui);
}

void GradeDockWindow::draw_curves_panel(
    HDC dc, const Layout& lay, const GradeSlotData& data,
    const BakedGradeSlot& baked, const ScopeSnapshot& snap, float dpi) {
    fill_rect_solid(dc, lay.curves_card, kColCard);
    draw_frame(dc, lay.curves_card, kColBorder);

    const wchar_t* ch_labels[4] = { tr(L"Master"), L"R", L"G", L"B" };
    for (int i = 0; i < 4; ++i) {
        draw_pill(dc, lay.btn_ch[i], ch_labels[i], m_active_ch == i, kChColors[i], m_font_ui);
    }
    draw_pill(dc, lay.btn_reset_ch, tr(L"Reset Ch"), false, kColAmber, m_font_ui);

    // Numeric coordinate readout
    {
        HGDIOBJ of = SelectObject(dc, m_font_mono);
        SetTextColor(dc, kColMuted);
        wchar_t rbuf[96];
        const auto& pts = data.curves[static_cast<size_t>(m_active_ch)];
        if (m_drag_target == DragTarget::CurvePoint && m_drag_pt_idx >= 0 &&
            m_drag_pt_idx < static_cast<int>(pts.size())) {
            const auto& pt = pts[static_cast<size_t>(m_drag_pt_idx)];
            std::swprintf(rbuf, 96, L"Pt #%d  In: %.3f  Out: %.3f",
                          m_drag_pt_idx + 1, static_cast<double>(pt.x), static_cast<double>(pt.y));
            SetTextColor(dc, kChColors[m_active_ch]);
        } else if (m_hover_pt_idx >= 0 && m_hover_pt_idx < static_cast<int>(pts.size())) {
            const auto& pt = pts[static_cast<size_t>(m_hover_pt_idx)];
            std::swprintf(rbuf, 96, L"Pt #%d  In: %.3f  Out: %.3f  (R-Click/Dbl: Del)",
                          m_hover_pt_idx + 1, static_cast<double>(pt.x), static_cast<double>(pt.y));
            SetTextColor(dc, kColText);
        } else if (m_cursor_in_curve) {
            std::swprintf(rbuf, 96, L"In: %.3f  Out: %.3f  (Click: Add Pt)",
                          static_cast<double>(m_cursor_in_x), static_cast<double>(m_cursor_in_y));
        } else {
            std::swprintf(rbuf, 96, L"%ls (%zu/%d pts)", ch_labels[m_active_ch], pts.size(), kMaxCurvePoints);
        }
        RECT rc = lay.rc_curve_readout;
        DrawTextW(dc, rbuf, -1, &rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        SelectObject(dc, of);
    }

    const RECT& plot = lay.curve_plot;
    const int pw = plot.right - plot.left;
    const int ph = plot.bottom - plot.top;
    if (pw < 16 || ph < 16) return;

    fill_rect_solid(dc, plot, kColPlotBg);

    // Subtle live luma/channel histogram backdrop (from GPU Scopes when available)
    if (snap.valid) {
        const std::array<uint32_t, 256>* hist = &snap.hist_y;
        COLORREF hcol = RGB(36, 44, 58);
        if (m_active_ch == kGradeChR) { hist = &snap.hist_r; hcol = RGB(56, 26, 30); }
        else if (m_active_ch == kGradeChG) { hist = &snap.hist_g; hcol = RGB(24, 52, 36); }
        else if (m_active_ch == kGradeChB) { hist = &snap.hist_b; hcol = RGB(26, 38, 62); }

        uint32_t max_bin = 1u;
        for (uint32_t b : *hist) {
            if (b > max_bin) max_bin = b;
        }
        HPEN hpen = CreatePen(PS_SOLID, 1, hcol);
        HGDIOBJ op = SelectObject(dc, hpen);
        const float log_den = std::log2(1.0f + static_cast<float>(max_bin));
        for (int x = 0; x < pw; ++x) {
            const size_t bin = (std::min)(static_cast<size_t>((x * 255) / (std::max)(pw - 1, 1)), static_cast<size_t>(255));
            const uint32_t cnt = (*hist)[bin];
            if (cnt == 0u) continue;
            const float norm = (log_den > 1e-4f) ? (std::log2(1.0f + static_cast<float>(cnt)) / log_den) : 0.0f;
            const int bar_h = static_cast<int>(norm * static_cast<float>(ph) * 0.72f);
            if (bar_h > 0) {
                MoveToEx(dc, plot.left + x, plot.bottom - 1, nullptr);
                LineTo(dc, plot.left + x, plot.bottom - 1 - bar_h);
            }
        }
        SelectObject(dc, op);
        if (hpen) DeleteObject(hpen);
    }

    // 4x4 grid
    for (int i = 1; i <= 3; ++i) {
        const int gx = plot.left + (pw * i) / 4;
        const int gy = plot.top  + (ph * i) / 4;
        draw_line(dc, gx, plot.top, gx, plot.bottom, kColGrid, PS_SOLID);
        draw_line(dc, plot.left, gy, plot.right, gy, kColGrid, PS_SOLID);
    }
    // Identity diagonal
    draw_line(dc, plot.left, plot.bottom - 1, plot.right - 1, plot.top, kColDiag, PS_DOT);

    auto draw_curve_lut = [&](const std::array<float, 256>& lut, COLORREF col, int width) {
        std::array<POINT, 256> poly{};
        for (int i = 0; i < 256; ++i) {
            const float fx = static_cast<float>(i) / 255.0f;
            const float fy = std::clamp(lut[static_cast<size_t>(i)], 0.0f, 1.0f);
            poly[static_cast<size_t>(i)].x = plot.left + static_cast<int>(std::lround(fx * static_cast<float>(pw - 1)));
            poly[static_cast<size_t>(i)].y = plot.bottom - 1 - static_cast<int>(std::lround(fy * static_cast<float>(ph - 1)));
        }
        HPEN pen = CreatePen(PS_SOLID, width, col);
        HGDIOBJ op = SelectObject(dc, pen);
        Polyline(dc, poly.data(), 256);
        SelectObject(dc, op);
        if (pen) DeleteObject(pen);
    };

    // Draw inactive channel ghost curves first
    for (int ch = 0; ch < kGradeChCount; ++ch) {
        if (ch == m_active_ch) continue;
        std::array<float, 256> tmp_lut{};
        if (ch == kGradeChMaster) {
            tmp_lut = baked.lut_master;
        } else {
            bake_monotone_curve_256(data.curves[static_cast<size_t>(ch)], tmp_lut);
        }
        draw_curve_lut(tmp_lut, kChGhostColors[ch], 1);
    }

    // Draw active channel spline
    {
        std::array<float, 256> active_lut{};
        if (m_active_ch == kGradeChMaster) {
            active_lut = baked.lut_master;
        } else {
            bake_monotone_curve_256(data.curves[static_cast<size_t>(m_active_ch)], active_lut);
        }
        draw_curve_lut(active_lut, kChColors[m_active_ch], (std::max)(2, sc_px(2, dpi)));
    }

    // Draw control points for active channel
    const auto& pts = data.curves[static_cast<size_t>(m_active_ch)];
    for (size_t i = 0; i < pts.size(); ++i) {
        const int px = plot.left + static_cast<int>(std::lround(pts[i].x * static_cast<float>(pw - 1)));
        const int py = plot.bottom - 1 - static_cast<int>(std::lround(pts[i].y * static_cast<float>(ph - 1)));
        const bool is_active = (m_drag_target == DragTarget::CurvePoint && m_drag_pt_idx == static_cast<int>(i))
                            || (m_hover_pt_idx == static_cast<int>(i));
        const int rad = sc_px(is_active ? 6 : 4, dpi);

        HBRUSH br = CreateSolidBrush(is_active ? kChColors[m_active_ch] : kColPlotBg);
        HPEN   pn = CreatePen(PS_SOLID, (std::max)(2, sc_px(2, dpi)), is_active ? RGB(255, 255, 255) : kChColors[m_active_ch]);
        HGDIOBJ ob = SelectObject(dc, br);
        HGDIOBJ op = SelectObject(dc, pn);
        Ellipse(dc, px - rad, py - rad, px + rad + 1, py + rad + 1);
        SelectObject(dc, op);
        SelectObject(dc, ob);
        if (pn) DeleteObject(pn);
        if (br) DeleteObject(br);
    }

    draw_frame(dc, plot, kColBorder);
}

void GradeDockWindow::draw_wheels_panel(HDC dc, const Layout& lay, const GradeSlotData& data, float dpi) {
    fill_rect_solid(dc, lay.wheels_card, kColCard);
    draw_frame(dc, lay.wheels_card, kColBorder);

    const wchar_t* w_names[3] = { tr(L"Lift"), tr(L"Gamma"), tr(L"Gain") };
    const WheelState* ws[3]   = { &data.lift, &data.gamma, &data.gain };

    const int dia = lay.wheel_rc[0].right - lay.wheel_rc[0].left;
    if (dia >= 16) {
        ensure_wheel_dib(dia);

        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth       = m_wheel_dib_size;
        bmi.bmiHeader.biHeight      = -m_wheel_dib_size; // top-down DIB
        bmi.bmiHeader.biPlanes      = 1;
        bmi.bmiHeader.biBitCount    = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        for (int i = 0; i < 3; ++i) {
            const RECT& wrc = lay.wheel_rc[i];
            // Title above wheel
            {
                HGDIOBJ of = SelectObject(dc, m_font_ui);
                SetTextColor(dc, kColText);
                RECT trc{ wrc.left - sc_px(10, dpi), wrc.top - sc_px(18, dpi), wrc.right + sc_px(10, dpi), wrc.top - sc_px(2, dpi) };
                DrawTextW(dc, w_names[i], -1, &trc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                SelectObject(dc, of);
            }

            SetDIBitsToDevice(dc, wrc.left, wrc.top, m_wheel_dib_size, m_wheel_dib_size,
                              0, 0, 0, m_wheel_dib_size, m_wheel_dib.data(), &bmi, DIB_RGB_COLORS);

            // Puck vector & handle
            const int cx = (wrc.left + wrc.right) / 2;
            const int cy = (wrc.top + wrc.bottom) / 2;
            const float rad = static_cast<float>(dia) * 0.5f - 2.0f;
            const int px = cx + static_cast<int>(std::lround(ws[i]->dx * rad));
            const int py = cy + static_cast<int>(std::lround(ws[i]->dy * rad));

            if (std::abs(ws[i]->dx) > 1e-3f || std::abs(ws[i]->dy) > 1e-3f) {
                draw_line(dc, cx, cy, px, py, RGB(230, 236, 246), PS_SOLID, 1);
            }

            float hue = std::atan2(-ws[i]->dy, ws[i]->dx) / (2.0f * kPi);
            if (hue < 0.0f) hue += 1.0f;
            const float mag = std::min(1.0f, std::sqrt(ws[i]->dx * ws[i]->dx + ws[i]->dy * ws[i]->dy));
            float hr = 1.0f, hg = 1.0f, hb = 1.0f;
            hsv_to_rgb_f(hue, mag, 0.92f, hr, hg, hb);
            const COLORREF puck_col = RGB(to_u8(hr), to_u8(hg), to_u8(hb));

            const int pr = sc_px(5, dpi);
            HBRUSH br = CreateSolidBrush(puck_col);
            HPEN   pn = CreatePen(PS_SOLID, (std::max)(2, sc_px(2, dpi)), RGB(255, 255, 255));
            HGDIOBJ ob = SelectObject(dc, br);
            HGDIOBJ op = SelectObject(dc, pn);
            Ellipse(dc, px - pr, py - pr, px + pr + 1, py + pr + 1);
            SelectObject(dc, op);
            SelectObject(dc, ob);
            if (pn) DeleteObject(pn);
            if (br) DeleteObject(br);

            // Dedicated Luminance slider bar beneath wheel
            const RECT& lrc = lay.wheel_luma_rc[i];
            fill_rect_solid(dc, lrc, kColPlotBg);
            draw_frame(dc, lrc, kColBorder);

            const int mid_x = (lrc.left + lrc.right) / 2;
            const int lw    = (std::max)(static_cast<int>(lrc.right - lrc.left) - 4, 2);
            const int tx    = lrc.left + 2 + static_cast<int>(std::lround((ws[i]->luma * 0.5f + 0.5f) * static_cast<float>(lw)));
            if (std::abs(ws[i]->luma) > 1e-3f) {
                RECT fill_r{ (std::min)(mid_x, tx), lrc.top + 2, (std::max)(mid_x, tx), lrc.bottom - 2 };
                fill_rect_solid(dc, fill_r, kColCyan);
            }
            draw_line(dc, mid_x, lrc.top + 1, mid_x, lrc.bottom - 1, kColDiag);
            RECT thumb{ tx - sc_px(2, dpi), lrc.top + 1, tx + sc_px(2, dpi) + 1, lrc.bottom - 1 };
            fill_rect_solid(dc, thumb, RGB(240, 245, 252));
        }
    }

    // 4 Fine horizontal sliders: Contrast, Saturation, Temp, Tint
    const wchar_t* s_names[4] = { tr(L"Contrast"), tr(L"Saturation"), tr(L"Temp"), tr(L"Tint") };
    const float    s_vals[4]  = { data.contrast, data.saturation, data.temp, data.tint };
    const COLORREF s_pos[4]   = { kColCyan, kColGreen, RGB(245, 166, 68), RGB(74, 222, 128) };
    const COLORREF s_neg[4]   = { kColCyan, RGB(148, 163, 184), RGB(76, 158, 250), RGB(224, 98, 224) };

    for (int i = 0; i < 4; ++i) {
        const RECT& row = lay.slider_row[i];
        const RECT& trk = lay.slider_rc[i];
        if (trk.right <= trk.left + 8) continue;

        HGDIOBJ of = SelectObject(dc, m_font_ui);
        SetTextColor(dc, kColText);
        RECT lrc{ row.left, row.top, trk.left - sc_px(4, dpi), row.bottom };
        DrawTextW(dc, s_names[i], -1, &lrc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        fill_rect_solid(dc, trk, kColPlotBg);
        draw_frame(dc, trk, kColBorder);

        const int mid_x = (trk.left + trk.right) / 2;
        const int tw    = (std::max)(static_cast<int>(trk.right - trk.left) - 4, 2);
        const int tx    = trk.left + 2 + static_cast<int>(std::lround((s_vals[i] * 0.5f + 0.5f) * static_cast<float>(tw)));
        if (std::abs(s_vals[i]) > 1e-3f) {
            RECT fr{ (std::min)(mid_x, tx), trk.top + 2, (std::max)(mid_x, tx), trk.bottom - 2 };
            fill_rect_solid(dc, fr, (s_vals[i] >= 0.0f) ? s_pos[i] : s_neg[i]);
        }
        draw_line(dc, mid_x, trk.top + 1, mid_x, trk.bottom - 1, kColDiag);
        RECT thumb{ tx - sc_px(3, dpi), trk.top, tx + sc_px(3, dpi) + 1, trk.bottom };
        fill_rect_solid(dc, thumb, RGB(240, 245, 252));

        SelectObject(dc, m_font_mono);
        SetTextColor(dc, std::abs(s_vals[i]) > 1e-3f ? kColText : kColMuted);
        wchar_t vbuf[24];
        std::swprintf(vbuf, 24, L"%+.2f", static_cast<double>(s_vals[i]));
        RECT vrc{ trk.right + sc_px(4, dpi), row.top, row.right, row.bottom };
        DrawTextW(dc, vbuf, -1, &vrc, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        SelectObject(dc, of);
    }
}

void GradeDockWindow::on_paint(HWND hwnd) {
    PAINTSTRUCT ps{};
    HDC hdc = BeginPaint(hwnd, &ps);
    if (!hdc) return;

    RECT rc{};
    GetClientRect(hwnd, &rc);
    const int W = (std::max)(static_cast<int>(rc.right - rc.left), 1);
    const int H = (std::max)(static_cast<int>(rc.bottom - rc.top), 1);

    HDC     mem_dc  = CreateCompatibleDC(hdc);
    HBITMAP mem_bmp = CreateCompatibleBitmap(hdc, W, H);
    if (!mem_dc || !mem_bmp) {
        if (mem_bmp) DeleteObject(mem_bmp);
        if (mem_dc)  DeleteDC(mem_dc);
        EndPaint(hwnd, &ps);
        return;
    }

    HGDIOBJ old_bmp = SelectObject(mem_dc, mem_bmp);
    SetBkMode(mem_dc, TRANSPARENT);

    const float dpi = query_dpi_scale(hwnd);
    ensure_fonts(dpi);

    fill_rect_solid(mem_dc, rc, kColBg);

    const int slot = active_slot();
    const GradeSlotData  data  = g_grade_store ? g_grade_store->get_slot_data(slot) : GradeSlotData{};
    const BakedGradeSlot baked = g_grade_store ? g_grade_store->get_baked(slot)     : BakedGradeSlot{};
    const ScopeSnapshot  snap  = g_gpu_engine  ? g_gpu_engine->latest_scopes()      : ScopeSnapshot{};
    m_last_hist_seq = snap.frame_seq;

    const Layout lay = compute_layout(W, H, dpi);
    draw_top_bar(mem_dc, lay, baked, dpi);
    if (lay.show_curves) draw_curves_panel(mem_dc, lay, data, baked, snap, dpi);
    if (lay.show_wheels) draw_wheels_panel(mem_dc, lay, data, dpi);

    // Footer status
    {
        HGDIOBJ of = SelectObject(mem_dc, m_font_mono);
        const uint64_t now_ms = GetTickCount64();
        const bool show_msg = (!m_status_msg.empty() && now_ms < m_status_expire_ms);
        SetTextColor(mem_dc, show_msg ? kColGreen : kColMuted);
        wchar_t status[180];
        if (show_msg) {
            wcsncpy_s(status, m_status_msg.c_str(), _TRUNCATE);
        } else {
            std::swprintf(status, 180,
                          L"Slot %d | v%llu | %ls | L-Drag: Edit  R-Click/Dbl: Delete or Reset",
                          slot + 1,
                          static_cast<unsigned long long>(baked.version),
                          baked.active ? L"ACTIVE" : L"NEUTRAL");
        }
        RECT fr = lay.footer;
        DrawTextW(mem_dc, status, -1, &fr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        SelectObject(mem_dc, of);
    }

    BitBlt(hdc, 0, 0, W, H, mem_dc, 0, 0, SRCCOPY);
    SelectObject(mem_dc, old_bmp);
    DeleteObject(mem_bmp);
    DeleteDC(mem_dc);
    EndPaint(hwnd, &ps);
}

void GradeDockWindow::do_export_cube(HWND hwnd) {
    if (!g_grade_store) return;
    const int slot = active_slot();

    wchar_t file_buf[MAX_PATH]{};
    std::swprintf(file_buf, MAX_PATH, L"Aul2Box_Grade_Slot%d.cube", slot + 1);

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner   = hwnd;
    ofn.lpstrFilter = L"Adobe 3D LUT (*.cube)\0*.cube\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile   = file_buf;
    ofn.nMaxFile    = MAX_PATH;
    ofn.lpstrDefExt = L"cube";
    ofn.Flags       = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

    if (GetSaveFileNameW(&ofn)) {
        if (g_grade_store->export_cube_lut(slot, file_buf, 33)) {
            m_status_msg = std::wstring(L"Exported 33x33x33 .cube: ") + file_buf;
            m_status_expire_ms = GetTickCount64() + 5000ULL;
        } else {
            m_status_msg = L"Failed to write .cube file";
            m_status_expire_ms = GetTickCount64() + 4000ULL;
        }
        request_repaint();
    }
}

void GradeDockWindow::update_drag(int x, int y, const Layout& lay) {
    if (!g_grade_store || m_drag_target == DragTarget::None) return;
    const int slot = active_slot();
    GradeSlotData data = g_grade_store->get_slot_data(slot);

    if (m_drag_target == DragTarget::CurvePoint) {
        auto& pts = data.curves[static_cast<size_t>(m_active_ch)];
        if (m_drag_pt_idx < 0 || m_drag_pt_idx >= static_cast<int>(pts.size())) return;
        const RECT& plot = lay.curve_plot;
        const int pw = (std::max)(static_cast<int>(plot.right - plot.left) - 1, 1);
        const int ph = (std::max)(static_cast<int>(plot.bottom - plot.top) - 1, 1);
        const float nx = std::clamp(static_cast<float>(x - plot.left) / static_cast<float>(pw), 0.0f, 1.0f);
        const float ny = std::clamp(1.0f - static_cast<float>(y - plot.top) / static_cast<float>(ph), 0.0f, 1.0f);

        const size_t idx = static_cast<size_t>(m_drag_pt_idx);
        if (idx == 0) {
            pts[idx].x = 0.0f;
            pts[idx].y = ny;
        } else if (idx + 1 == pts.size()) {
            pts[idx].x = 1.0f;
            pts[idx].y = ny;
        } else {
            const float lo = pts[idx - 1].x + 0.015f;
            const float hi = pts[idx + 1].x - 0.015f;
            pts[idx].x = std::clamp(nx, lo, (std::max)(lo, hi));
            pts[idx].y = ny;
        }
        g_grade_store->set_slot_data(slot, data, true);
        notify_grade_changed(false);
        return;
    }

    auto set_wheel_from_xy = [&](int w_idx, WheelState& w) {
        const RECT& rc = lay.wheel_rc[w_idx];
        const float cx  = static_cast<float>(rc.left + rc.right) * 0.5f;
        const float cy  = static_cast<float>(rc.top + rc.bottom) * 0.5f;
        const float rad = (std::max)(static_cast<float>(rc.right - rc.left) * 0.5f - 2.0f, 4.0f);
        float dx = (static_cast<float>(x) - cx) / rad;
        float dy = (static_cast<float>(y) - cy) / rad;
        const float r2 = dx * dx + dy * dy;
        if (r2 > 1.0f) {
            const float inv = 1.0f / std::sqrt(r2);
            dx *= inv;
            dy *= inv;
        }
        w.dx = dx;
        w.dy = dy;
    };

    auto slider_norm = [&](const RECT& trk) -> float {
        const float tw = (std::max)(static_cast<float>(trk.right - trk.left - 4), 2.0f);
        const float t  = std::clamp((static_cast<float>(x - trk.left - 2)) / tw, 0.0f, 1.0f);
        return t * 2.0f - 1.0f;
    };

    switch (m_drag_target) {
        case DragTarget::WheelLift:        set_wheel_from_xy(0, data.lift);  break;
        case DragTarget::WheelGamma:       set_wheel_from_xy(1, data.gamma); break;
        case DragTarget::WheelGain:        set_wheel_from_xy(2, data.gain);  break;
        case DragTarget::LumaLift:         data.lift.luma  = slider_norm(lay.wheel_luma_rc[0]); break;
        case DragTarget::LumaGamma:        data.gamma.luma = slider_norm(lay.wheel_luma_rc[1]); break;
        case DragTarget::LumaGain:         data.gain.luma  = slider_norm(lay.wheel_luma_rc[2]); break;
        case DragTarget::SliderContrast:   data.contrast   = slider_norm(lay.slider_rc[0]); break;
        case DragTarget::SliderSaturation: data.saturation = slider_norm(lay.slider_rc[1]); break;
        case DragTarget::SliderTemp:       data.temp       = slider_norm(lay.slider_rc[2]); break;
        case DragTarget::SliderTint:       data.tint       = slider_norm(lay.slider_rc[3]); break;
        default: return;
    }

    g_grade_store->set_slot_data(slot, data, true);
    notify_grade_changed(false);
}

void GradeDockWindow::on_lbutton_down(HWND hwnd, int x, int y) {
    if (!g_grade_store) return;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    const float dpi = query_dpi_scale(hwnd);
    const Layout lay = compute_layout(rc.right - rc.left, rc.bottom - rc.top, dpi);

    // Top bar interactions
    if (pt_in_rect(x, y, lay.btn_slot_prev)) {
        set_active_slot((active_slot() + kGradeSlotCount - 1) % kGradeSlotCount);
        return;
    }
    if (pt_in_rect(x, y, lay.btn_slot_next)) {
        set_active_slot((active_slot() + 1) % kGradeSlotCount);
        return;
    }
    for (int i = 0; i < 3; ++i) {
        if (pt_in_rect(x, y, lay.btn_mode[i])) {
            set_view_mode(i);
            return;
        }
    }
    if (pt_in_rect(x, y, lay.btn_reset)) {
        g_grade_store->reset_slot(active_slot());
        m_status_msg = L"Slot reset to neutral";
        m_status_expire_ms = GetTickCount64() + 2500ULL;
        notify_grade_changed(true);
        return;
    }
    if (pt_in_rect(x, y, lay.btn_export)) {
        do_export_cube(hwnd);
        return;
    }

    // Curves panel interactions
    if (lay.show_curves) {
        for (int i = 0; i < 4; ++i) {
            if (pt_in_rect(x, y, lay.btn_ch[i])) {
                m_active_ch = i;
                m_hover_pt_idx = -1;
                request_repaint();
                return;
            }
        }
        if (pt_in_rect(x, y, lay.btn_reset_ch)) {
            g_grade_store->reset_slot_channel(active_slot(), m_active_ch);
            notify_grade_changed(true);
            return;
        }
        if (pt_in_rect(x, y, lay.curve_plot)) {
            const int slot = active_slot();
            GradeSlotData data = g_grade_store->get_slot_data(slot);
            auto& pts = data.curves[static_cast<size_t>(m_active_ch)];

            const RECT& plot = lay.curve_plot;
            const int pw = (std::max)(static_cast<int>(plot.right - plot.left) - 1, 1);
            const int ph = (std::max)(static_cast<int>(plot.bottom - plot.top) - 1, 1);
            const int hit_r = sc_px(11, dpi);

            int best_idx = -1;
            int best_d2  = hit_r * hit_r;
            for (size_t i = 0; i < pts.size(); ++i) {
                const int px = plot.left + static_cast<int>(std::lround(pts[i].x * static_cast<float>(pw)));
                const int py = plot.bottom - 1 - static_cast<int>(std::lround(pts[i].y * static_cast<float>(ph)));
                const int dx = x - px;
                const int dy = y - py;
                const int d2 = dx * dx + dy * dy;
                if (d2 <= best_d2) {
                    best_d2  = d2;
                    best_idx = static_cast<int>(i);
                }
            }

            if (best_idx >= 0) {
                m_drag_target = DragTarget::CurvePoint;
                m_drag_pt_idx = best_idx;
                SetCapture(hwnd);
                update_drag(x, y, lay);
                return;
            }

            // Insert new control point (up to 16) and start dragging immediately
            if (static_cast<int>(pts.size()) < kMaxCurvePoints) {
                const float nx = std::clamp(static_cast<float>(x - plot.left) / static_cast<float>(pw), 0.015f, 0.985f);
                const float ny = std::clamp(1.0f - static_cast<float>(y - plot.top) / static_cast<float>(ph), 0.0f, 1.0f);
                bool too_close = false;
                for (const auto& pt : pts) {
                    if (std::abs(pt.x - nx) < 0.015f) { too_close = true; break; }
                }
                if (!too_close) {
                    pts.push_back({ nx, ny });
                    std::sort(pts.begin(), pts.end(), [](const CurvePoint& a, const CurvePoint& b) { return a.x < b.x; });
                    int inserted_idx = -1;
                    for (size_t i = 0; i < pts.size(); ++i) {
                        if (std::abs(pts[i].x - nx) < 1e-4f) { inserted_idx = static_cast<int>(i); break; }
                    }
                    g_grade_store->set_slot_data(slot, data, true);
                    m_drag_target = DragTarget::CurvePoint;
                    m_drag_pt_idx = inserted_idx;
                    SetCapture(hwnd);
                    notify_grade_changed(false);
                }
            }
            return;
        }
    }

    // Wheels & sliders interactions
    if (lay.show_wheels) {
        static const DragTarget kWheelTargets[3] = { DragTarget::WheelLift, DragTarget::WheelGamma, DragTarget::WheelGain };
        static const DragTarget kLumaTargets[3]  = { DragTarget::LumaLift,  DragTarget::LumaGamma,  DragTarget::LumaGain };
        for (int i = 0; i < 3; ++i) {
            if (pt_in_rect(x, y, lay.wheel_rc[i])) {
                const float cx  = static_cast<float>(lay.wheel_rc[i].left + lay.wheel_rc[i].right) * 0.5f;
                const float cy  = static_cast<float>(lay.wheel_rc[i].top + lay.wheel_rc[i].bottom) * 0.5f;
                const float rad = static_cast<float>(lay.wheel_rc[i].right - lay.wheel_rc[i].left) * 0.5f + 4.0f;
                const float dx = static_cast<float>(x) - cx;
                const float dy = static_cast<float>(y) - cy;
                if (dx * dx + dy * dy <= rad * rad) {
                    m_drag_target = kWheelTargets[i];
                    SetCapture(hwnd);
                    update_drag(x, y, lay);
                    return;
                }
            }
            if (pt_in_rect(x, y, lay.wheel_luma_rc[i])) {
                m_drag_target = kLumaTargets[i];
                SetCapture(hwnd);
                update_drag(x, y, lay);
                return;
            }
        }

        static const DragTarget kSliderTargets[4] = {
            DragTarget::SliderContrast, DragTarget::SliderSaturation, DragTarget::SliderTemp, DragTarget::SliderTint
        };
        for (int i = 0; i < 4; ++i) {
            if (pt_in_rect(x, y, lay.slider_row[i])) {
                m_drag_target = kSliderTargets[i];
                SetCapture(hwnd);
                update_drag(x, y, lay);
                return;
            }
        }
    }
}

void GradeDockWindow::on_rbutton_down(HWND hwnd, int x, int y) {
    if (!g_grade_store) return;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    const float dpi = query_dpi_scale(hwnd);
    const Layout lay = compute_layout(rc.right - rc.left, rc.bottom - rc.top, dpi);
    const int slot = active_slot();
    GradeSlotData data = g_grade_store->get_slot_data(slot);

    // Right-click interior curve point -> delete; endpoint -> reset Y
    if (lay.show_curves && pt_in_rect(x, y, lay.curve_plot)) {
        auto& pts = data.curves[static_cast<size_t>(m_active_ch)];
        const RECT& plot = lay.curve_plot;
        const int pw = (std::max)(static_cast<int>(plot.right - plot.left) - 1, 1);
        const int ph = (std::max)(static_cast<int>(plot.bottom - plot.top) - 1, 1);
        const int hit_r = sc_px(12, dpi);
        int best_idx = -1;
        int best_d2  = hit_r * hit_r;
        for (size_t i = 0; i < pts.size(); ++i) {
            const int px = plot.left + static_cast<int>(std::lround(pts[i].x * static_cast<float>(pw)));
            const int py = plot.bottom - 1 - static_cast<int>(std::lround(pts[i].y * static_cast<float>(ph)));
            const int dx = x - px;
            const int dy = y - py;
            const int d2 = dx * dx + dy * dy;
            if (d2 <= best_d2) { best_d2 = d2; best_idx = static_cast<int>(i); }
        }
        if (best_idx > 0 && best_idx + 1 < static_cast<int>(pts.size())) {
            pts.erase(pts.begin() + best_idx);
            m_hover_pt_idx = -1;
            g_grade_store->set_slot_data(slot, data, true);
            notify_grade_changed(true);
            return;
        }
        if (best_idx == 0) {
            pts.front().y = 0.0f;
            g_grade_store->set_slot_data(slot, data, true);
            notify_grade_changed(true);
            return;
        }
        if (best_idx >= 0 && best_idx + 1 == static_cast<int>(pts.size())) {
            pts.back().y = 1.0f;
            g_grade_store->set_slot_data(slot, data, true);
            notify_grade_changed(true);
            return;
        }
    }

    // Right-click any wheel, luma bar, or slider -> reset that single control to neutral
    if (lay.show_wheels) {
        WheelState* ws[3] = { &data.lift, &data.gamma, &data.gain };
        for (int i = 0; i < 3; ++i) {
            if (pt_in_rect(x, y, lay.wheel_rc[i])) {
                ws[i]->dx = 0.0f;
                ws[i]->dy = 0.0f;
                g_grade_store->set_slot_data(slot, data, true);
                notify_grade_changed(true);
                return;
            }
            if (pt_in_rect(x, y, lay.wheel_luma_rc[i])) {
                ws[i]->luma = 0.0f;
                g_grade_store->set_slot_data(slot, data, true);
                notify_grade_changed(true);
                return;
            }
        }
        float* sliders[4] = { &data.contrast, &data.saturation, &data.temp, &data.tint };
        for (int i = 0; i < 4; ++i) {
            if (pt_in_rect(x, y, lay.slider_row[i])) {
                *sliders[i] = 0.0f;
                g_grade_store->set_slot_data(slot, data, true);
                notify_grade_changed(true);
                return;
            }
        }
    }
}

void GradeDockWindow::on_lbutton_dblclk(HWND hwnd, int x, int y) {
    // Double-click behaves identically to right-click for deleting curve points and resetting wheels/sliders
    on_rbutton_down(hwnd, x, y);
}

void GradeDockWindow::on_mouse_move(HWND hwnd, int x, int y) {
    RECT rc{};
    GetClientRect(hwnd, &rc);
    const float dpi = query_dpi_scale(hwnd);
    const Layout lay = compute_layout(rc.right - rc.left, rc.bottom - rc.top, dpi);

    if (m_drag_target != DragTarget::None) {
        update_drag(x, y, lay);
        return;
    }

    if (lay.show_curves && pt_in_rect(x, y, lay.curve_plot) && g_grade_store) {
        const RECT& plot = lay.curve_plot;
        const int pw = (std::max)(static_cast<int>(plot.right - plot.left) - 1, 1);
        const int ph = (std::max)(static_cast<int>(plot.bottom - plot.top) - 1, 1);
        m_cursor_in_curve = true;
        m_cursor_in_x = std::clamp(static_cast<float>(x - plot.left) / static_cast<float>(pw), 0.0f, 1.0f);
        m_cursor_in_y = std::clamp(1.0f - static_cast<float>(y - plot.top) / static_cast<float>(ph), 0.0f, 1.0f);

        const GradeSlotData data = g_grade_store->get_slot_data(active_slot());
        const auto& pts = data.curves[static_cast<size_t>(m_active_ch)];
        const int hit_r = sc_px(11, dpi);
        int best_idx = -1;
        int best_d2  = hit_r * hit_r;
        for (size_t i = 0; i < pts.size(); ++i) {
            const int px = plot.left + static_cast<int>(std::lround(pts[i].x * static_cast<float>(pw)));
            const int py = plot.bottom - 1 - static_cast<int>(std::lround(pts[i].y * static_cast<float>(ph)));
            const int dx = x - px;
            const int dy = y - py;
            const int d2 = dx * dx + dy * dy;
            if (d2 <= best_d2) { best_d2 = d2; best_idx = static_cast<int>(i); }
        }
        m_hover_pt_idx = best_idx;
        request_repaint();
    } else if (m_cursor_in_curve || m_hover_pt_idx >= 0) {
        m_cursor_in_curve = false;
        m_hover_pt_idx = -1;
        request_repaint();
    }
}

void GradeDockWindow::on_lbutton_up(HWND hwnd) {
    if (m_drag_target != DragTarget::None) {
        m_drag_target = DragTarget::None;
        m_drag_pt_idx = -1;
        if (GetCapture() == hwnd) {
            ReleaseCapture();
        }
        notify_grade_changed(true);
    }
}

void GradeDockWindow::on_mouse_wheel(HWND hwnd, int delta, int x, int y) {
    POINT pt{ x, y };
    ScreenToClient(hwnd, &pt);
    RECT rc{};
    GetClientRect(hwnd, &rc);
    const Layout lay = compute_layout(rc.right - rc.left, rc.bottom - rc.top, query_dpi_scale(hwnd));
    if (pt_in_rect(pt.x, pt.y, lay.top_bar)) {
        const int step = (delta > 0) ? -1 : 1;
        set_active_slot((active_slot() + kGradeSlotCount + step) % kGradeSlotCount);
    }
}

LRESULT CALLBACK GradeDockWindow::static_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    try {
        GradeDockWindow* self = nullptr;
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = static_cast<GradeDockWindow*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        } else {
            self = reinterpret_cast<GradeDockWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        }
        if (self) {
            return self->handle_message(hwnd, msg, wp, lp);
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    } catch (...) {
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

LRESULT GradeDockWindow::handle_message(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;

        case WM_SIZE:
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;

        case WM_TIMER:
            if (wp == kTimerId && IsWindowVisible(hwnd) && !IsIconic(hwnd)) {
                bool need_repaint = false;
                if (g_gpu_engine) {
                    const ScopeSnapshot snap = g_gpu_engine->latest_scopes();
                    if (snap.valid && snap.frame_seq != m_last_hist_seq) {
                        need_repaint = true;
                    }
                }
                if (!m_status_msg.empty() && GetTickCount64() >= m_status_expire_ms) {
                    m_status_msg.clear();
                    need_repaint = true;
                }
                if (need_repaint) {
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return 0;

        case WM_LBUTTONDOWN:
            on_lbutton_down(hwnd, GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            return 0;

        case WM_LBUTTONDBLCLK:
            on_lbutton_dblclk(hwnd, GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            return 0;

        case WM_RBUTTONDOWN:
            on_rbutton_down(hwnd, GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            return 0;

        case WM_MOUSEMOVE:
            on_mouse_move(hwnd, GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            return 0;

        case WM_LBUTTONUP:
            on_lbutton_up(hwnd);
            return 0;

        case WM_CAPTURECHANGED:
            m_drag_target = DragTarget::None;
            m_drag_pt_idx = -1;
            return 0;

        case WM_MOUSEWHEEL:
            on_mouse_wheel(hwnd, GET_WHEEL_DELTA_WPARAM(wp), GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            return 0;

        case WM_PAINT:
            on_paint(hwnd);
            return 0;

        case kMsgDestroyPanel:
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            KillTimer(hwnd, kTimerId);
            if (g_grade_store) {
                g_grade_store->save_if_dirty();
            }
            return 0;

        case WM_NCDESTROY:
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            m_hwnd = nullptr;
            return DefWindowProcW(hwnd, msg, wp, lp);
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace scio
