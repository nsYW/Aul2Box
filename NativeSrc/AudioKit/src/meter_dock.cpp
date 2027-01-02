#include "meter_dock.hpp"
#include "live_bus.hpp"

namespace saudio {

namespace {

constexpr COLORREF kColBg     = RGB(18, 22, 30);
constexpr COLORREF kColCard   = RGB(28, 35, 48);
constexpr COLORREF kColBorder = RGB(48, 62, 84);
constexpr COLORREF kColText   = RGB(234, 240, 250);
constexpr COLORREF kColMuted  = RGB(144, 160, 182);
constexpr COLORREF kColCyan   = RGB(56, 189, 248);
constexpr COLORREF kColGreen  = RGB(34, 197, 94);
constexpr COLORREF kColAmber  = RGB(245, 158, 11);
constexpr COLORREF kColRed    = RGB(239, 68, 68);
constexpr COLORREF kColPurple = RGB(168, 85, 247);

void fill_solid(HDC dc, const RECT& rc, COLORREF col) noexcept {
    HBRUSH br = CreateSolidBrush(col);
    if (br) {
        FillRect(dc, &rc, br);
        DeleteObject(br);
    }
}

void draw_card(HDC dc, const RECT& rc) noexcept {
    fill_solid(dc, rc, kColCard);
    HPEN pen = CreatePen(PS_SOLID, 1, kColBorder);
    HGDIOBJ op = SelectObject(dc, pen);
    HGDIOBJ ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
    Rectangle(dc, rc.left, rc.top, rc.right, rc.bottom);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    if (pen) DeleteObject(pen);
}

void draw_meter_bar(HDC dc, const RECT& rc, double norm01, COLORREF col) noexcept {
    fill_solid(dc, rc, RGB(12, 16, 23));
    const double c = clamp_d(norm01, 0.0, 1.0);
    const int fw = static_cast<int>(static_cast<double>(rc.right - rc.left) * c);
    if (fw > 0) {
        RECT fr = rc;
        fr.right = rc.left + fw;
        fill_solid(dc, fr, col);
    }
}

double lufs_to_norm(double lufs) noexcept {
    return clamp_d((lufs + 60.0) / 60.0, 0.0, 1.0);
}

COLORREF lufs_color(double lufs) noexcept {
    if (lufs > -9.0)  return kColRed;
    if (lufs > -14.0) return kColAmber;
    return kColGreen;
}

} // namespace

float AudioMeterDock::query_dpi_scale(HWND hwnd) const noexcept {
    HDC dc = GetDC(hwnd);
    float scale = 1.0f;
    if (dc) {
        int dpi = GetDeviceCaps(dc, LOGPIXELSX);
        if (dpi > 0) scale = std::clamp(static_cast<float>(dpi) / 96.0f, 0.75f, 3.5f);
        ReleaseDC(hwnd, dc);
    }
    return scale;
}

void AudioMeterDock::ensure_fonts(float dpi_scale) {
    if (m_font_title && std::fabs(m_cached_dpi - dpi_scale) < 0.05f) return;
    auto mk = [&](int pt, int weight, const wchar_t* face) -> HFONT {
        int h = -static_cast<int>(std::lround(static_cast<double>(pt) * dpi_scale));
        return CreateFontW(h, 0, 0, 0, weight, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
    };
    HFONT nt = mk(14, FW_SEMIBOLD, L"Segoe UI");
    HFONT nu = mk(11, FW_NORMAL,   L"Segoe UI");
    HFONT nm = mk(11, FW_NORMAL,   L"Consolas");

    HFONT ot = m_font_title, ou = m_font_ui, om = m_font_mono;
    if (nt) m_font_title = nt;
    if (nu) {
        if (m_btn_reset && IsWindow(m_btn_reset)) {
            SendMessageW(m_btn_reset, WM_SETFONT, reinterpret_cast<WPARAM>(nu), TRUE);
        }
        m_font_ui = nu;
    }
    if (nm) m_font_mono = nm;

    if (nt && ot) DeleteObject(ot);
    if (nu && ou) DeleteObject(ou);
    if (nm && om) DeleteObject(om);
    if (nt || nu || nm) m_cached_dpi = dpi_scale;
}

void AudioMeterDock::release_fonts() {
    HGDIOBJ def_f = GetStockObject(DEFAULT_GUI_FONT);
    if (m_btn_reset && IsWindow(m_btn_reset)) {
        SendMessageW(m_btn_reset, WM_SETFONT, reinterpret_cast<WPARAM>(def_f), FALSE);
    }
    if (m_font_title) { DeleteObject(m_font_title); m_font_title = nullptr; }
    if (m_font_ui)    { DeleteObject(m_font_ui);    m_font_ui    = nullptr; }
    if (m_font_mono)  { DeleteObject(m_font_mono);  m_font_mono  = nullptr; }
}

bool AudioMeterDock::create_and_register(HOST_APP_TABLE* host) {
    if (m_hwnd && IsWindow(m_hwnd)) return true;

    m_hinst = g_dll_module ? g_dll_module : GetModuleHandleW(nullptr);

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = &AudioMeterDock::static_wnd_proc;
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
        0, kWindowClass, kWindowTitle,
        WS_POPUP | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, 380, 420,
        nullptr, nullptr, m_hinst, this);

    if (!m_hwnd) {
        if (m_class_reg) {
            UnregisterClassW(kWindowClass, m_hinst);
            m_class_reg = false;
        }
        return false;
    }

    m_btn_reset = CreateWindowExW(
        0, L"BUTTON", L"Reset LUFS / Peak",
        WS_VISIBLE | WS_CHILD | BS_PUSHBUTTON,
        10, 36, 150, 24,
        m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kBtnResetId)), m_hinst, nullptr);

    ensure_fonts(query_dpi_scale(m_hwnd));
    RECT rc{};
    GetClientRect(m_hwnd, &rc);
    layout_controls(rc.right - rc.left, rc.bottom - rc.top);

    SetTimer(m_hwnd, kTimerId, kTimerMs, nullptr);

    if (host && host->register_window_client) {
        host->register_window_client(kWindowTitle, m_hwnd);
    }
    return true;
}

void AudioMeterDock::shutdown() {
    HWND hwnd = m_hwnd;
    if (hwnd && IsWindow(hwnd)) {
        KillTimer(hwnd, kTimerId);
        if (GetWindowThreadProcessId(hwnd, nullptr) == GetCurrentThreadId()) {
            DestroyWindow(hwnd);
        } else {
            SendMessageW(hwnd, kMsgDestroyPanel, 0, 0);
        }
    }
    m_hwnd      = nullptr;
    m_btn_reset = nullptr;
    release_fonts();
    if (m_class_reg && m_hinst) {
        UnregisterClassW(kWindowClass, m_hinst);
        m_class_reg = false;
    }
}

void AudioMeterDock::layout_controls(int w, int ) {
    if (!m_btn_reset || !IsWindow(m_btn_reset)) return;
    auto sc = [&](int px) { return static_cast<int>(std::lround(static_cast<double>(px) * m_cached_dpi)); };
    const int pad = sc(10);
    const int bw  = sc(138);
    const int bh  = sc(24);
    MoveWindow(m_btn_reset, std::max(pad, w - pad - bw), sc(8), bw, bh, TRUE);
}

LRESULT CALLBACK AudioMeterDock::static_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    AudioMeterDock* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = static_cast<AudioMeterDock*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<AudioMeterDock*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) return self->wnd_proc(hwnd, msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT AudioMeterDock::wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_SIZE:
            layout_controls(LOWORD(lp), HIWORD(lp));
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_TIMER:
            if (wp == kTimerId && IsWindowVisible(hwnd)) {
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_COMMAND:
            if (LOWORD(wp) == kBtnResetId) {
                get_live_bus_hub().reset_peak_hold();
                m_last_bus = make_idle_live_bus();
                m_last_reset_gen = get_live_bus_hub().reset_generation();
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            break;
        case WM_PAINT:
            paint(hwnd);
            return 0;
        case kMsgDestroyPanel:
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            KillTimer(hwnd, kTimerId);
            m_hwnd = nullptr;
            m_btn_reset = nullptr;
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void AudioMeterDock::paint(HWND hwnd) {
    PAINTSTRUCT ps{};
    HDC hdc = BeginPaint(hwnd, &ps);
    if (!hdc) return;

    RECT cr{};
    GetClientRect(hwnd, &cr);
    const int W = std::max(1, static_cast<int>(cr.right - cr.left));
    const int H = std::max(1, static_cast<int>(cr.bottom - cr.top));

    ensure_fonts(query_dpi_scale(hwnd));
    auto sc = [&](int px) { return static_cast<int>(std::lround(static_cast<double>(px) * m_cached_dpi)); };

    HDC mem_dc = CreateCompatibleDC(hdc);
    HBITMAP mem_bmp = CreateCompatibleBitmap(hdc, W, H);
    HGDIOBJ old_bmp = SelectObject(mem_dc, mem_bmp);

    fill_solid(mem_dc, cr, kColBg);
    SetBkMode(mem_dc, TRANSPARENT);

    Aul2AudioLiveBus tmp{};
    const uint64_t cur_gen = get_live_bus_hub().reset_generation();
    if (cur_gen != m_last_reset_gen) {
        m_last_bus       = make_idle_live_bus();
        m_last_reset_gen = cur_gen;
    }
    if (get_live_bus_hub().read_snapshot(tmp)) {
        m_last_bus      = tmp;
        m_has_valid_bus = true;
    } else if (!is_audiokit_enabled()) {
        m_last_bus      = tmp;
        m_has_valid_bus = false;
    }
    const Aul2AudioLiveBus& bus = m_last_bus;

    const int pad = sc(10);
    int y = sc(10);

    // Header
    {
        HGDIOBJ of = SelectObject(mem_dc, m_font_title);
        SetTextColor(mem_dc, kColCyan);
        RECT tr{ pad, y, W - sc(155), y + sc(24) };
        DrawTextW(mem_dc, L"EBU R128 LUFS & Live MIR", -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        SelectObject(mem_dc, of);
        y += sc(32);
    }

    // Card 1: EBU R128 Loudness & True-Peak
    {
        RECT card{ pad, y, W - pad, y + sc(156) };
        draw_card(mem_dc, card);
        HGDIOBJ of = SelectObject(mem_dc, m_font_mono);

        int ry = card.top + sc(8);
        const int bar_h = sc(12);
        const int inner_l = card.left + sc(10);
        const int inner_r = card.right - sc(10);

        auto draw_row = [&](const wchar_t* label, double val, const wchar_t* unit, double norm, COLORREF col) {
            wchar_t txt[96];
            std::swprintf(txt, 96, L"%-12ls %6.1f %ls", label, val, unit);
            SetTextColor(mem_dc, kColText);
            RECT lr{ inner_l, ry, inner_r, ry + sc(16) };
            DrawTextW(mem_dc, txt, -1, &lr, DT_LEFT | DT_SINGLELINE);
            ry += sc(17);
            RECT br{ inner_l, ry, inner_r, ry + bar_h };
            draw_meter_bar(mem_dc, br, norm, col);
            ry += bar_h + sc(6);
        };

        draw_row(L"Momentary",  bus.lufs_momentary, L"LUFS", lufs_to_norm(bus.lufs_momentary), lufs_color(bus.lufs_momentary));
        draw_row(L"Short-Term", bus.lufs_short,     L"LUFS", lufs_to_norm(bus.lufs_short),     lufs_color(bus.lufs_short));
        draw_row(L"Integrated", bus.reserved[0],    L"LUFS", lufs_to_norm(bus.reserved[0]),    lufs_color(bus.reserved[0]));

        const double tp = bus.reserved[1];
        const double tp_hold = bus.reserved[4];
        wchar_t tp_txt[128];
        std::swprintf(tp_txt, 128, L"True-Peak %+.1f dBTP (Hold %+.1f) | GR -%.1f dB | DR %.1f LU",
                      tp, tp_hold, bus.reserved[2], bus.reserved[3]);
        SetTextColor(mem_dc, (tp_hold > -0.1) ? kColRed : kColMuted);
        RECT tr{ inner_l, ry, inner_r, ry + sc(18) };
        DrawTextW(mem_dc, tp_txt, -1, &tr, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);

        SelectObject(mem_dc, of);
        y = card.bottom + sc(10);
    }

    // Card 2: Real-Time Spectral & MIR Telemetry (AudioKit_GetLiveBus)
    if (y + sc(120) < H) {
        RECT card{ pad, y, W - pad, std::min(H - pad, y + sc(150)) };
        draw_card(mem_dc, card);
        HGDIOBJ of = SelectObject(mem_dc, m_font_mono);

        int ry = card.top + sc(8);
        const int inner_l = card.left + sc(10);
        const int inner_r = card.right - sc(10);

        wchar_t mir_hdr[128];
        std::swprintf(mir_hdr, 128, L"BPM %5.1f | Pitch %6.1f Hz | Beat %.2f | Onset %.2f",
                      bus.bpm, bus.pitch_hz, bus.beat, bus.onset);
        SetTextColor(mem_dc, (bus.beat > 0.5f) ? kColGreen : kColCyan);
        RECT hr{ inner_l, ry, inner_r, ry + sc(18) };
        DrawTextW(mem_dc, mir_hdr, -1, &hr, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
        ry += sc(24);

        auto draw_band = [&](const wchar_t* lbl, float val, COLORREF col) {
            SetTextColor(mem_dc, kColMuted);
            RECT lr{ inner_l, ry, inner_l + sc(62), ry + sc(14) };
            DrawTextW(mem_dc, lbl, -1, &lr, DT_LEFT | DT_SINGLELINE);
            RECT br{ inner_l + sc(66), ry + sc(2), inner_r, ry + sc(13) };
            draw_meter_bar(mem_dc, br, static_cast<double>(val), col);
            ry += sc(20);
        };

        draw_band(L"Bass",   bus.bass,   kColPurple);
        draw_band(L"Mid",    bus.mid,    kColCyan);
        draw_band(L"Treble", bus.treble, kColGreen);
        draw_band(L"Beat",   bus.beat,   kColAmber);

        SelectObject(mem_dc, of);
    }

    BitBlt(hdc, 0, 0, W, H, mem_dc, 0, 0, SRCCOPY);
    SelectObject(mem_dc, old_bmp);
    DeleteObject(mem_bmp);
    DeleteDC(mem_dc);
    EndPaint(hwnd, &ps);
}

}
