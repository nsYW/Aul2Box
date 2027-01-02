#include "scope_window.hpp"
#include "gpu_engine.hpp"

namespace scio {

namespace {

constexpr COLORREF kColBg      = RGB(16, 19, 26);
constexpr COLORREF kColCard    = RGB(24, 29, 40);
constexpr COLORREF kColPlotBg  = RGB(10, 12, 17);
constexpr COLORREF kColBorder  = RGB(48, 58, 76);
constexpr COLORREF kColGrid    = RGB(36, 45, 62);
constexpr COLORREF kColGrid100 = RGB(96, 114, 140);
constexpr COLORREF kColText    = RGB(230, 236, 246);
constexpr COLORREF kColMuted   = RGB(144, 158, 178);
constexpr COLORREF kColCyan    = RGB(56, 189, 248);
constexpr COLORREF kColGreen   = RGB(52, 211, 153);
constexpr COLORREF kColAmber   = RGB(245, 158, 11);
constexpr COLORREF kColRed     = RGB(239, 68, 68);
constexpr COLORREF kColSkin    = RGB(232, 168, 124);

void fill_rect_solid(HDC dc, const RECT& rc, COLORREF col) noexcept {
    HBRUSH br = CreateSolidBrush(col);
    if (br) {
        FillRect(dc, &rc, br);
        DeleteObject(br);
    }
}

void draw_frame(HDC dc, const RECT& rc, COLORREF col) noexcept {
    HPEN pen = CreatePen(PS_SOLID, 1, col);
    if (!pen) return;
    HGDIOBJ op = SelectObject(dc, pen);
    HGDIOBJ ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
    Rectangle(dc, rc.left, rc.top, rc.right, rc.bottom);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(pen);
}

void draw_line(HDC dc, int x0, int y0, int x1, int y1, COLORREF col, int style = PS_SOLID, int width = 1) noexcept {
    HPEN pen = CreatePen(style, width, col);
    if (!pen) return;
    HGDIOBJ op = SelectObject(dc, pen);
    MoveToEx(dc, x0, y0, nullptr);
    LineTo(dc, x1, y1);
    SelectObject(dc, op);
    DeleteObject(pen);
}

uint32_t pack_bgra(uint8_t r, uint8_t g, uint8_t b) noexcept {
    return (0xFFu << 24) | (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
}

uint8_t to_u8(float v) noexcept {
    return static_cast<uint8_t>(std::clamp(std::lround(static_cast<double>(clamp_f(v, 0.0f, 1.0f)) * 255.0), 0L, 255L));
}

void blit_dib_bottom_up(HDC dc, const RECT& dst, const uint32_t* bgra, int src_w, int src_h) noexcept {
    if (!bgra || src_w <= 0 || src_h <= 0) return;
    const int dw = dst.right - dst.left;
    const int dh = dst.bottom - dst.top;
    if (dw <= 0 || dh <= 0) return;

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth       = src_w;
    bmi.bmiHeader.biHeight      = src_h;
    bmi.bmiHeader.biPlanes      = 1;
    bmi.bmiHeader.biBitCount    = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    SetStretchBltMode(dc, COLORONCOLOR);
    StretchDIBits(dc, dst.left, dst.top, dw, dh, 0, 0, src_w, src_h, bgra, &bmi, DIB_RGB_COLORS, SRCCOPY);
}

float log_density(uint32_t cnt, uint32_t max_cnt) noexcept {
    if (cnt == 0u || max_cnt == 0u) return 0.0f;
    const float num = std::log2(1.0f + static_cast<float>(cnt) * 6.0f);
    const float den = std::log2(1.0f + static_cast<float>(max_cnt) * 6.0f);
    return (den > 1e-5f) ? std::clamp(num / den, 0.0f, 1.0f) : 0.0f;
}

}

float ScopeDockWindow::query_dpi_scale(HWND hwnd) const noexcept {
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

void ScopeDockWindow::ensure_fonts(float dpi_scale) {
    if (m_font_title && std::abs(m_cached_dpi - dpi_scale) < 0.05f) return;

    auto mk = [&](int pt, int weight, const wchar_t* face) -> HFONT {
        int h = -static_cast<int>(std::lround(static_cast<double>(pt) * dpi_scale));
        return CreateFontW(h, 0, 0, 0, weight, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
    };

    HFONT new_title = mk(14, FW_SEMIBOLD, L"Segoe UI");
    HFONT new_ui    = mk(11, FW_NORMAL,   L"Segoe UI");
    HFONT new_mono  = mk(11, FW_NORMAL,   L"Consolas");

    HFONT old_title = nullptr;
    HFONT old_ui    = nullptr;
    HFONT old_mono  = nullptr;

    if (new_title) { old_title = m_font_title; m_font_title = new_title; }
    if (new_ui) {
        for (HWND b : m_btns) {
            if (b) SendMessageW(b, WM_SETFONT, reinterpret_cast<WPARAM>(new_ui), TRUE);
        }
        old_ui = m_font_ui;
        m_font_ui = new_ui;
    }
    if (new_mono) { old_mono = m_font_mono; m_font_mono = new_mono; }

    if (old_title) DeleteObject(old_title);
    if (old_ui)    DeleteObject(old_ui);
    if (old_mono)  DeleteObject(old_mono);

    if (new_title || new_ui || new_mono) {
        m_cached_dpi = dpi_scale;
    }
}

void ScopeDockWindow::release_fonts() {
    HGDIOBJ fallback_font = GetStockObject(DEFAULT_GUI_FONT);
    for (HWND b : m_btns) {
        if (b && IsWindow(b)) SendMessageW(b, WM_SETFONT, reinterpret_cast<WPARAM>(fallback_font), FALSE);
    }
    if (m_font_title) { DeleteObject(m_font_title); m_font_title = nullptr; }
    if (m_font_ui)    { DeleteObject(m_font_ui);    m_font_ui    = nullptr; }
    if (m_font_mono)  { DeleteObject(m_font_mono);  m_font_mono  = nullptr; }
}

bool ScopeDockWindow::create_and_register(HOST_APP_TABLE* host) {
    if (m_hwnd.load(std::memory_order_acquire)) return true;

    m_hinst = g_dll_module ? g_dll_module : GetModuleHandleW(nullptr);
    m_mode.store(clamp_i(get_project_prefs().scope_mode, kModeQuad, kModeCie), std::memory_order_relaxed);

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = &ScopeDockWindow::static_wnd_proc;
    wc.hInstance     = m_hinst;
    wc.hCursor       = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kWindowClass;

    if (RegisterClassExW(&wc) != 0) {
        m_class_reg = true;
    } else if (GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }

    HWND created = CreateWindowExW(
        0,
        kWindowClass,
        kWindowTitle,
        WS_POPUP | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, 520, 440,
        nullptr,
        nullptr,
        m_hinst,
        this);

    if (!created) {
        if (m_class_reg) {
            UnregisterClassW(kWindowClass, m_hinst);
            m_class_reg = false;
        }
        return false;
    }
    m_hwnd.store(created, std::memory_order_release);

    static const wchar_t* kBtnLabels[5] = { L"Quad", L"Waveform", L"Parade", L"Vector", L"CIE 1931" };
    static const int      kBtnIds[5]    = { kBtnQuadId, kBtnWaveId, kBtnParadeId, kBtnVectorId, kBtnCieId };

    for (int i = 0; i < 5; ++i) {
        m_btns[i] = CreateWindowExW(
            0, L"BUTTON", kBtnLabels[i],
            WS_VISIBLE | WS_CHILD | BS_PUSHBUTTON,
            10 + i * 74, 34, 70, 24,
            created, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kBtnIds[i])), m_hinst, nullptr);
    }

    ensure_fonts(query_dpi_scale(created));
    RECT rc{};
    GetClientRect(created, &rc);
    layout_buttons(rc.right - rc.left, rc.bottom - rc.top);

    SetTimer(created, kTimerId, get_scope_timer_ms(), nullptr);

    if (host && host->register_window_client) {
        host->register_window_client(kWindowTitle, created);
    }
    return true;
}

void ScopeDockWindow::shutdown() {
    HWND hwnd = m_hwnd.exchange(nullptr, std::memory_order_acq_rel);
    if (hwnd && IsWindow(hwnd)) {
        KillTimer(hwnd, kTimerId);
        if (GetWindowThreadProcessId(hwnd, nullptr) == GetCurrentThreadId()) {
            DestroyWindow(hwnd);
        } else {
            SendMessageW(hwnd, kMsgDestroyPanel, 0, 0);
        }
    }
    for (HWND& b : m_btns) b = nullptr;
    release_fonts();
    if (m_class_reg && m_hinst) {
        UnregisterClassW(kWindowClass, m_hinst);
        m_class_reg = false;
    }
}

void ScopeDockWindow::set_mode(int mode) noexcept {
    int clamped = clamp_i(mode, kModeQuad, kModeCie);
    m_mode.store(clamped, std::memory_order_relaxed);
    try {
        update_project_prefs([clamped](ProjectColorPrefs& prefs) {
            prefs.scope_mode = clamped;
        });
    } catch (...) {
    }
}

void ScopeDockWindow::request_repaint() noexcept {
    HWND hwnd = m_hwnd.load(std::memory_order_acquire);
    if (hwnd && IsWindow(hwnd)) {
        InvalidateRect(hwnd, nullptr, FALSE);
    }
}

void ScopeDockWindow::update_refresh_rate(int fps) noexcept {
    const UINT safe_fps = static_cast<UINT>(std::clamp(fps, 10, 60));
    const UINT interval_ms = (std::max)(16u, 1000u / safe_fps);
    HWND hwnd = m_hwnd.load(std::memory_order_acquire);
    if (hwnd && IsWindow(hwnd)) {
        if (GetWindowThreadProcessId(hwnd, nullptr) == GetCurrentThreadId()) {
            SetTimer(hwnd, kTimerId, interval_ms, nullptr);
        } else {
            PostMessageW(hwnd, kMsgUpdateTimer, static_cast<WPARAM>(interval_ms), 0);
        }
    }
}

void ScopeDockWindow::layout_buttons(int client_w, int ) {
    HWND hwnd = m_hwnd.load(std::memory_order_acquire);
    if (!hwnd) return;
    const float dpi = query_dpi_scale(hwnd);
    const int pad   = static_cast<int>(8.0f * dpi);
    const int gap   = static_cast<int>(4.0f * dpi);
    const int top_y = static_cast<int>(34.0f * dpi);
    const int btn_h = static_cast<int>(24.0f * dpi);
    const int avail = (std::max)(client_w - pad * 2 - gap * 4, 200);
    const int bw    = avail / 5;

    for (int i = 0; i < 5; ++i) {
        if (m_btns[i]) {
            const int x = pad + i * (bw + gap);
            const int w = (i == 4) ? (avail - bw * 4) : bw;
            MoveWindow(m_btns[i], x, top_y, w, btn_h, TRUE);
        }
    }
}

LRESULT CALLBACK ScopeDockWindow::static_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    try {
        ScopeDockWindow* self = nullptr;
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = static_cast<ScopeDockWindow*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        } else {
            self = reinterpret_cast<ScopeDockWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        }
        if (self) {
            return self->handle_message(hwnd, msg, wp, lp);
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    } catch (...) {
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

LRESULT ScopeDockWindow::handle_message(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;

        case WM_SIZE:
            layout_buttons(LOWORD(lp), HIWORD(lp));
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;

        case WM_TIMER:
            if (wp == kTimerId && IsWindowVisible(hwnd) && !IsIconic(hwnd)) {
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;

        case WM_COMMAND: {
            const int id = LOWORD(wp);
            if (id >= kBtnQuadId && id <= kBtnCieId) {
                set_mode(id - kBtnQuadId);
                InvalidateRect(hwnd, nullptr, FALSE);
                SetFocus(nullptr);
                return 0;
            }
            break;
        }

        case WM_PAINT:
            on_paint(hwnd);
            return 0;

        case kMsgUpdateTimer: {
            const UINT interval_ms = (std::max)(16u, static_cast<UINT>(wp));
            SetTimer(hwnd, kTimerId, interval_ms, nullptr);
            return 0;
        }

        case kMsgDestroyPanel:
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            KillTimer(hwnd, kTimerId);
            return 0;

        case WM_NCDESTROY:
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            m_hwnd.store(nullptr, std::memory_order_release);
            for (HWND& b : m_btns) b = nullptr;
            return DefWindowProcW(hwnd, msg, wp, lp);
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void ScopeDockWindow::draw_waveform(HDC dc, const RECT& rc, const ScopeSnapshot& snap, float dpi) {
    fill_rect_solid(dc, rc, kColCard);
    draw_frame(dc, rc, kColBorder);

    const int pad = static_cast<int>(6.0f * dpi);
    const int hdr = static_cast<int>(18.0f * dpi);
    RECT plot{ rc.left + pad + static_cast<int>(24.0f * dpi), rc.top + hdr, rc.right - pad, rc.bottom - pad };
    if (plot.right <= plot.left + 8 || plot.bottom <= plot.top + 8) return;

    fill_rect_solid(dc, plot, kColPlotBg);

    std::array<uint32_t, kWaveformW * kWaveformH> dib{};
    uint32_t max_c = 1u;
    for (uint32_t v : snap.waveform) {
        if (v > max_c) max_c = v;
    }
    const float ceil_ire = (std::max)(snap.hdr_ceiling, 1.0f);
    const uint32_t row_100 = static_cast<uint32_t>(std::clamp(std::lround(static_cast<double>(clamp_f(1.0f / ceil_ire, 0.0f, 1.0f)) * 63.0), 0L, 63L));

    for (uint32_t y = 0; y < kWaveformH; ++y) {
        const bool is_hdr = (y > row_100);
        for (uint32_t x = 0; x < kWaveformW; ++x) {
            const uint32_t cnt = snap.waveform[y * kWaveformW + x];
            if (cnt == 0u) {
                dib[y * kWaveformW + x] = pack_bgra(10, 12, 17);
            } else {
                const float t = log_density(cnt, max_c);
                if (is_hdr) {
                    // HDR > 100 IRE warning tint (amber -> bright red)
                    dib[y * kWaveformW + x] = pack_bgra(
                        to_u8(0.65f + 0.35f * t),
                        to_u8(0.42f * (1.0f - 0.55f * t)),
                        to_u8(0.10f));
                } else {
                    dib[y * kWaveformW + x] = pack_bgra(
                        to_u8(0.08f + 0.45f * t * t),
                        to_u8(0.32f + 0.68f * t),
                        to_u8(0.24f + 0.62f * t));
                }
            }
        }
    }
    blit_dib_bottom_up(dc, plot, dib.data(), static_cast<int>(kWaveformW), static_cast<int>(kWaveformH));

    HGDIOBJ of = SelectObject(dc, m_font_mono);
    const float ires[5] = { 0.0f, 0.25f, 0.50f, 0.75f, 1.00f };
    const wchar_t* labels[5] = { L"0", L"25", L"50", L"75", L"100" };
    for (int i = 0; i < 5; ++i) {
        const float frac = ires[i] / ceil_ire;
        if (frac > 1.0f) continue;
        const int py = plot.bottom - 1 - static_cast<int>(frac * static_cast<float>(plot.bottom - plot.top - 2));
        draw_line(dc, plot.left, py, plot.right, py, (i == 4) ? kColGrid100 : kColGrid, (i == 4) ? PS_SOLID : PS_DOT);
        SetTextColor(dc, (i == 4) ? kColAmber : kColMuted);
        RECT lr{ rc.left + 2, py - 7, plot.left - 3, py + 8 };
        DrawTextW(dc, labels[i], -1, &lr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    }

    SetTextColor(dc, kColCyan);
    RECT hr{ rc.left + pad, rc.top + 2, rc.right - pad, rc.top + hdr };
    wchar_t title[96];
    std::swprintf(title, 96, L"Luma Waveform (0-%.0f IRE)", static_cast<double>(ceil_ire * 100.0f));
    DrawTextW(dc, title, -1, &hr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    draw_frame(dc, plot, kColBorder);
    SelectObject(dc, of);
}

void ScopeDockWindow::draw_parade(HDC dc, const RECT& rc, const ScopeSnapshot& snap, float dpi) {
    fill_rect_solid(dc, rc, kColCard);
    draw_frame(dc, rc, kColBorder);

    const int pad = static_cast<int>(6.0f * dpi);
    const int hdr = static_cast<int>(18.0f * dpi);
    RECT plot{ rc.left + pad, rc.top + hdr, rc.right - pad, rc.bottom - pad };
    if (plot.right <= plot.left + 12 || plot.bottom <= plot.top + 8) return;

    const int pw = (plot.right - plot.left) / 3;
    const std::array<uint32_t, kParadeW * kParadeH>* grids[3] = { &snap.parade_r, &snap.parade_g, &snap.parade_b };
    const float ceil_ire = (std::max)(snap.hdr_ceiling, 1.0f);

    uint32_t max_c = 1u;
    for (int ch = 0; ch < 3; ++ch) {
        for (uint32_t v : *grids[ch]) {
            if (v > max_c) max_c = v;
        }
    }

    std::array<uint32_t, kParadeW * kParadeH> dib{};
    for (int ch = 0; ch < 3; ++ch) {
        RECT sub{ plot.left + ch * pw, plot.top, (ch == 2) ? plot.right : (plot.left + (ch + 1) * pw - 2), plot.bottom };
        const auto& grid = *grids[ch];
        for (uint32_t y = 0; y < kParadeH; ++y) {
            for (uint32_t x = 0; x < kParadeW; ++x) {
                const uint32_t cnt = grid[y * kParadeW + x];
                if (cnt == 0u) {
                    dib[y * kParadeW + x] = pack_bgra(10, 12, 17);
                } else {
                    const float t = log_density(cnt, max_c);
                    float r = (ch == 0) ? (0.35f + 0.65f * t) : (0.18f * t * t);
                    float g = (ch == 1) ? (0.35f + 0.65f * t) : (0.18f * t * t);
                    float b = (ch == 2) ? (0.35f + 0.65f * t) : (0.18f * t * t);
                    dib[y * kParadeW + x] = pack_bgra(to_u8(r), to_u8(g), to_u8(b));
                }
            }
        }
        blit_dib_bottom_up(dc, sub, dib.data(), static_cast<int>(kParadeW), static_cast<int>(kParadeH));

        const int y100 = sub.bottom - 1 - static_cast<int>((1.0f / ceil_ire) * static_cast<float>(sub.bottom - sub.top - 2));
        if (y100 > sub.top && y100 < sub.bottom) {
            draw_line(dc, sub.left, y100, sub.right, y100, kColGrid100, PS_DOT);
        }
        draw_frame(dc, sub, kColBorder);
    }

    HGDIOBJ of = SelectObject(dc, m_font_mono);
    SetTextColor(dc, kColCyan);
    RECT hr{ rc.left + pad, rc.top + 2, rc.right - pad, rc.top + hdr };
    wchar_t title[96];
    std::swprintf(title, 96, L"RGB Parade (Max R:%.2f G:%.2f B:%.2f)",
                  static_cast<double>(snap.max_r), static_cast<double>(snap.max_g), static_cast<double>(snap.max_b));
    DrawTextW(dc, title, -1, &hr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    SelectObject(dc, of);
}

void ScopeDockWindow::draw_vectorscope(HDC dc, const RECT& rc, const ScopeSnapshot& snap, float dpi) {
    fill_rect_solid(dc, rc, kColCard);
    draw_frame(dc, rc, kColBorder);

    const int pad = static_cast<int>(6.0f * dpi);
    const int hdr = static_cast<int>(18.0f * dpi);
    const int avail_w = (rc.right - rc.left) - pad * 2;
    const int avail_h = (rc.bottom - rc.top) - hdr - pad;
    const int side = (std::min)(avail_w, avail_h);
    if (side < 16) return;

    const int ox = rc.left + (rc.right - rc.left - side) / 2;
    const int oy = rc.top + hdr + (avail_h - side) / 2;
    RECT plot{ ox, oy, ox + side, oy + side };

    uint32_t max_c = 1u;
    for (uint32_t v : snap.vectorscope) {
        if (v > max_c) max_c = v;
    }

    std::array<uint32_t, kVectorDim * kVectorDim> dib{};
    for (uint32_t y = 0; y < kVectorDim; ++y) {
        const float vy = (static_cast<float>(y) / 63.0f - 0.5f) * 2.0f;
        for (uint32_t x = 0; x < kVectorDim; ++x) {
            const float vx = (static_cast<float>(x) / 63.0f - 0.5f) * 2.0f;
            const uint32_t cnt = snap.vectorscope[y * kVectorDim + x];
            if (cnt == 0u) {
                dib[y * kVectorDim + x] = pack_bgra(10, 12, 17);
            } else {
                const float t = log_density(cnt, max_c);
                const float cb = vx * 0.55f;
                const float cr = vy * 0.55f;
                float r = std::clamp(0.65f + 1.5748f * cr, 0.05f, 1.0f);
                float g = std::clamp(0.65f - 0.1873f * cb - 0.4681f * cr, 0.05f, 1.0f);
                float b = std::clamp(0.65f + 1.8556f * cb, 0.05f, 1.0f);
                const float gain = 0.35f + 0.65f * t;
                dib[y * kVectorDim + x] = pack_bgra(to_u8(r * gain), to_u8(g * gain), to_u8(b * gain));
            }
        }
    }
    blit_dib_bottom_up(dc, plot, dib.data(), static_cast<int>(kVectorDim), static_cast<int>(kVectorDim));

    const int cx = ox + side / 2;
    const int cy = oy + side / 2;
    const int rad = static_cast<int>(side * 0.45f);

    HPEN cpen = CreatePen(PS_SOLID, 1, kColGrid100);
    if (cpen) {
        HGDIOBJ op = SelectObject(dc, cpen);
        HGDIOBJ ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
        Ellipse(dc, cx - rad, cy - rad, cx + rad, cy + rad);
        SelectObject(dc, ob);
        SelectObject(dc, op);
        DeleteObject(cpen);
    }

    draw_line(dc, plot.left, cy, plot.right, cy, kColGrid, PS_DOT);
    draw_line(dc, cx, plot.top, cx, plot.bottom, kColGrid, PS_DOT);

    const int sk_x = cx - static_cast<int>(rad * 0.545f);
    const int sk_y = cy - static_cast<int>(rad * 0.838f);
    draw_line(dc, cx, cy, sk_x, sk_y, kColSkin, PS_SOLID, 1);

    struct Target { const wchar_t* tag; float cb; float cr; COLORREF col; };
    static const Target kTargets[6] = {
        { L"R",  -0.0859f,  0.3750f, RGB(248, 113, 113) },
        { L"Mg",  0.2891f,  0.3406f, RGB(232, 121, 249) },
        { L"B",   0.3750f, -0.0344f, RGB( 96, 165, 250) },
        { L"Cy",  0.0859f, -0.3750f, RGB( 34, 211, 238) },
        { L"G",  -0.2891f, -0.3406f, RGB( 74, 222, 128) },
        { L"Yl", -0.3750f,  0.0344f, RGB(250, 204,  21) },
    };

    HGDIOBJ of = SelectObject(dc, m_font_mono);
    for (const auto& tg : kTargets) {
        const int tx = cx + static_cast<int>((tg.cb / 0.55f) * static_cast<float>(side) * 0.5f);
        const int ty = cy - static_cast<int>((tg.cr / 0.55f) * static_cast<float>(side) * 0.5f);
        RECT box{ tx - 4, ty - 4, tx + 5, ty + 5 };
        draw_frame(dc, box, tg.col);
        SetTextColor(dc, tg.col);
        RECT tr{ tx + 5, ty - 7, tx + 26, ty + 8 };
        DrawTextW(dc, tg.tag, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }

    SetTextColor(dc, kColCyan);
    RECT hr{ rc.left + pad, rc.top + 2, rc.right - pad, rc.top + hdr };
    DrawTextW(dc, snap.use_oklab_vector ? L"Vectorscope (Oklab a/b)" : L"Vectorscope (Rec.709 Cb/Cr)",
              -1, &hr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    draw_frame(dc, plot, kColBorder);
    SelectObject(dc, of);
}

void ScopeDockWindow::draw_cie1931(HDC dc, const RECT& rc, const ScopeSnapshot& snap, float dpi) {
    fill_rect_solid(dc, rc, kColCard);
    draw_frame(dc, rc, kColBorder);

    const int pad = static_cast<int>(6.0f * dpi);
    const int hdr = static_cast<int>(18.0f * dpi);
    const int avail_w = (rc.right - rc.left) - pad * 2;
    const int avail_h = (rc.bottom - rc.top) - hdr - pad;
    const int side = (std::min)(avail_w, avail_h);
    if (side < 16) return;

    const int ox = rc.left + (rc.right - rc.left - side) / 2;
    const int oy = rc.top + hdr + (avail_h - side) / 2;
    RECT plot{ ox, oy, ox + side, oy + side };

    uint32_t max_c = 1u;
    for (uint32_t v : snap.cie1931) {
        if (v > max_c) max_c = v;
    }

    std::array<uint32_t, kCieDim * kCieDim> dib{};
    for (uint32_t iy = 0; iy < kCieDim; ++iy) {
        const float cy = (static_cast<float>(iy) / 63.0f) * 0.90f;
        for (uint32_t ix = 0; ix < kCieDim; ++ix) {
            const float cx = (static_cast<float>(ix) / 63.0f) * 0.80f;
            const uint32_t cnt = snap.cie1931[iy * kCieDim + ix];
            if (cnt == 0u) {
                dib[iy * kCieDim + ix] = pack_bgra(10, 12, 17);
            } else {
                const float t = log_density(cnt, max_c);
                const float Y = 1.0f;
                const float y_safe = (std::max)(cy, 0.02f);
                const float X = (cx / y_safe) * Y;
                const float Z = ((1.0f - cx - cy) / y_safe) * Y;
                float r =  3.24097f * X - 1.53738f * Y - 0.49861f * Z;
                float g = -0.96924f * X + 1.87597f * Y + 0.04156f * Z;
                float b =  0.05563f * X - 0.20398f * Y + 1.05697f * Z;
                r = (std::max)(r, 0.0f); g = (std::max)(g, 0.0f); b = (std::max)(b, 0.0f);
                const float pk = (std::max)(r, (std::max)(g, b));
                if (pk > 1e-4f) { r /= pk; g /= pk; b /= pk; }
                const float gain = 0.35f + 0.65f * t;
                dib[iy * kCieDim + ix] = pack_bgra(to_u8(std::pow(r, 0.5f) * gain),
                                                   to_u8(std::pow(g, 0.5f) * gain),
                                                   to_u8(std::pow(b, 0.5f) * gain));
            }
        }
    }
    blit_dib_bottom_up(dc, plot, dib.data(), static_cast<int>(kCieDim), static_cast<int>(kCieDim));

    auto to_pt = [&](float x, float y) -> POINT {
        POINT pt{};
        pt.x = plot.left + static_cast<int>((x / 0.80f) * static_cast<float>(side));
        pt.y = plot.bottom - 1 - static_cast<int>((y / 0.90f) * static_cast<float>(side));
        return pt;
    };

    auto draw_tri = [&](float rx, float ry, float gx, float gy, float bx, float by, COLORREF col, int style) {
        POINT pR = to_pt(rx, ry);
        POINT pG = to_pt(gx, gy);
        POINT pB = to_pt(bx, by);
        draw_line(dc, pR.x, pR.y, pG.x, pG.y, col, style);
        draw_line(dc, pG.x, pG.y, pB.x, pB.y, col, style);
        draw_line(dc, pB.x, pB.y, pR.x, pR.y, col, style);
    };

    static const float kLocus[][2] = {
        {0.174f, 0.005f}, {0.144f, 0.030f}, {0.091f, 0.133f}, {0.045f, 0.295f},
        {0.008f, 0.538f}, {0.074f, 0.834f}, {0.155f, 0.806f}, {0.302f, 0.692f},
        {0.444f, 0.555f}, {0.575f, 0.424f}, {0.692f, 0.308f}, {0.735f, 0.265f},
        {0.174f, 0.005f}
    };
    for (size_t i = 0; i + 1 < (sizeof(kLocus) / sizeof(kLocus[0])); ++i) {
        POINT p0 = to_pt(kLocus[i][0], kLocus[i][1]);
        POINT p1 = to_pt(kLocus[i + 1][0], kLocus[i + 1][1]);
        draw_line(dc, p0.x, p0.y, p1.x, p1.y, kColGrid100, PS_SOLID);
    }

    draw_tri(0.708f, 0.292f, 0.170f, 0.797f, 0.131f, 0.046f, kColGreen, PS_DOT);
    draw_tri(0.680f, 0.320f, 0.265f, 0.690f, 0.150f, 0.060f, kColAmber, PS_DASH);
    draw_tri(0.640f, 0.330f, 0.300f, 0.600f, 0.150f, 0.060f, kColCyan,  PS_SOLID);

    POINT wp = to_pt(0.3127f, 0.3290f);
    draw_line(dc, wp.x - 4, wp.y, wp.x + 5, wp.y, kColText);
    draw_line(dc, wp.x, wp.y - 4, wp.x, wp.y + 5, kColText);

    HGDIOBJ of = SelectObject(dc, m_font_mono);
    SetTextColor(dc, kColCyan);
    RECT hr{ rc.left + pad, rc.top + 2, rc.right - pad, rc.top + hdr };
    DrawTextW(dc, L"CIE 1931 xy (709 / P3 / 2020)", -1, &hr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    draw_frame(dc, plot, kColBorder);
    SelectObject(dc, of);
}

void ScopeDockWindow::on_paint(HWND hwnd) {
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
    auto sc = [dpi](int px) -> int { return static_cast<int>(std::lround(static_cast<double>(px) * dpi)); };

    fill_rect_solid(mem_dc, rc, kColBg);

    ScopeSnapshot snap = g_gpu_engine ? g_gpu_engine->latest_scopes() : ScopeSnapshot{};

    const int pad = sc(8);
    // 1. Header Bar + HDR > 100% Warning Badge
    {
        HGDIOBJ of = SelectObject(mem_dc, m_font_title);
        SetTextColor(mem_dc, kColText);
        RECT tr{ pad, sc(6), W - sc(168), sc(28) };
        DrawTextW(mem_dc, L"ColorIO GPU Video Scopes", -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        const bool hdr_warn = snap.valid && (snap.hdr_over100_pixels > 0u || snap.max_luma > 1.001f);
        COLORREF badge_col = !snap.valid ? kColBorder : (hdr_warn ? kColAmber : kColGreen);
        RECT br{ W - sc(162), sc(7), W - pad, sc(27) };
        fill_rect_solid(mem_dc, br, badge_col);

        SelectObject(mem_dc, m_font_mono);
        SetTextColor(mem_dc, hdr_warn ? RGB(16, 18, 22) : RGB(12, 16, 22));
        wchar_t badge[80];
        if (!snap.valid) {
            std::swprintf(badge, 80, L"STANDBY");
        } else if (hdr_warn) {
            std::swprintf(badge, 80, L"HDR >100%% (%.2f)", static_cast<double>(snap.max_luma));
        } else {
            std::swprintf(badge, 80, L"SDR OK (%.0f IRE)", static_cast<double>(snap.max_luma * 100.0f));
        }
        DrawTextW(mem_dc, badge, -1, &br, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(mem_dc, of);
    }

    const int content_top = sc(64);
    const int footer_h    = sc(20);
    RECT area{ pad, content_top, W - pad, H - pad - footer_h };

    if (area.right > area.left + 20 && area.bottom > area.top + 20) {
        const int cur_mode = m_mode.load(std::memory_order_relaxed);
        if (cur_mode == kModeQuad) {
            const int mid_x = (area.left + area.right) / 2;
            const int mid_y = (area.top + area.bottom) / 2;
            const int g = sc(4);
            RECT r_tl{ area.left,  area.top,   mid_x - g,  mid_y - g };
            RECT r_tr{ mid_x + g,  area.top,   area.right, mid_y - g };
            RECT r_bl{ area.left,  mid_y + g,  mid_x - g,  area.bottom };
            RECT r_br{ mid_x + g,  mid_y + g,  area.right, area.bottom };
            draw_waveform(mem_dc, r_tl, snap, dpi);
            draw_parade(mem_dc, r_tr, snap, dpi);
            draw_vectorscope(mem_dc, r_bl, snap, dpi);
            draw_cie1931(mem_dc, r_br, snap, dpi);
        } else if (cur_mode == kModeWave) {
            draw_waveform(mem_dc, area, snap, dpi);
        } else if (cur_mode == kModeParade) {
            draw_parade(mem_dc, area, snap, dpi);
        } else if (cur_mode == kModeVector) {
            draw_vectorscope(mem_dc, area, snap, dpi);
        } else {
            draw_cie1931(mem_dc, area, snap, dpi);
        }
    }

    {
        HGDIOBJ of = SelectObject(mem_dc, m_font_mono);
        SetTextColor(mem_dc, kColMuted);
        RECT fr{ pad, H - pad - footer_h + 2, W - pad, H - 2 };
        wchar_t status[160];
        if (snap.valid) {
            const double hdr_pct = (snap.total_pixels > 0u)
                ? (100.0 * static_cast<double>(snap.hdr_over100_pixels) / static_cast<double>(snap.total_pixels))
                : 0.0;
            std::swprintf(status, 160,
                          L"%ux%u | Mean %.1f IRE | Peak %.2f | HDR>100%% %.1f%% | NaN:%u | #%llu",
                          snap.src_width, snap.src_height,
                          snap.mean_luma * 100.0,
                          static_cast<double>(snap.max_luma),
                          hdr_pct,
                          snap.non_finite_pixels,
                          static_cast<unsigned long long>(snap.frame_seq));
        } else {
            std::swprintf(status, 160, L"Attach 'ColorIO GPU Scopes' filter to inspect live HDR frame");
        }
        DrawTextW(mem_dc, status, -1, &fr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        SelectObject(mem_dc, of);
    }

    BitBlt(hdc, 0, 0, W, H, mem_dc, 0, 0, SRCCOPY);
    SelectObject(mem_dc, old_bmp);
    DeleteObject(mem_bmp);
    DeleteDC(mem_dc);
    EndPaint(hwnd, &ps);
}

}
