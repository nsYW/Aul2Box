#include "dock_panel.hpp"
#include "telemetry_hub.hpp"
#include "memory_governor.hpp"
#include "gpu_engine.hpp"
#include "timeline_auditor.hpp"

namespace sopt {

namespace {

constexpr COLORREF kColBg        = RGB(20, 24, 32);
constexpr COLORREF kColCard      = RGB(30, 37, 50);
constexpr COLORREF kColBorder    = RGB(52, 65, 86);
constexpr COLORREF kColText      = RGB(232, 238, 248);
constexpr COLORREF kColMuted     = RGB(148, 163, 184);
constexpr COLORREF kColCyan      = RGB(56, 189, 248);
constexpr COLORREF kColGreen     = RGB(34, 197, 94);
constexpr COLORREF kColAmber     = RGB(245, 158, 11);
constexpr COLORREF kColRed       = RGB(239, 68, 68);
constexpr COLORREF kColGrid      = RGB(45, 55, 72);

LPCWSTR tr_ui(LPCWSTR key) noexcept {
    if (g_config && g_config->get_language_text && key) {
        LPCWSTR t = g_config->get_language_text(g_config, PerfDockPanel::kWindowTitle, key);
        if (t && t[0] != L'\0') return t;
    }
    return key;
}

bool dock_visible(HWND hwnd) noexcept {
    return IsWindowVisible(hwnd) && !IsIconic(GetAncestor(hwnd, GA_ROOT));
}

void fill_rect_solid(HDC dc, const RECT& rc, COLORREF col) noexcept {
    HBRUSH br = CreateSolidBrush(col);
    if (br) {
        FillRect(dc, &rc, br);
        DeleteObject(br);
    }
}

void draw_card(HDC dc, const RECT& rc) noexcept {
    fill_rect_solid(dc, rc, kColCard);
    HPEN pen = CreatePen(PS_SOLID, 1, kColBorder);
    HGDIOBJ old_p = SelectObject(dc, pen);
    HGDIOBJ old_b = SelectObject(dc, GetStockObject(NULL_BRUSH));
    Rectangle(dc, rc.left, rc.top, rc.right, rc.bottom);
    SelectObject(dc, old_b);
    SelectObject(dc, old_p);
    if (pen) DeleteObject(pen);
}

void draw_progress_bar(HDC dc, const RECT& rc, double ratio, COLORREF fill_col) noexcept {
    fill_rect_solid(dc, rc, RGB(15, 19, 26));
    double clamped = std::clamp(ratio, 0.0, 1.0);
    int fill_w = static_cast<int>(static_cast<double>(rc.right - rc.left) * clamped);
    if (fill_w > 0) {
        RECT fr = rc;
        fr.right = rc.left + fill_w;
        fill_rect_solid(dc, fr, fill_col);
    }
}

void draw_sparkline_series(
    HDC dc, const RECT& gr, const std::array<float, TelemetrySnapshot::kSparklineCount>& series,
    size_t len, float y_max, COLORREF col, int width_px, bool skip_missing = false) noexcept {
    if (!len) return;
    const int gw = (std::max)(static_cast<int>(gr.right - gr.left), 1);
    const int gh = (std::max)(static_cast<int>(gr.bottom - gr.top), 1);
    HPEN lpen = CreatePen(PS_SOLID, width_px, col);
    HGDIOBJ op = SelectObject(dc, lpen);
    bool connected = false;
    for (size_t i = 0; i < len; ++i) {
        if (skip_missing && series[i] <= 0.0f) {
            connected = false;
            continue;
        }
        int px = gr.left + static_cast<int>((static_cast<double>(i) / static_cast<double>(TelemetrySnapshot::kSparklineCount - 1)) * (gw - 1));
        float v = std::clamp(series[i], 0.0f, y_max);
        int py = gr.bottom - 1 - static_cast<int>((v / y_max) * static_cast<float>(gh - 2));
        if (!connected) {
            MoveToEx(dc, px, py, nullptr);
            SetPixelV(dc, px, py, col);
            connected = true;
        } else LineTo(dc, px, py);
    }
    SelectObject(dc, op);
    if (lpen) DeleteObject(lpen);
}

void format_rank(wchar_t (&out)[48], const TelemetrySnapshot& snap, const PluginTelemetryRecord& pl, bool gpu) {
    if (!pl.calls || (gpu && !pl.has_gpu_time)) {
        out[0] = L'—';
        out[1] = L'\0';
        return;
    }
    const double cost = gpu ? pl.gpu_ema_ms : pl.cpu_ema_ms;
    unsigned rank = 1;
    for (const auto& other : snap.plugins) {
        if (!other.calls || (gpu && !other.has_gpu_time)) continue;
        if ((gpu ? other.gpu_ema_ms : other.cpu_ema_ms) > cost) ++rank;
    }
    std::swprintf(out, 48, L"#%u  %.3f", rank, cost);
}

}

float PerfDockPanel::query_dpi_scale(HWND hwnd) const noexcept {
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

void PerfDockPanel::ensure_fonts(float dpi_scale) {
    if (m_font_title && std::abs(m_cached_dpi - dpi_scale) < 0.05f) return;

    auto mk = [&](int pt, int weight, const wchar_t* face) -> HFONT {
        int h = -static_cast<int>(std::lround(static_cast<double>(pt) * dpi_scale));
        return CreateFontW(h, 0, 0, 0, weight, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
    };

    HFONT new_title = mk(15, FW_SEMIBOLD, L"Segoe UI");
    HFONT new_ui    = mk(12, FW_NORMAL,   L"Segoe UI");
    HFONT new_mono  = mk(11, FW_NORMAL,   L"Consolas");

    HFONT old_title = nullptr;
    HFONT old_ui    = nullptr;
    HFONT old_mono  = nullptr;

    if (new_title) { old_title = m_font_title; m_font_title = new_title; }
    if (new_ui) {
        if (m_btn_audit) SendMessageW(m_btn_audit, WM_SETFONT, reinterpret_cast<WPARAM>(new_ui), TRUE);
        if (m_btn_purge) SendMessageW(m_btn_purge, WM_SETFONT, reinterpret_cast<WPARAM>(new_ui), TRUE);
        if (m_btn_reset) SendMessageW(m_btn_reset, WM_SETFONT, reinterpret_cast<WPARAM>(new_ui), TRUE);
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

void PerfDockPanel::release_fonts() {
    HGDIOBJ fallback_font = GetStockObject(DEFAULT_GUI_FONT);
    if (m_btn_audit && IsWindow(m_btn_audit)) SendMessageW(m_btn_audit, WM_SETFONT, reinterpret_cast<WPARAM>(fallback_font), FALSE);
    if (m_btn_purge && IsWindow(m_btn_purge)) SendMessageW(m_btn_purge, WM_SETFONT, reinterpret_cast<WPARAM>(fallback_font), FALSE);
    if (m_btn_reset && IsWindow(m_btn_reset)) SendMessageW(m_btn_reset, WM_SETFONT, reinterpret_cast<WPARAM>(fallback_font), FALSE);
    if (m_font_title) { DeleteObject(m_font_title); m_font_title = nullptr; }
    if (m_font_ui)    { DeleteObject(m_font_ui);    m_font_ui    = nullptr; }
    if (m_font_mono)  { DeleteObject(m_font_mono);  m_font_mono  = nullptr; }
}

bool PerfDockPanel::create_and_register(HOST_APP_TABLE* host) {
    if (m_hwnd) return true;

    m_hinst = g_dll_module ? g_dll_module : GetModuleHandleW(nullptr);

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = &PerfDockPanel::static_wnd_proc;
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
        CW_USEDEFAULT, CW_USEDEFAULT, 520, 640,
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

    m_btn_audit = CreateWindowExW(
        0, L"BUTTON", tr_ui(L"Audit Timeline"),
        WS_VISIBLE | WS_CHILD | BS_PUSHBUTTON,
        10, 44, 150, 26,
        m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kBtnAuditId)), m_hinst, nullptr);

    m_btn_purge = CreateWindowExW(
        0, L"BUTTON", tr_ui(L"Purge VRAM Pool"),
        WS_VISIBLE | WS_CHILD | BS_PUSHBUTTON,
        166, 44, 160, 26,
        m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kBtnPurgeId)), m_hinst, nullptr);

    m_btn_reset = CreateWindowExW(
        0, L"BUTTON", tr_ui(L"Reset Stats"),
        WS_VISIBLE | WS_CHILD | BS_PUSHBUTTON,
        332, 44, 120, 26,
        m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kBtnResetId)), m_hinst, nullptr);

    ensure_fonts(query_dpi_scale(m_hwnd));
    RECT rc{};
    GetClientRect(m_hwnd, &rc);
    layout_buttons(rc.right - rc.left, rc.bottom - rc.top);

    SetTimer(m_hwnd, kTimerId, get_perfopt_timer_ms(), nullptr);

    if (host && host->register_window_client) {
        host->register_window_client(kWindowTitle, m_hwnd);
    }

    return true;
}

void PerfDockPanel::shutdown() {
    s_visible.store(false, std::memory_order_relaxed);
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
    m_btn_audit = nullptr;
    m_btn_purge = nullptr;
    m_btn_reset = nullptr;
    release_fonts();
    if (m_class_reg && m_hinst) {
        UnregisterClassW(kWindowClass, m_hinst);
        m_class_reg = false;
    }
}

void PerfDockPanel::request_repaint() noexcept {
    if (m_hwnd && IsWindow(m_hwnd)) {
        InvalidateRect(m_hwnd, nullptr, FALSE);
    }
}

void PerfDockPanel::update_refresh_rate(int hz) noexcept {
    const UINT safe_hz = static_cast<UINT>(std::clamp(hz, 2, 30));
    const UINT interval_ms = (std::max)(33u, 1000u / safe_hz);
    HWND hwnd = m_hwnd;
    if (hwnd && IsWindow(hwnd)) {
        if (GetWindowThreadProcessId(hwnd, nullptr) == GetCurrentThreadId()) {
            SetTimer(hwnd, kTimerId, interval_ms, nullptr);
        } else {
            PostMessageW(hwnd, kMsgUpdateTimer, static_cast<WPARAM>(interval_ms), 0);
        }
    }
}

void PerfDockPanel::layout_buttons(int client_w, int ) {
    if (!m_hwnd) return;
    const float dpi = query_dpi_scale(m_hwnd);
    const int pad   = static_cast<int>(10.0f * dpi);
    const int gap   = static_cast<int>(6.0f * dpi);
    const int top_y = static_cast<int>(38.0f * dpi);
    const int btn_h = static_cast<int>(26.0f * dpi);
    const int avail = (std::max)(client_w - pad * 2 - gap * 2, 180);
    const int w1    = (avail * 35) / 100;
    const int w2    = (avail * 38) / 100;
    const int w3    = avail - w1 - w2;

    if (m_btn_audit) MoveWindow(m_btn_audit, pad, top_y, w1, btn_h, TRUE);
    if (m_btn_purge) MoveWindow(m_btn_purge, pad + w1 + gap, top_y, w2, btn_h, TRUE);
    if (m_btn_reset) MoveWindow(m_btn_reset, pad + w1 + gap + w2 + gap, top_y, w3, btn_h, TRUE);
}

LRESULT CALLBACK PerfDockPanel::static_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    try {
        PerfDockPanel* self = nullptr;
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = static_cast<PerfDockPanel*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        } else {
            self = reinterpret_cast<PerfDockPanel*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        }
        if (self) {
            return self->handle_message(hwnd, msg, wp, lp);
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    } catch (...) {
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

LRESULT PerfDockPanel::handle_message(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;

        case WM_SHOWWINDOW:
            s_visible.store(wp != 0 && lp != SW_PARENTCLOSING, std::memory_order_relaxed);
            break;

        case WM_SIZE:
            layout_buttons(LOWORD(lp), HIWORD(lp));
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;

        case WM_TIMER:
            if (wp == kTimerId) {
                if (is_perfopt_enabled() && g_mem_gov) g_mem_gov->poll(false);
                const bool visible = dock_visible(hwnd);
                s_visible.store(visible, std::memory_order_relaxed);
                if (visible) {
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return 0;

        case WM_COMMAND: {
            const int id = LOWORD(wp);
            if (id == kBtnAuditId) {
                run_timeline_bottleneck_audit();
                InvalidateRect(hwnd, nullptr, FALSE);
                SetFocus(nullptr);
                return 0;
            }
            if (id == kBtnPurgeId) {
                perform_coordinated_purge(2);
                if (g_mem_gov) g_mem_gov->poll(true);
                InvalidateRect(hwnd, nullptr, FALSE);
                SetFocus(nullptr);
                return 0;
            }
            if (id == kBtnResetId) {
                if (g_telemetry) g_telemetry->reset_stats();
                InvalidateRect(hwnd, nullptr, FALSE);
                SetFocus(nullptr);
                return 0;
            }
            break;
        }

        case WM_PAINT:
            s_visible.store(dock_visible(hwnd), std::memory_order_relaxed);
            on_paint(hwnd);
            return 0;

        case kMsgUpdateTimer: {
            const UINT interval_ms = (std::max)(33u, static_cast<UINT>(wp));
            SetTimer(hwnd, kTimerId, interval_ms, nullptr);
            return 0;
        }

        case kMsgDestroyPanel:
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            s_visible.store(false, std::memory_order_relaxed);
            KillTimer(hwnd, kTimerId);
            return 0;

        case WM_NCDESTROY:
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            m_hwnd      = nullptr;
            m_btn_audit = nullptr;
            m_btn_purge = nullptr;
            m_btn_reset = nullptr;
            return DefWindowProcW(hwnd, msg, wp, lp);
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void PerfDockPanel::on_paint(HWND hwnd) {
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

    TelemetrySnapshot tsnap = g_telemetry ? g_telemetry->snapshot(8) : TelemetrySnapshot{};
    MemorySnapshot    msnap = g_mem_gov   ? g_mem_gov->latest()      : MemorySnapshot{};
    const uint64_t pool_kb  = g_gpu_engine ? (g_gpu_engine->pool_used_bytes() / 1024ULL) : 0ULL;

    const int pad = sc(10);
    int y = sc(8);

    // Header Row
    {
        HGDIOBJ old_f = SelectObject(mem_dc, m_font_title);
        SetTextColor(mem_dc, kColText);
        RECT tr{ pad, y, W - sc(142), y + sc(24) };
        DrawTextW(mem_dc, tr_ui(kWindowTitle), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

        COLORREF badge_col = kColGreen;
        const wchar_t* badge_txt = L"OK";
        if (msnap.pressure == PressureLevel::WARN) { badge_col = kColAmber; badge_txt = L"WARN"; }
        if (msnap.pressure == PressureLevel::CRIT) { badge_col = kColRed;   badge_txt = L"CRIT"; }

        RECT br{ W - sc(136), y + sc(2), W - pad, y + sc(22) };
        fill_rect_solid(mem_dc, br, badge_col);
        SelectObject(mem_dc, m_font_mono);
        SetTextColor(mem_dc, RGB(12, 16, 22));
        wchar_t samples[64];
        std::swprintf(samples, 64, L"%ls | N=%llu", badge_txt, static_cast<unsigned long long>(tsnap.total_samples));
        DrawTextW(mem_dc, samples, -1, &br, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(mem_dc, old_f);
    }

    y = sc(72);

    // Reports are individual calls, not completed video frames.
    {
        const int card_h = sc(92);
        RECT card{ pad, y, W - pad, y + card_h };
        draw_card(mem_dc, card);

        HGDIOBJ old_f = SelectObject(mem_dc, m_font_mono);
        const int mid = (card.left + card.right) / 2;
        for (int col = 0; col < 2; ++col) {
            const bool gpu = col == 1;
            const wchar_t* label = gpu ? L"GPU" : L"CPU";
            const double p95 = gpu ? tsnap.p95_gpu_ms : tsnap.p95_us * 0.001;
            wchar_t hdr[96];
            if (gpu ? tsnap.total_gpu_samples != 0 && tsnap.p95_gpu_ms > 0.0 : tsnap.total_samples != 0)
                std::swprintf(hdr, 96, L"%ls %.3f ms  P95 %.3f", label, gpu ? tsnap.ema_gpu_ms : tsnap.ema_us * 0.001, p95);
            else
                std::swprintf(hdr, 96, L"%ls —", label);
            SetTextColor(mem_dc, gpu ? kColGreen : kColCyan);
            RECT hr{ gpu ? mid : card.left + sc(8), card.top + sc(5), gpu ? card.right - sc(8) : mid, card.top + sc(20) };
            DrawTextW(mem_dc, hdr, -1, &hr, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
        }

        RECT gr{ card.left + sc(8), card.top + sc(23), card.right - sc(8), card.bottom - sc(8) };
        fill_rect_solid(mem_dc, gr, RGB(14, 18, 25));

        const int gh = (std::max)(static_cast<int>(gr.bottom - gr.top), 1);

        float y_max = 20.0f;
        for (size_t i = 0; i < tsnap.sparkline_len; ++i) {
            if (tsnap.sparkline_ms[i] * 1.15f > y_max) y_max = tsnap.sparkline_ms[i] * 1.15f;
        }
        for (size_t i = 0; i < tsnap.gpu_sparkline_len; ++i) {
            if (tsnap.gpu_sparkline_ms[i] * 1.15f > y_max) y_max = tsnap.gpu_sparkline_ms[i] * 1.15f;
        }

        int y60 = gr.bottom - static_cast<int>((16.67f / y_max) * static_cast<float>(gh));
        if (y60 > gr.top && y60 < gr.bottom) {
            HPEN gpen = CreatePen(PS_DOT, 1, kColGrid);
            HGDIOBJ op = SelectObject(mem_dc, gpen);
            MoveToEx(mem_dc, gr.left, y60, nullptr);
            LineTo(mem_dc, gr.right, y60);
            SelectObject(mem_dc, op);
            if (gpen) DeleteObject(gpen);
        }

        const int line_w = sc(1) > 1 ? 2 : 1;
        draw_sparkline_series(mem_dc, gr, tsnap.sparkline_ms,     tsnap.sparkline_len,     y_max, kColCyan,  line_w);
        draw_sparkline_series(mem_dc, gr, tsnap.gpu_sparkline_ms, tsnap.gpu_sparkline_len, y_max, kColGreen, line_w, true);

        SelectObject(mem_dc, old_f);
        y += card_h + sc(8);
    }

    // Rank CPU and GPU independently, using the rolling cost per call.
    {
        const int row_h = sc(16);
        const int max_card_h = sc(10) + row_h * (2 + std::clamp(static_cast<int>(tsnap.plugins.size()), 1, 10));
        RECT card{ pad, y, W - pad, (std::min)(y + max_card_h, H - pad) };
        if (card.bottom >= card.top + sc(56)) {
            draw_card(mem_dc, card);
            HGDIOBJ old_f = SelectObject(mem_dc, m_font_ui);
            const int x = card.left + sc(8);
            const int width = card.right - sc(8) - x;
            int ry = card.top + sc(4);
            auto cell = [&](int left, int right, const wchar_t* text, COLORREF color, bool align_right = false) {
                if (right <= left || left >= width) return;
                RECT area{ x + left, ry, x + (std::min)(right, width), ry + row_h };
                SetTextColor(mem_dc, color);
                DrawTextW(mem_dc, text, -1, &area, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS |
                          DT_NOPREFIX | (align_right ? DT_RIGHT : DT_LEFT));
            };
            cell(0, width, tr_ui(L"Time per call (EMA) · #1 is slowest"), kColText);
            ry += row_h + sc(1);
            const int name_w = (std::min)(sc(92), width / 4);
            const int time_w = (std::min)(sc(78), (width - name_w) / 3);
            const int cpu_x = name_w;
            const int gpu_x = cpu_x + time_w;
            const int hint_x = gpu_x + time_w + sc(5);
            const int calls_x = hint_x + sc(74);
            const int mem_x = calls_x + sc(55);
            const int rb_x = mem_x + sc(60);
            cell(0, name_w, tr_ui(L"Plugin"), kColMuted);
            cell(cpu_x, gpu_x, L"CPU ms", kColCyan, true);
            cell(gpu_x, hint_x - sc(5), L"GPU ms", kColGreen, true);
            cell(hint_x, calls_x, tr_ui(L"Longer stage"), kColMuted);
            cell(calls_x, mem_x, tr_ui(L"Calls"), kColMuted, true);
            cell(mem_x, rb_x, L"VRAM MB", kColMuted, true);
            cell(rb_x, width, tr_ui(L"Readbacks"), kColMuted, true);
            ry += row_h;

            if (tsnap.plugins.empty()) cell(0, width, tr_ui(L"Waiting for samples"), kColMuted);
            for (const auto& pl : tsnap.plugins) {
                if (ry + row_h > card.bottom - sc(3)) break;
                const std::wstring name = utf8_to_wide(pl.name.c_str());
                cell(0, name_w, name.c_str(), pl.calls ? kColText : kColMuted);
                wchar_t cpu[48], gpu[48], calls[32], mb[32], readbacks[32];
                format_rank(cpu, tsnap, pl, false);
                format_rank(gpu, tsnap, pl, true);
                std::swprintf(calls, 32, L"%llu", static_cast<unsigned long long>(pl.calls));
                std::swprintf(mb, 32, L"%.1f", pl.vram_kb / 1024.0);
                std::swprintf(readbacks, 32, L"%llu", static_cast<unsigned long long>(pl.readbacks));

                const wchar_t* hint = L"—";
                COLORREF hint_color = kColMuted;
                // An asynchronous GPU report may come from an older dispatch.
                // Require a sustained, material difference before hinting at a bottleneck.
                if (pl.gpu_reports >= 3) {
                    if (pl.cpu_ema_ms > pl.gpu_ema_ms * 1.25) {
                        hint = L"CPU";
                        hint_color = kColCyan;
                    } else if (pl.gpu_ema_ms > pl.cpu_ema_ms * 1.25) {
                        hint = L"GPU";
                        hint_color = kColGreen;
                    } else {
                        hint = tr_ui(L"Similar");
                    }
                } else if (pl.has_gpu_time) {
                    hint = tr_ui(L"Sampling");
                } else if (pl.calls) {
                    hint = tr_ui(L"No GPU data");
                }
                cell(hint_x, calls_x, hint, hint_color);
                SelectObject(mem_dc, m_font_mono);
                cell(cpu_x, gpu_x, cpu, pl.calls ? kColCyan : kColMuted, true);
                cell(gpu_x, hint_x - sc(5), gpu, pl.has_gpu_time ? kColGreen : kColMuted, true);
                cell(calls_x, mem_x, calls, kColText, true);
                cell(mem_x, rb_x, mb, kColText, true);
                cell(rb_x, width, readbacks, pl.readbacks ? kColAmber : kColMuted, true);
                SelectObject(mem_dc, m_font_ui);
                ry += row_h;
            }
            SelectObject(mem_dc, old_f);
            y = card.bottom + sc(8);
        }
    }

    // Card 3: DXGI VRAM Budget, IDXGIDevice3::Trim & Cooperative Bus Status
    if (y + sc(84) < H - pad) {
        const int card_h = sc(84);
        RECT card{ pad, y, W - pad, y + card_h };
        draw_card(mem_dc, card);

        HGDIOBJ old_f = SelectObject(mem_dc, m_font_mono);
        SetTextColor(mem_dc, kColText);

        wchar_t line1[160];
        if (msnap.dxgi_available && msnap.vram_budget_mb > 1.0) {
            std::swprintf(line1, 160, L"DXGI VRAM : %.0f / %.0f MB (%.0f%%)",
                          msnap.vram_used_mb, msnap.vram_budget_mb, msnap.vram_ratio * 100.0);
        } else {
            std::swprintf(line1, 160, L"DXGI VRAM : (standby until D3D11 active)");
        }
        RECT r1{ card.left + sc(8), card.top + sc(5), card.right - sc(8), card.top + sc(21) };
        DrawTextW(mem_dc, line1, -1, &r1, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);

        COLORREF vcol = (msnap.vram_ratio >= 0.88) ? kColRed : ((msnap.vram_ratio >= 0.75) ? kColAmber : kColGreen);
        RECT bar1{ card.left + sc(8), card.top + sc(23), card.right - sc(8), card.top + sc(31) };
        draw_progress_bar(mem_dc, bar1, msnap.vram_ratio, vcol);

        wchar_t line2[160];
        std::swprintf(line2, 160, L"Host RAM  : %.0f MB WS | Sys %.0f%% | Bus Plugins: %u",
                      msnap.ram_working_set_mb, msnap.sys_ram_ratio * 100.0, tsnap.registered_plugins);
        RECT r2{ card.left + sc(8), card.top + sc(36), card.right - sc(8), card.top + sc(52) };
        DrawTextW(mem_dc, line2, -1, &r2, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);

        SetTextColor(mem_dc, kColMuted);
        wchar_t line3[180];
        std::swprintf(line3, 180, L"Pool: %llu KB | DXGI Trim: %llu | Evict: %llu | Prewarm: %llu",
                      static_cast<unsigned long long>(pool_kb),
                      static_cast<unsigned long long>(msnap.dxgi_trims),
                      static_cast<unsigned long long>(msnap.evictions),
                      static_cast<unsigned long long>(tsnap.prewarm_items));
        RECT r3{ card.left + sc(8), card.top + sc(56), card.right - sc(8), card.top + sc(74) };
        DrawTextW(mem_dc, line3, -1, &r3, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);

        SelectObject(mem_dc, old_f);
        y += card_h + sc(8);
    }

    // Card 4: Timeline Audit Findings or Top Hotspots (GPU + CPU ms)
    if (y + sc(40) < H - pad) {
        RECT card{ pad, y, W - pad, H - pad };
        draw_card(mem_dc, card);
        HGDIOBJ old_f = SelectObject(mem_dc, m_font_mono);
        SetTextColor(mem_dc, kColCyan);
        RECT hr{ card.left + sc(8), card.top + sc(5), card.right - sc(8), card.top + sc(21) };

        int ry = card.top + sc(23);
        const int row_h = sc(15);
        if (tsnap.audit.has_run) {
            std::wstring wst = L"Audit: " + utf8_to_wide(tsnap.audit.status_line.c_str());
            DrawTextW(mem_dc, wst.c_str(), -1, &hr, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
            for (size_t i = 0; i < tsnap.audit.findings.size() && ry + row_h <= card.bottom - sc(4); ++i) {
                const auto& f = tsnap.audit.findings[i];
                SetTextColor(mem_dc, (f.severity >= 2) ? kColRed : kColAmber);
                std::wstring wf = L"! " + utf8_to_wide(f.summary.c_str());
                RECT rr{ card.left + sc(8), ry, card.right - sc(8), ry + row_h };
                DrawTextW(mem_dc, wf.c_str(), -1, &rr, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
                ry += row_h;
            }
        } else if (!tsnap.top_hotspots.empty()) {
            DrawTextW(mem_dc, tr_ui(L"Top calls / GPU ms / CPU ms / Calls"), -1, &hr, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
            for (size_t i = 0; i < tsnap.top_hotspots.size() && ry + row_h <= card.bottom - sc(4); ++i) {
                const auto& h = tsnap.top_hotspots[i];
                SetTextColor(mem_dc, (h.readbacks > 0) ? kColAmber : kColText);
                std::wstring wname = utf8_to_wide(h.name.c_str());
                if (wname.size() > 18) wname.resize(18);
                wchar_t row[180];
                wchar_t gpu[32] = L"—";
                if (h.has_gpu_time) std::swprintf(gpu, 32, L"%.2f", h.ema_gpu_ms);
                std::swprintf(row, 180, L"%-18ls %6ls  %6.2f  %5llu",
                              wname.c_str(),
                              gpu,
                              h.ema_us * 0.001,
                              static_cast<unsigned long long>(h.calls));
                RECT rr{ card.left + sc(8), ry, card.right - sc(8), ry + row_h };
                DrawTextW(mem_dc, row, -1, &rr, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
                ry += row_h;
            }
        } else {
            DrawTextW(mem_dc, L"Timeline Audit: Click 'Audit Timeline' to scan scene", -1, &hr, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
        }
        SelectObject(mem_dc, old_f);
    }

    BitBlt(hdc, 0, 0, W, H, mem_dc, 0, 0, SRCCOPY);
    SelectObject(mem_dc, old_bmp);
    DeleteObject(mem_bmp);
    DeleteDC(mem_dc);
    EndPaint(hwnd, &ps);
}

}
