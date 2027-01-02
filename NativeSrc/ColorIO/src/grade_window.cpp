#include "grade_window.hpp"
#include "gpu_engine.hpp"

#include <commdlg.h>
#include <windowsx.h>

namespace scio {

namespace {

constexpr float kPi = 3.14159265358979323846f;

constexpr const wchar_t* kNativeGradeFilterName = L"ColorIO Curves & Wheels";
constexpr const wchar_t* kNativeGradeDataItem   = L"ColorIOGradeData";

constexpr COLORREF kColBg        = RGB(16, 19, 26);
constexpr COLORREF kColTopBar    = RGB(20, 24, 34);
constexpr COLORREF kColCard      = RGB(24, 29, 40);
constexpr COLORREF kColPlotBg    = RGB(10, 12, 17);
constexpr COLORREF kColBtnBg     = RGB(32, 39, 54);
constexpr COLORREF kColBtnActive = RGB(36, 94, 130);
constexpr COLORREF kColBtnBound  = RGB(28, 76, 62);
constexpr COLORREF kColBorder    = RGB(48, 58, 76);
constexpr COLORREF kColGrid      = RGB(34, 42, 58);
constexpr COLORREF kColDiag      = RGB(64, 76, 98);
constexpr COLORREF kColText      = RGB(230, 236, 246);
constexpr COLORREF kColMuted     = RGB(144, 158, 178);
constexpr COLORREF kColCyan      = RGB(56, 189, 248);
constexpr COLORREF kColGreen     = RGB(52, 211, 153);
constexpr COLORREF kColAmber     = RGB(245, 158, 11);
constexpr COLORREF kColCloseHoverBg     = RGB(178, 44, 58);
constexpr COLORREF kColCloseHoverBorder = RGB(238, 92, 106);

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

bool rect_valid(const RECT& rc) noexcept {
    return rc.right > rc.left && rc.bottom > rc.top;
}

bool rects_overlap(const RECT& a, const RECT& b) noexcept {
    if (!rect_valid(a) || !rect_valid(b)) return false;
    return a.left < b.right && a.right > b.left && a.top < b.bottom && a.bottom > b.top;
}

void fill_rect_solid(HDC dc, const RECT& rc, COLORREF col) noexcept {
    if (!rect_valid(rc)) return;
    HBRUSH br = CreateSolidBrush(col);
    if (br) {
        FillRect(dc, &rc, br);
        DeleteObject(br);
    }
}

void draw_frame(HDC dc, const RECT& rc, COLORREF col) noexcept {
    if (!rect_valid(rc)) return;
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

void draw_pill(HDC dc, const RECT& rc, const wchar_t* text, bool active, COLORREF accent, HFONT font) noexcept {
    if (!rect_valid(rc)) return;
    fill_rect_solid(dc, rc, active ? kColBtnActive : kColBtnBg);
    draw_frame(dc, rc, active ? accent : kColBorder);
    HGDIOBJ of = SelectObject(dc, font);
    SetTextColor(dc, active ? RGB(248, 252, 255) : kColText);
    RECT tr = rc;
    DrawTextW(dc, text, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    SelectObject(dc, of);
}

bool pt_in_rect(int x, int y, const RECT& rc) noexcept {
    return rect_valid(rc) && x >= rc.left && x < rc.right && y >= rc.top && y < rc.bottom;
}

uint32_t pack_bgra(uint8_t r, uint8_t g, uint8_t b) noexcept {
    return (0xFFu << 24) | (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
}

uint8_t to_u8(float v) noexcept {
    return static_cast<uint8_t>(std::clamp(std::lround(static_cast<double>(clamp_f(v, 0.0f, 1.0f)) * 255.0), 0L, 255L));
}

int sc_px(int px, float dpi) noexcept {
    return static_cast<int>(std::lround(static_cast<double>(px) * dpi));
}

// Helper: safely find a live EFFECT_HANDLE matching BoundObjectTarget inside an EDIT_SECTION
struct BoundCommitCtx {
    BoundObjectTarget target;
    PackedObjectGrade packed;
    uint64_t          content_hash = 0ULL;
    bool              found        = false;
    bool              written      = false;
    int               new_layer    = -1;
    int               new_frame    = -1;
};

EFFECT_HANDLE match_effect_on_object(EDIT_SECTION* edit, OBJECT_HANDLE obj, const BoundObjectTarget& tgt) noexcept {
    if (!edit || !obj) return nullptr;
    if (tgt.object_id != 0 && edit->get_object_id) {
        if (edit->get_object_id(obj) != tgt.object_id) return nullptr;
    }

    auto check_eff = [&](EFFECT_HANDLE eff) -> bool {
        if (!eff) return false;
        if (tgt.effect_id != 0 && edit->get_effect_id) {
            if (edit->get_effect_id(eff) == tgt.effect_id) return true;
        }
        if (edit->get_effect_data_value && tgt.instance_uid != 0ULL) {
            PackedObjectGrade probe{};
            const int got = edit->get_effect_data_value(eff, kNativeGradeDataItem, &probe, static_cast<int>(sizeof(probe)));
            if (got == static_cast<int>(sizeof(probe)) &&
                probe.magic == kPackedGradeMagic &&
                probe.instance_uid == tgt.instance_uid) {
                return true;
            }
        }
        return false;
    };

    if (edit->find_effect && !tgt.effect_name.empty()) {
        EFFECT_HANDLE e = edit->find_effect(obj, tgt.effect_name.c_str());
        if (check_eff(e)) return e;
    }
    if (edit->get_effect_list) {
        const int n = edit->get_effect_list(obj, nullptr, 0);
        if (n > 0 && n <= 128) {
            std::vector<EFFECT_HANDLE> list(static_cast<size_t>(n), nullptr);
            const int got = edit->get_effect_list(obj, list.data(), n);
            for (int i = 0; i < got; ++i) {
                if (check_eff(list[static_cast<size_t>(i)])) return list[static_cast<size_t>(i)];
            }
        }
    } else if (edit->get_effect_handle) {
        for (int i = 0; i < 64; ++i) {
            EFFECT_HANDLE e = edit->get_effect_handle(obj, i);
            if (!e) break;
            if (check_eff(e)) return e;
        }
    }
    return nullptr;
}

void edit_commit_bound_grade_cb(void* param, EDIT_SECTION* edit) {
    try {
        auto* ctx = static_cast<BoundCommitCtx*>(param);
        if (!ctx || !edit || !edit->set_effect_data_value) return;

        OBJECT_HANDLE matched_obj = nullptr;
        EFFECT_HANDLE matched_eff = nullptr;

        auto try_obj = [&](OBJECT_HANDLE cand) {
            if (matched_eff || !cand) return;
            EFFECT_HANDLE e = match_effect_on_object(edit, cand, ctx->target);
            if (e) {
                matched_obj = cand;
                matched_eff = e;
            }
        };

        if (edit->get_focus_object) {
            try_obj(edit->get_focus_object());
        }
        if (!matched_eff && edit->get_selected_object_num && edit->get_selected_object) {
            const int n = (std::min)(edit->get_selected_object_num(), 32);
            for (int i = 0; i < n && !matched_eff; ++i) {
                try_obj(edit->get_selected_object(i));
            }
        }
        if (!matched_eff && edit->find_object && ctx->target.hint_layer >= 0 && ctx->target.hint_frame >= 0) {
            try_obj(edit->find_object(ctx->target.hint_layer, ctx->target.hint_frame));
        }
        if (!matched_eff && edit->find_object && edit->info) {
            const int max_l = (std::min)(edit->info->layer_max + 1, 64);
            const int cur_f = edit->info->frame;
            for (int l = 0; l < max_l && !matched_eff; ++l) {
                try_obj(edit->find_object(l, cur_f));
            }
        }

        if (matched_eff) {
            ctx->found = true;
            ctx->written = edit->set_effect_data_value(
                matched_eff, kNativeGradeDataItem, &ctx->packed, static_cast<int>(sizeof(ctx->packed)));
            if (matched_obj && edit->get_object_layer_frame) {
                const OBJECT_LAYER_FRAME lf = edit->get_object_layer_frame(matched_obj);
                ctx->new_layer = lf.layer;
                ctx->new_frame = lf.start;
            }
        }
    } catch (...) {
    }
}

struct FocusFollowCtx {
    bool              found = false;
    BoundObjectTarget target;
    PackedObjectGrade packed;
};

void read_focused_object_grade_cb(void* param, EDIT_SECTION* edit) {
    try {
        auto* ctx = static_cast<FocusFollowCtx*>(param);
        if (!ctx || !edit || !edit->get_focus_object || !edit->get_effect_data_value) return;

        OBJECT_HANDLE obj = edit->get_focus_object();
        if (!obj) return;

        EFFECT_HANDLE eff = nullptr;
        if (edit->find_effect) {
            eff = edit->find_effect(obj, kNativeGradeFilterName);
        }
        if (!eff) return;

        // Only auto-follow if the focused filter is in Per-Object mode (mode == 0)
        if (edit->get_effect_item_value) {
            LPCSTR mode_s = edit->get_effect_item_value(eff, L"Mode");
            if (mode_s && mode_s[0] != '\0' && std::strcmp(mode_s, "0") != 0 &&
                std::strcmp(mode_s, "Per-Object Grade") != 0) {
                return;
            }
        }

        PackedObjectGrade packed{};
        const int got = edit->get_effect_data_value(eff, kNativeGradeDataItem, &packed, static_cast<int>(sizeof(packed)));
        if (got != static_cast<int>(sizeof(packed)) || packed.magic != kPackedGradeMagic) {
            return;
        }

        ctx->found              = true;
        ctx->packed             = packed;
        ctx->target.active      = true;
        ctx->target.effect_id   = edit->get_effect_id ? edit->get_effect_id(eff) : 0;
        ctx->target.object_id   = edit->get_object_id ? edit->get_object_id(obj) : 0;
        ctx->target.instance_uid = packed.instance_uid;
        ctx->target.runtime_key = make_object_grade_key(ctx->target.effect_id, packed.instance_uid);
        ctx->target.effect_name = kNativeGradeFilterName;
        if (edit->get_object_layer_frame) {
            const OBJECT_LAYER_FRAME lf = edit->get_object_layer_frame(obj);
            ctx->target.hint_layer = lf.layer;
            ctx->target.hint_frame = lf.start;
        }
        if (edit->get_object_name) {
            LPCWSTR oname = edit->get_object_name(obj);
            if (oname && oname[0] != L'\0') ctx->target.display_label = oname;
        }
    } catch (...) {
    }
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
    if (hwnd && IsWindow(hwnd)) {
        if (HMODULE user32 = GetModuleHandleW(L"user32.dll")) {
            using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
            auto fn = reinterpret_cast<GetDpiForWindowFn>(GetProcAddress(user32, "GetDpiForWindow"));
            if (fn) {
                const UINT dpi = fn(hwnd);
                if (dpi >= 72u && dpi <= 480u) {
                    return std::clamp(static_cast<float>(dpi) / 96.0f, 0.75f, 3.5f);
                }
            }
        }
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

    HFONT new_title = mk(12, FW_SEMIBOLD, L"Segoe UI");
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
    if (m_hwnd.load(std::memory_order_acquire)) return true;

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

    const float init_dpi = query_dpi_scale(nullptr);
    const int   init_w   = sc_px(400, init_dpi);
    const int   init_h   = sc_px(440, init_dpi);

    HWND created = CreateWindowExW(
        0,
        kWindowClass,
        kWindowTitle,
        WS_POPUP | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, init_w, init_h,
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

    ensure_fonts(query_dpi_scale(created));
    SetTimer(created, kTimerId, kTimerMs, nullptr);

    if (host && host->register_window_client) {
        host->register_window_client(kWindowTitle, created);
        sync_size_to_parent(created);
    }
    return true;
}

void GradeDockWindow::shutdown() {
    HWND hwnd = m_hwnd.exchange(nullptr, std::memory_order_acq_rel);
    if (hwnd && IsWindow(hwnd)) {
        KillTimer(hwnd, kTimerId);
        if (GetWindowThreadProcessId(hwnd, nullptr) == GetCurrentThreadId()) {
            DestroyWindow(hwnd);
        } else {
            SendMessageW(hwnd, kMsgDestroyPanel, 0, 0);
        }
    }
    m_wheel_dib.clear();
    m_wheel_dib_size = 0;
    release_fonts();
    if (m_class_reg && m_hinst) {
        UnregisterClassW(kWindowClass, m_hinst);
        m_class_reg = false;
    }
}

void GradeDockWindow::set_view_mode(int mode) noexcept {
    const int clamped = clamp_i(mode, kViewCurves, kViewTone);
    m_view_mode.store(clamped, std::memory_order_relaxed);
    if (clamped == kViewCurves || clamped == kViewWheels) {
        m_last_single_tab = clamped;
    }
    request_repaint();
}

void GradeDockWindow::set_active_slot(int slot_idx) noexcept {
    if (g_grade_store) {
        g_grade_store->unbind_object();
        g_grade_store->set_active_ui_slot(slot_idx);
    }
    request_repaint();
}

int GradeDockWindow::active_slot() const noexcept {
    return g_grade_store ? g_grade_store->active_ui_slot() : 0;
}

void GradeDockWindow::set_status_message(const wchar_t* msg, uint64_t duration_ms) {
    {
        std::lock_guard<std::mutex> lk(m_status_mtx);
        if (msg && msg[0] != L'\0') {
            m_status_msg = msg;
            m_status_expire_ms = GetTickCount64() + duration_ms;
        } else {
            m_status_msg.clear();
            m_status_expire_ms = 0;
        }
    }
    request_repaint();
}

bool GradeDockWindow::is_hosted_in_parent() const noexcept {
    HWND hwnd = m_hwnd.load(std::memory_order_acquire);
    return hwnd && IsWindow(hwnd) && (GetParent(hwnd) != nullptr);
}

bool GradeDockWindow::sync_size_to_parent(HWND hwnd) noexcept {
    if (!hwnd || !IsWindow(hwnd) || m_syncing_size) return false;

    HWND parent = GetParent(hwnd);
    if (!parent || !IsWindow(parent) || IsIconic(parent)) return false;

    HWND host_main = (g_edit_handle && g_edit_handle->get_host_app_window)
                   ? g_edit_handle->get_host_app_window() : nullptr;
    if (parent == host_main) return false;

    RECT prc{};
    if (!GetClientRect(parent, &prc)) return false;
    const int pw = prc.right - prc.left;
    const int ph = prc.bottom - prc.top;
    if (pw <= 0 || ph <= 0) return false;

    RECT wrc{};
    if (!GetWindowRect(hwnd, &wrc)) return false;
    MapWindowPoints(nullptr, parent, reinterpret_cast<LPPOINT>(&wrc), 2);

    const int cur_x = wrc.left;
    const int cur_y = wrc.top;
    const int cur_w = wrc.right - wrc.left;
    const int cur_h = wrc.bottom - wrc.top;

    // Respect tiny symmetric host border inset if the host explicitly places one on all 4 sides.
    if (cur_x > 0 && cur_x <= 8 && cur_w == pw - cur_x * 2 &&
        cur_y > 0 && cur_y <= 8 && cur_h == ph - cur_y * 2) {
        return false;
    }

    // Preserve any modest host-managed top/left inset (e.g. tab header drawn directly on parent),
    // while snapping negative or bogus initial coordinates back to (0, 0).
    const int target_x = (cur_x >= 0 && cur_x < pw / 2) ? cur_x : 0;
    const int target_y = (cur_y >= 0 && cur_y < ph / 2) ? cur_y : 0;
    const int target_w = pw - target_x;
    const int target_h = ph - target_y;
    if (target_w <= 0 || target_h <= 0) return false;

    if (cur_x == target_x && cur_y == target_y && cur_w == target_w && cur_h == target_h) {
        return false;
    }

    // Never expand over any visible sibling child window inside parent (e.g. splitters, sibling panes, toolbars).
    const RECT target_rc{ target_x, target_y, target_x + target_w, target_y + target_h };
    for (HWND ch = GetWindow(parent, GW_CHILD); ch != nullptr; ch = GetWindow(ch, GW_HWNDNEXT)) {
        if (ch == hwnd || !IsWindowVisible(ch)) continue;
        RECT crc{};
        if (!GetWindowRect(ch, &crc)) continue;
        MapWindowPoints(nullptr, parent, reinterpret_cast<LPPOINT>(&crc), 2);
        if (rects_overlap(target_rc, crc)) {
            return false;
        }
    }

    m_syncing_size = true;
    SetWindowPos(hwnd, nullptr, target_x, target_y, target_w, target_h,
                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS);
    m_syncing_size = false;
    return true;
}

void GradeDockWindow::reset_interaction_state(HWND hwnd) noexcept {
    if (m_drag_target != DragTarget::None) {
        m_drag_target = DragTarget::None;
        m_drag_pt_idx = -1;
        if (hwnd && GetCapture() == hwnd) {
            ReleaseCapture();
        }
    }
    m_hover_close     = false;
    m_mouse_tracking  = false;
    m_cursor_in_curve = false;
    m_hover_pt_idx    = -1;
}

void GradeDockWindow::do_present_on_ui_thread() noexcept {
    HWND hwnd = m_hwnd.load(std::memory_order_acquire);
    if (!hwnd || !IsWindow(hwnd)) return;

    HWND host_main = (g_edit_handle && g_edit_handle->get_host_app_window)
                   ? g_edit_handle->get_host_app_window() : nullptr;

    // Unhide any intermediate dock host container (never touch top-level host_main visibility)
    HWND cur = GetParent(hwnd);
    for (int depth = 0; cur && cur != host_main && depth < 6; ++depth) {
        if (!IsWindowVisible(cur)) {
            ShowWindow(cur, SW_SHOW);
        }
        cur = GetParent(cur);
    }

    HWND root = GetAncestor(hwnd, GA_ROOT);
    const bool is_floating_host =
        (root != nullptr && root != hwnd &&
         ((host_main != nullptr && root != host_main) ||
          (host_main == nullptr && GetWindow(root, GW_OWNER) != nullptr)));

    if (is_floating_host) {
        if (IsIconic(root)) {
            ShowWindow(root, SW_RESTORE);
        } else if (!IsWindowVisible(root)) {
            ShowWindow(root, SW_SHOW);
        }
        SetWindowPos(root, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);

        // Prompt AviUtl2's floating container to run its own child layout immediately
        // (ShowWindow alone does not deliver WM_SIZE when the frame size did not change).
        if (!IsIconic(root)) {
            RECT rrc{};
            if (GetClientRect(root, &rrc)) {
                const int rw = rrc.right - rrc.left;
                const int rh = rrc.bottom - rrc.top;
                if (rw > 0 && rh > 0) {
                    SendMessageW(root, WM_SIZE, SIZE_RESTORED, MAKELPARAM(rw, rh));
                }
            }
        }
    }

    ShowWindow(hwnd, SW_SHOW);
    sync_size_to_parent(hwnd);
    BringWindowToTop(hwnd);
    SetFocus(hwnd);
    InvalidateRect(hwnd, nullptr, FALSE);
    UpdateWindow(hwnd);
}

void GradeDockWindow::present_and_focus() noexcept {
    HWND hwnd = m_hwnd.load(std::memory_order_acquire);
    if (!hwnd || !IsWindow(hwnd)) return;
    if (GetWindowThreadProcessId(hwnd, nullptr) == GetCurrentThreadId()) {
        do_present_on_ui_thread();
    } else {
        PostMessageW(hwnd, kMsgPresentPanel, 0, 0);
    }
}

void GradeDockWindow::do_hide_on_ui_thread() noexcept {
    HWND hwnd = m_hwnd.load(std::memory_order_acquire);
    if (!hwnd || !IsWindow(hwnd)) return;

    reset_interaction_state(hwnd);

    HWND host_main = (g_edit_handle && g_edit_handle->get_host_app_window)
                   ? g_edit_handle->get_host_app_window() : nullptr;
    HWND parent = GetParent(hwnd);
    HWND root   = GetAncestor(hwnd, GA_ROOT);

    const bool is_floating_host =
        (parent != nullptr && root != nullptr && root != hwnd &&
         ((host_main != nullptr && root != host_main) ||
          (host_main == nullptr && GetWindow(root, GW_OWNER) != nullptr)));

    if (!parent) {
        // Standalone window (not hosted inside AviUtl2): hide directly.
        ShowWindow(hwnd, SW_HIDE);
    } else if (is_floating_host) {
        // Hosted inside an AviUtl2 floating tool window (STRICTLY NEVER host_main!).
        // Ask the floating container to close cleanly via WM_CLOSE so the entire outer
        // floating frame closes in ONE action without leaving an empty white shell behind
        // and keeps hwnd's WS_VISIBLE flag intact for subsequent View-menu reopens.
        if (IsWindowVisible(root)) {
            PostMessageW(root, WM_CLOSE, 0, 0);
        }
    } else {
        // Docked inside AviUtl2's main window (root == host_main):
        // NEVER send WM_CLOSE to host_main; only hide our child pane.
        ShowWindow(hwnd, SW_HIDE);
    }

    if (host_main && IsWindow(host_main)) {
        SetFocus(host_main);
    }
}

void GradeDockWindow::hide_panel() noexcept {
    HWND hwnd = m_hwnd.load(std::memory_order_acquire);
    if (!hwnd || !IsWindow(hwnd)) return;
    if (GetWindowThreadProcessId(hwnd, nullptr) == GetCurrentThreadId()) {
        do_hide_on_ui_thread();
    } else {
        PostMessageW(hwnd, kMsgHidePanel, 0, 0);
    }
}

bool GradeDockWindow::is_panel_visible() const noexcept {
    HWND hwnd = m_hwnd.load(std::memory_order_acquire);
    if (!hwnd || !IsWindow(hwnd)) return false;
    if (!IsWindowVisible(hwnd)) return false;
    HWND host_main = (g_edit_handle && g_edit_handle->get_host_app_window)
                   ? g_edit_handle->get_host_app_window() : nullptr;
    HWND root = GetAncestor(hwnd, GA_ROOT);
    return !(root && root != host_main && (!IsWindowVisible(root) || IsIconic(root)));
}

bool GradeDockWindow::toggle_panel() noexcept {
    if (is_panel_visible()) {
        hide_panel();
        return false;
    }
    present_and_focus();
    return true;
}

void GradeDockWindow::notify_host_focus_changed() noexcept {
    HWND hwnd = m_hwnd.load(std::memory_order_acquire);
    if (hwnd && IsWindow(hwnd) && g_grade_store && g_grade_store->is_object_bound()) {
        PostMessageW(hwnd, kMsgFocusChanged, 0, 0);
    }
}

void GradeDockWindow::try_follow_focused_object() {
    if (!g_grade_store || !g_grade_store->is_object_bound()) return;
    if (!g_edit_handle || !g_edit_handle->call_read_section_param) return;

    FocusFollowCtx ctx{};
    if (g_edit_handle->call_read_section_param(&ctx, &read_focused_object_grade_cb) && ctx.found) {
        const BoundObjectTarget cur = g_grade_store->bound_object();
        if (cur.runtime_key != ctx.target.runtime_key) {
            g_grade_store->bind_object(ctx.target, ctx.packed);
            request_repaint();
        }
    }
}

void GradeDockWindow::request_repaint() noexcept {
    HWND hwnd = m_hwnd.load(std::memory_order_acquire);
    if (hwnd && IsWindow(hwnd)) {
        InvalidateRect(hwnd, nullptr, FALSE);
    }
}

void GradeDockWindow::sync_bound_object_to_host(bool immediate) {
    if (!g_grade_store || !g_grade_store->is_object_bound()) return;
    if (!g_edit_handle || !g_edit_handle->call_edit_section_param) return;

    const uint64_t now_ms = GetTickCount64();
    if (!immediate && now_ms >= m_last_host_sync_ms && (now_ms - m_last_host_sync_ms) < 33ULL) {
        return;
    }

    BoundCommitCtx ctx{};
    if (!g_grade_store->get_bound_commit_payload(ctx.target, ctx.packed, ctx.content_hash)) {
        return;
    }

    m_last_host_sync_ms = now_ms;
    const bool section_ok = g_edit_handle->call_edit_section_param(&ctx, &edit_commit_bound_grade_cb);
    if (!section_ok) {
        // Host busy (playing/exporting/dragging) -> keep has_pending_ui_edit=true for render fallback
        return;
    }

    if (ctx.found && ctx.written) {
        g_grade_store->mark_bound_committed(
            ctx.target.runtime_key, ctx.packed.revision, ctx.content_hash, ctx.new_layer, ctx.new_frame);
    } else if (!ctx.found) {
        // Bound object or filter was deleted -> unbind safely so we never reference stale targets
        g_grade_store->unbind_object();
        set_status_message(tr(L"Object detached -> Slot"), 2500ULL);
    }
}

void GradeDockWindow::notify_grade_changed(bool commit_disk) {
    if (g_grade_store && g_grade_store->is_object_bound()) {
        sync_bound_object_to_host(commit_disk);
    } else if (commit_disk && g_grade_store) {
        g_grade_store->save_if_dirty();
    }
    request_repaint();
}

GradeDockWindow::Layout GradeDockWindow::compute_layout_for(
    int client_w, int client_h, float dpi, int requested_mode) const noexcept {
    Layout l{};
    client_w = (std::max)(client_w, 120);
    client_h = (std::max)(client_h, 80);
    dpi      = std::clamp(dpi, 0.5f, 4.0f);

    const float lw = static_cast<float>(client_w) / dpi;
    const float lh = static_cast<float>(client_h) / dpi;

    const bool compact_h = (lh < 180.0f);
    const bool narrow_w  = (lw < 350.0f);

    l.can_dual          = (lw >= 640.0f && lh >= 260.0f);
    l.short_wide        = (!l.can_dual && lw >= 440.0f && lh < 260.0f);
    l.need_tone_tab     = (!l.can_dual && !l.short_wide && lh < 235.0f);
    l.single_wheel_mode = (!l.can_dual && !l.short_wide && lw < 240.0f);
    l.show_footer       = (lh >= 180.0f);

    int eff = clamp_i(requested_mode, kViewCurves, kViewTone);
    if (eff == kViewBoth && !l.can_dual) {
        eff = (m_last_single_tab == kViewWheels) ? kViewWheels : kViewCurves;
    }
    if (eff == kViewTone && !l.need_tone_tab) {
        eff = kViewWheels;
    }
    l.effective_mode = eff;

    const int pad       = sc_px(compact_h ? 4 : 6, dpi);
    const int gap       = sc_px(compact_h ? 4 : 6, dpi);
    const int top_bar_h = sc_px(compact_h ? 26 : 30, dpi);
    const int ftr_h     = l.show_footer ? sc_px(18, dpi) : 0;

    // 1. Top bar (strictly non-overlapping left -> middle tabs -> right)
    l.top_bar = { 0, 0, client_w, top_bar_h };
    const int by0 = sc_px(compact_h ? 3 : 4, dpi);
    const int by1 = (std::max)(by0 + sc_px(16, dpi), top_bar_h - sc_px(compact_h ? 3 : 4, dpi));

    const int arrow_w = sc_px(narrow_w ? 16 : 20, dpi);
    const int slot_w  = sc_px(narrow_w ? 48 : (lw >= 500.0f ? 78 : 60), dpi);
    int lx = pad;
    l.btn_slot_prev = { lx, by0, lx + arrow_w, by1 }; lx += arrow_w + 2;
    l.rc_slot_label = { lx, by0, lx + slot_w,  by1 }; lx += slot_w  + 2;
    l.btn_slot_next = { lx, by0, lx + arrow_w, by1 }; lx += arrow_w + sc_px(narrow_w ? 4 : 8, dpi);

    int rx = client_w - pad;
    if (!is_hosted_in_parent()) {
        const int close_w   = sc_px(narrow_w ? 18 : 22, dpi);
        const int close_gap = sc_px(narrow_w ? 3 : 6, dpi);
        l.btn_close = { rx - close_w, by0, rx, by1 };
        rx = l.btn_close.left - close_gap;
    } else {
        l.btn_close = { 0, 0, 0, 0 };
    }

    const bool export_in_topbar = (lw >= 420.0f);
    if (export_in_topbar) {
        const int exp_w = sc_px(lw >= 540.0f ? 76 : 48, dpi);
        l.btn_export = { rx - exp_w, by0, rx, by1 };
        rx = l.btn_export.left - gap;
    }
    const int rst_w = sc_px(narrow_w ? 34 : 46, dpi);
    l.btn_reset = { rx - rst_w, by0, rx, by1 };
    rx = l.btn_reset.left - sc_px(narrow_w ? 4 : 8, dpi);

    l.tab_modes[0] = kViewCurves;
    l.tab_modes[1] = kViewWheels;
    if (l.can_dual) {
        l.tab_count    = 3;
        l.tab_modes[2] = kViewBoth;
    } else if (l.need_tone_tab) {
        l.tab_count    = 3;
        l.tab_modes[2] = kViewTone;
    } else {
        l.tab_count = 2;
    }

    const int tab_gap   = 2;
    const int tab_avail = rx - lx;
    if (tab_avail >= l.tab_count * sc_px(20, dpi)) {
        const int max_tw = sc_px(64, dpi);
        const int tw = (std::min)(max_tw, (tab_avail - (l.tab_count - 1) * tab_gap) / l.tab_count);
        for (int i = 0; i < l.tab_count; ++i) {
            const int tx0 = lx + i * (tw + tab_gap);
            l.btn_tab[i] = { tx0, by0, tx0 + tw, by1 };
        }
    }

    // Footer + optional compact Export button in narrow mode
    const int body_bot = client_h - ftr_h - pad;
    if (l.show_footer) {
        const int fy0 = client_h - ftr_h - sc_px(2, dpi);
        const int fy1 = client_h - sc_px(2, dpi);
        if (!export_in_topbar && lw >= 210.0f) {
            const int exp_w = sc_px(56, dpi);
            l.btn_export = { client_w - pad - exp_w, fy0, client_w - pad, fy1 };
            l.footer     = { pad, fy0, l.btn_export.left - sc_px(6, dpi), fy1 };
        } else {
            l.footer = { pad, fy0, client_w - pad, fy1 };
        }
    }

    const RECT area{ pad, top_bar_h + pad, client_w - pad, body_bot };
    const int aw = area.right - area.left;
    const int ah = area.bottom - area.top;
    if (aw < 40 || ah < 40) return l;

    auto layout_sliders_in_rect = [&](const RECT& box, int count, int row_pad) {
        if (count <= 0 || !rect_valid(box)) return;
        const int bx0 = box.left + row_pad;
        const int bx1 = box.right - row_pad;
        const int bw  = bx1 - bx0;
        const int bh  = (box.bottom - box.top) - row_pad * 2;
        if (bw < sc_px(60, dpi) || bh < count * sc_px(12, dpi)) return;

        const int row_h = bh / count;
        const int lbl_w = (std::min)(sc_px(64, dpi), bw * 32 / 100);
        const int val_w = (std::min)(sc_px(38, dpi), bw * 22 / 100);

        for (int i = 0; i < count; ++i) {
            const int y0 = box.top + row_pad + i * row_h;
            const int y1 = (i + 1 == count) ? (box.bottom - row_pad) : (y0 + row_h - sc_px(1, dpi));
            l.slider_row[i] = { bx0, y0, bx1, y1 };
            const int ty_pad = (std::min)(sc_px(3, dpi), (std::max)(1, (y1 - y0 - sc_px(6, dpi)) / 2));
            l.slider_rc[i]  = { bx0 + lbl_w, y0 + ty_pad, bx1 - val_w, y1 - ty_pad };
        }
    };

    auto layout_three_wheels_in_rect = [&](const RECT& box, int cp, int wheels_bot) {
        const int hdr_h    = sc_px(compact_h ? 13 : 15, dpi);
        const int luma_h   = sc_px(compact_h ? 10 : 12, dpi);
        const int luma_gap = sc_px(compact_h ? 3 : 4, dpi);
        const int hdr_gap  = sc_px(2, dpi);

        const int avail_w = (box.right - box.left) - cp * 2;
        const int w_gap   = sc_px(4, dpi);
        const int col_w   = (avail_w - w_gap * 2) / 3;

        const int w_top     = box.top + cp + hdr_h + hdr_gap;
        const int w_avail_h = wheels_bot - w_top - luma_h - luma_gap;
        if (col_w < sc_px(28, dpi) || w_avail_h < sc_px(28, dpi)) return;

        const int dia = (std::min)(col_w - sc_px(4, dpi), w_avail_h);
        const int extra_y = (std::max)(0, (w_avail_h - dia) / 2);

        for (int i = 0; i < 3; ++i) {
            const int col_x = box.left + cp + i * (col_w + w_gap);
            const int wy    = w_top + extra_y;
            const int wx    = col_x + (col_w - dia) / 2;

            l.wheel_hdr_rc[i]  = { col_x, wy - hdr_gap - hdr_h, col_x + col_w, wy - hdr_gap };
            l.wheel_rc[i]      = { wx, wy, wx + dia, wy + dia };
            const int ly       = wy + dia + luma_gap;
            l.wheel_luma_rc[i] = { col_x + sc_px(2, dpi), ly, col_x + col_w - sc_px(2, dpi), ly + luma_h };
        }
    };

    auto layout_single_wheel_in_rect = [&](const RECT& box, int cp, int wheels_bot) {
        const int sel_h    = sc_px(20, dpi);
        const int luma_h   = sc_px(12, dpi);
        const int luma_gap = sc_px(4, dpi);

        const int avail_w = (box.right - box.left) - cp * 2;
        const int sw = (avail_w - 4) / 3;
        const int sy0 = box.top + cp;
        const int sy1 = sy0 + sel_h;
        for (int i = 0; i < 3; ++i) {
            l.btn_wheel_sel[i] = { box.left + cp + i * (sw + 2), sy0, box.left + cp + i * (sw + 2) + sw, sy1 };
        }

        const int w_top     = sy1 + sc_px(6, dpi);
        const int w_avail_h = wheels_bot - w_top - luma_h - luma_gap;
        if (w_avail_h < sc_px(32, dpi)) return;

        const int dia = (std::min)(avail_w - sc_px(8, dpi), w_avail_h);
        const int wx  = box.left + cp + (avail_w - dia) / 2;
        const int wy  = w_top + (w_avail_h - dia) / 2;
        const int idx = clamp_i(m_active_wheel, 0, 2);

        l.wheel_rc[idx]      = { wx, wy, wx + dia, wy + dia };
        const int ly         = wy + dia + luma_gap;
        l.wheel_luma_rc[idx] = { box.left + cp + sc_px(6, dpi), ly, box.right - cp - sc_px(6, dpi), ly + luma_h };
    };

    // 2. Body regimes
    if (eff == kViewBoth && l.can_dual) {
        // Dual View: Curves (left 44%) + Wheels & Sliders (right 56%)
        l.show_curves  = true;
        l.show_wheels  = true;
        l.show_sliders = true;
        l.slider_count = 4;

        const int c_w = static_cast<int>(aw * 0.44f);
        l.curves_card = { area.left, area.top, area.left + c_w - gap / 2, area.bottom };
        l.wheels_card = { l.curves_card.right + gap, area.top, area.right, area.bottom };
        l.sliders_card = l.wheels_card;

        // Curves card internals
        {
            const int cp = sc_px(6, dpi);
            const int ch_y0 = l.curves_card.top + cp;
            const int ch_y1 = ch_y0 + sc_px(21, dpi);
            const int rch_w = sc_px(54, dpi);
            l.btn_reset_ch = { l.curves_card.right - cp - rch_w, ch_y0, l.curves_card.right - cp, ch_y1 };
            const int ch_avail = l.btn_reset_ch.left - (l.curves_card.left + cp) - sc_px(4, dpi);
            const int mw = (std::min)(sc_px(48, dpi), ch_avail * 38 / 100);
            const int sw = (std::min)(sc_px(28, dpi), (ch_avail - mw - 9) / 3);
            int cx = l.curves_card.left + cp;
            l.btn_ch[0] = { cx, ch_y0, cx + mw, ch_y1 }; cx += mw + 3;
            for (int i = 1; i < 4; ++i) {
                l.btn_ch[i] = { cx, ch_y0, cx + sw, ch_y1 };
                cx += sw + 3;
            }

            const int ro_y0 = ch_y1 + sc_px(4, dpi);
            const int ro_y1 = ro_y0 + sc_px(15, dpi);
            l.rc_curve_readout = { l.curves_card.left + cp, ro_y0, l.curves_card.right - cp, ro_y1 };

            const int plot_top = ro_y1 + sc_px(4, dpi);
            const int pav_w = (l.curves_card.right - l.curves_card.left) - cp * 2;
            const int pav_h = (l.curves_card.bottom - cp) - plot_top;
            const int side  = (std::max)(sc_px(48, dpi), (std::min)(pav_w, pav_h));
            const int ox    = l.curves_card.left + cp + (pav_w - side) / 2;
            const int oy    = plot_top + (std::max)(0, (pav_h - side) / 2);
            l.curve_plot = { ox, oy, ox + side, oy + side };
        }

        // Wheels card internals (3 wheels top + 4 sliders bottom)
        {
            const int wp = sc_px(6, dpi);
            const int sl_h = sc_px(20, dpi);
            const int sl_top = l.wheels_card.bottom - wp - sl_h * 4;
            RECT sl_box{ l.wheels_card.left, sl_top - wp, l.wheels_card.right, l.wheels_card.bottom };
            layout_sliders_in_rect(sl_box, 4, wp);
            layout_three_wheels_in_rect(l.wheels_card, wp, sl_top - sc_px(6, dpi));
        }
    } else if (l.short_wide) {
        // Short Wide Bottom Dock (e.g. 1200x120 / 1200x140):
        // Active visual (Curves OR 3 Wheels) on left, 4 Tone Sliders in separate right column (>= 12px gap)
        const int split_gap = sc_px(12, dpi);
        const int right_w   = std::clamp(
            static_cast<int>(aw * 0.34f),
            sc_px(200, dpi),
            (std::max)(sc_px(200, dpi), aw - sc_px(220, dpi) - split_gap));
        const int left_right = area.right - right_w - split_gap;

        const RECT left_box{ area.left, area.top, left_right, area.bottom };
        l.sliders_card          = { left_right + split_gap, area.top, area.right, area.bottom };
        l.show_sliders          = true;
        l.sliders_separate_card = true;
        l.slider_count          = 4;
        layout_sliders_in_rect(l.sliders_card, 4, sc_px(4, dpi));

        if (eff == kViewCurves) {
            l.show_curves = true;
            l.show_wheels = false;
            l.curves_card = left_box;

            const int cp      = sc_px(4, dpi);
            const int strip_w = sc_px(76, dpi);
            const int inner_h = (left_box.bottom - left_box.top) - cp * 2;
            const int row_gap = sc_px(3, dpi);
            const int row_h   = (std::max)(sc_px(14, dpi), (inner_h - row_gap * 2) / 3);

            // Left control strip inside curves_card: Row 0 = Master, Row 1 = R/G/B, Row 2 = Reset Ch
            const int sx0 = left_box.left + cp;
            const int sy0 = left_box.top + cp;
            l.btn_ch[0] = { sx0, sy0, sx0 + strip_w, sy0 + row_h };

            const int r1y0 = sy0 + row_h + row_gap;
            const int r1y1 = r1y0 + row_h;
            const int sw   = (strip_w - 4) / 3;
            for (int i = 0; i < 3; ++i) {
                l.btn_ch[i + 1] = { sx0 + i * (sw + 2), r1y0, sx0 + i * (sw + 2) + sw, r1y1 };
            }

            const int r2y0 = r1y1 + row_gap;
            const int r2y1 = (std::min)(static_cast<int>(left_box.bottom) - cp, r2y0 + row_h);
            l.btn_reset_ch = { sx0, r2y0, sx0 + strip_w, r2y1 };

            // Large Curve Plot immediately to the right of control strip
            const int px0     = sx0 + strip_w + sc_px(6, dpi);
            const int max_pw  = (std::max)(1, static_cast<int>(left_box.right - cp) - px0);
            const int plot_h  = (std::max)(1, inner_h);
            const int ideal_w = static_cast<int>(static_cast<float>(plot_h) * 1.45f);
            const int plot_w  = (std::max)(1, (std::min)(max_pw, ideal_w));
            l.curve_plot      = { px0, sy0, px0 + plot_w, sy0 + plot_h };

            // Optional readout to the right of the curve plot if generous width remains
            const int ro_x0 = l.curve_plot.right + sc_px(8, dpi);
            if ((left_box.right - cp) - ro_x0 >= sc_px(100, dpi)) {
                l.rc_curve_readout = { ro_x0, sy0, left_box.right - cp, left_box.bottom - cp };
            }
        } else {
            l.show_curves = false;
            l.show_wheels = true;
            l.wheels_card = left_box;
            layout_three_wheels_in_rect(l.wheels_card, sc_px(4, dpi), left_box.bottom - sc_px(4, dpi));
        }
    } else if (eff == kViewCurves) {
        // Compact Vertical / Square Dock — Curves Tab
        l.show_curves = true;
        l.show_wheels = false;
        l.curves_card = area;

        const int cp = sc_px(6, dpi);
        const int ch_y0 = area.top + cp;
        const int ch_y1 = ch_y0 + sc_px(20, dpi);
        const int inner_w = aw - cp * 2;
        const int rch_w = sc_px(inner_w >= sc_px(240, dpi) ? 52 : 34, dpi);
        l.btn_reset_ch = { area.right - cp - rch_w, ch_y0, area.right - cp, ch_y1 };

        const int ch_avail = l.btn_reset_ch.left - (area.left + cp) - sc_px(4, dpi);
        const int mw = (std::max)(sc_px(28, dpi), (std::min)(sc_px(48, dpi), ch_avail * 36 / 100));
        const int sw = (std::max)(sc_px(18, dpi), (std::min)(sc_px(28, dpi), (ch_avail - mw - 6) / 3));
        int cx = area.left + cp;
        l.btn_ch[0] = { cx, ch_y0, cx + mw, ch_y1 }; cx += mw + 2;
        for (int i = 1; i < 4; ++i) {
            l.btn_ch[i] = { cx, ch_y0, (std::min)(static_cast<int>(l.btn_reset_ch.left) - 2, cx + sw), ch_y1 };
            cx += sw + 2;
        }

        int plot_top = ch_y1 + sc_px(4, dpi);
        // Only show readout row when height leaves plenty of space (>= 150px for curve)
        if ((area.bottom - cp) - plot_top >= sc_px(176, dpi)) {
            l.rc_curve_readout = { area.left + cp, plot_top, area.right - cp, plot_top + sc_px(15, dpi) };
            plot_top = l.rc_curve_readout.bottom + sc_px(4, dpi);
        }

        // Show 2 clean quick sliders (Contrast + Saturation) below curve ONLY if curve stays >= 150px tall
        int plot_bot = area.bottom - cp;
        const int rem_h = plot_bot - plot_top;
        if (rem_h >= sc_px(210, dpi)) {
            const int sl_h   = sc_px(20, dpi);
            const int sl_top = area.bottom - cp - sl_h * 2;
            l.show_sliders   = true;
            l.slider_count   = 2;
            l.sliders_card   = area;
            RECT sl_box{ area.left, sl_top - cp, area.right, area.bottom };
            layout_sliders_in_rect(sl_box, 2, cp);
            plot_bot = sl_top - sc_px(6, dpi);
        }

        const int pav_w = (std::max)(1, inner_w);
        const int pav_h = (std::max)(1, plot_bot - plot_top);
        const int pw = (pav_w > pav_h) ? (std::min)(pav_w, static_cast<int>(static_cast<float>(pav_h) * 1.25f)) : pav_w;
        const int ph = (pav_w < pav_h) ? (std::min)(pav_h, static_cast<int>(static_cast<float>(pav_w) * 1.15f)) : pav_h;
        const int ox = area.left + cp + (pav_w - pw) / 2;
        const int oy = plot_top + (pav_h - ph) / 2;
        l.curve_plot = { ox, oy, ox + pw, oy + ph };
    } else if (eff == kViewWheels) {
        // Compact Vertical / Square Dock — 3-Way Wheels Tab
        l.show_curves = false;
        l.show_wheels = true;
        l.wheels_card = area;

        const int cp = sc_px(6, dpi);
        int wheels_bot = area.bottom - cp;
        if (!l.need_tone_tab) {
            const int sl_h   = sc_px(lh >= 320.0f ? 21 : 17, dpi);
            const int sl_top = area.bottom - cp - sl_h * 4;
            l.show_sliders   = true;
            l.slider_count   = 4;
            l.sliders_card   = area;
            RECT sl_box{ area.left, sl_top - cp, area.right, area.bottom };
            layout_sliders_in_rect(sl_box, 4, cp);
            wheels_bot = sl_top - sc_px(6, dpi);
        }

        if (l.single_wheel_mode) {
            layout_single_wheel_in_rect(l.wheels_card, cp, wheels_bot);
        } else {
            layout_three_wheels_in_rect(l.wheels_card, cp, wheels_bot);
        }
    } else {
        // Compact Tone Sub-Tab (kViewTone, when height < 235 and narrow)
        l.show_curves           = false;
        l.show_wheels           = false;
        l.show_sliders          = true;
        l.sliders_separate_card = true;
        l.slider_count          = 4;
        l.sliders_card          = area;
        layout_sliders_in_rect(l.sliders_card, 4, sc_px(6, dpi));
    }

    return l;
}

GradeDockWindow::Layout GradeDockWindow::compute_layout(int client_w, int client_h, float dpi) const noexcept {
    return compute_layout_for(client_w, client_h, dpi, m_view_mode.load(std::memory_order_relaxed));
}

void GradeDockWindow::audit_layout(const Layout& lay, int client_w, int client_h, GradeLayoutAudit& out) noexcept {
    out.width                = client_w;
    out.height               = client_h;
    out.effective_mode       = lay.effective_mode;
    out.overlap_count        = 0;
    out.out_of_bounds_count  = 0;
    out.curve_w              = rect_valid(lay.curve_plot) ? (lay.curve_plot.right - lay.curve_plot.left) : 0;
    out.curve_h              = rect_valid(lay.curve_plot) ? (lay.curve_plot.bottom - lay.curve_plot.top) : 0;
    out.min_wheel_dia        = 0;
    out.sliders_left         = rect_valid(lay.sliders_card) ? lay.sliders_card.left : 0;
    out.left_panel_right     = lay.show_curves ? lay.curves_card.right : (lay.show_wheels ? lay.wheels_card.right : 0);
    out.visible_slider_count = lay.show_sliders ? lay.slider_count : 0;

    std::vector<RECT> items;
    items.reserve(48);

    auto add_rect = [&](const RECT& rc) {
        if (!rect_valid(rc)) return;
        if (rc.left < 0 || rc.top < 0 || rc.right > client_w || rc.bottom > client_h) {
            ++out.out_of_bounds_count;
        }
        items.push_back(rc);
    };

    // Top bar items
    add_rect(lay.btn_slot_prev);
    add_rect(lay.rc_slot_label);
    add_rect(lay.btn_slot_next);
    for (int i = 0; i < lay.tab_count; ++i) add_rect(lay.btn_tab[i]);
    add_rect(lay.btn_reset);
    add_rect(lay.btn_export);
    add_rect(lay.btn_close);

    // Curves items
    if (lay.show_curves) {
        for (int i = 0; i < 4; ++i) add_rect(lay.btn_ch[i]);
        add_rect(lay.btn_reset_ch);
        add_rect(lay.rc_curve_readout);
        add_rect(lay.curve_plot);
    }

    // Wheels items
    if (lay.show_wheels) {
        int min_d = 99999;
        for (int i = 0; i < 3; ++i) {
            add_rect(lay.btn_wheel_sel[i]);
            add_rect(lay.wheel_hdr_rc[i]);
            if (rect_valid(lay.wheel_rc[i])) {
                add_rect(lay.wheel_rc[i]);
                const int d = (std::min)(static_cast<int>(lay.wheel_rc[i].right - lay.wheel_rc[i].left),
                                         static_cast<int>(lay.wheel_rc[i].bottom - lay.wheel_rc[i].top));
                if (d < min_d) min_d = d;
            }
            add_rect(lay.wheel_luma_rc[i]);
        }
        out.min_wheel_dia = (min_d < 99999) ? min_d : 0;
    }

    // Sliders items
    if (lay.show_sliders) {
        for (int i = 0; i < lay.slider_count && i < 4; ++i) {
            add_rect(lay.slider_row[i]);
        }
    }

    // Footer
    if (lay.show_footer) {
        add_rect(lay.footer);
    }

    // Pairwise intersection audit across EVERY visible control
    for (size_t i = 0; i < items.size(); ++i) {
        for (size_t j = i + 1; j < items.size(); ++j) {
            if (rects_overlap(items[i], items[j])) {
                ++out.overlap_count;
            }
        }
    }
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

            const float blend = std::pow(sat, 0.85f);
            const float ctr = 0.13f;
            float r = ctr + (hr * 0.86f - ctr) * blend;
            float g = ctr + (hg * 0.86f - ctr) * blend;
            float b = ctr + (hb * 0.86f - ctr) * blend;

            if (std::abs(d - 0.5f) * rad < 0.65f ||
                (std::abs(dx) * rad < 0.55f && d < 0.96f) ||
                (std::abs(dy) * rad < 0.55f && d < 0.96f)) {
                r = r * 0.82f + 0.28f * 0.18f;
                g = g * 0.82f + 0.34f * 0.18f;
                b = b * 0.82f + 0.44f * 0.18f;
            }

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

void GradeDockWindow::draw_top_bar(
    HDC dc, const Layout& lay, const BakedGradeSlot& baked,
    const BoundObjectTarget& bound, float dpi) {
    fill_rect_solid(dc, lay.top_bar, kColTopBar);
    draw_line(dc, lay.top_bar.left, lay.top_bar.bottom - 1, lay.top_bar.right, lay.top_bar.bottom - 1, kColBorder);

    draw_pill(dc, lay.btn_slot_prev, L"<", false, kColCyan, m_font_ui);
    draw_pill(dc, lay.btn_slot_next, L">", false, kColCyan, m_font_ui);

    fill_rect_solid(dc, lay.rc_slot_label, bound.active ? kColBtnBound : kColCard);
    draw_frame(dc, lay.rc_slot_label, bound.active ? kColGreen : (baked.active ? kColCyan : kColBorder));
    {
        wchar_t sbuf[64];
        if (bound.active) {
            if (!bound.display_label.empty()) {
                wcsncpy_s(sbuf, bound.display_label.c_str(), _TRUNCATE);
            } else {
                wcsncpy_s(sbuf, tr(L"Object"), _TRUNCATE);
            }
        } else {
            const int lbl_w = lay.rc_slot_label.right - lay.rc_slot_label.left;
            if (lbl_w < sc_px(54, dpi)) {
                std::swprintf(sbuf, 64, L"S%d", active_slot() + 1);
            } else {
                std::swprintf(sbuf, 64, L"%ls %d", tr(L"Slot"), active_slot() + 1);
            }
        }
        HGDIOBJ of = SelectObject(dc, m_font_title);
        SetTextColor(dc, bound.active ? kColGreen : (baked.active ? kColCyan : kColText));
        RECT trc = lay.rc_slot_label;
        trc.left += 2;
        trc.right -= 2;
        DrawTextW(dc, sbuf, -1, &trc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        SelectObject(dc, of);
        if (baked.active) {
            const int d = sc_px(4, dpi);
            RECT dot{ lay.rc_slot_label.right - d - 2, lay.rc_slot_label.top + 2,
                      lay.rc_slot_label.right - 2, lay.rc_slot_label.top + 2 + d };
            fill_rect_solid(dc, dot, kColGreen);
        }
    }

    auto mode_label = [&](int m) -> const wchar_t* {
        switch (m) {
            case kViewCurves: return tr(L"Curves");
            case kViewWheels: return tr(L"Wheels");
            case kViewBoth:   return tr(L"Both");
            case kViewTone:   return tr(L"Basic");
            default:          return L"";
        }
    };
    for (int i = 0; i < lay.tab_count; ++i) {
        const int m = lay.tab_modes[i];
        draw_pill(dc, lay.btn_tab[i], mode_label(m), lay.effective_mode == m, kColCyan, m_font_ui);
    }

    draw_pill(dc, lay.btn_reset, tr(L"Reset"), false, kColAmber, m_font_ui);
    if (rect_valid(lay.btn_export)) {
        const int ew = lay.btn_export.right - lay.btn_export.left;
        draw_pill(dc, lay.btn_export, (ew >= sc_px(66, dpi)) ? tr(L"Export .cube") : L".cube",
                  false, kColGreen, m_font_ui);
    }
    if (rect_valid(lay.btn_close)) {
        fill_rect_solid(dc, lay.btn_close, m_hover_close ? kColCloseHoverBg : kColBtnBg);
        draw_frame(dc, lay.btn_close, m_hover_close ? kColCloseHoverBorder : kColBorder);
        const int cx = (lay.btn_close.left + lay.btn_close.right) / 2;
        const int cy = (lay.btn_close.top  + lay.btn_close.bottom) / 2;
        const int half = (std::max)(3, (std::min)(
            static_cast<int>(lay.btn_close.right - lay.btn_close.left),
            static_cast<int>(lay.btn_close.bottom - lay.btn_close.top)) / 4);
        const int pen_w = (dpi >= 1.5f) ? 2 : 1;
        const COLORREF x_col = m_hover_close ? RGB(255, 245, 246) : kColText;
        draw_line(dc, cx - half, cy - half, cx + half + 1, cy + half + 1, x_col, PS_SOLID, pen_w);
        draw_line(dc, cx + half, cy - half, cx - half - 1, cy + half + 1, x_col, PS_SOLID, pen_w);
    }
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
    const int rchw = lay.btn_reset_ch.right - lay.btn_reset_ch.left;
    draw_pill(dc, lay.btn_reset_ch, (rchw >= sc_px(44, dpi)) ? tr(L"Reset Ch") : tr(L"Reset"),
              false, kColAmber, m_font_ui);

    if (rect_valid(lay.rc_curve_readout)) {
        HGDIOBJ of = SelectObject(dc, m_font_mono);
        SetTextColor(dc, kColMuted);
        wchar_t rbuf[96];
        const auto& pts = data.curves[static_cast<size_t>(m_active_ch)];
        if (m_drag_target == DragTarget::CurvePoint && m_drag_pt_idx >= 0 &&
            m_drag_pt_idx < static_cast<int>(pts.size())) {
            const auto& pt = pts[static_cast<size_t>(m_drag_pt_idx)];
            std::swprintf(rbuf, 96, L"Pt #%d  In:%.3f Out:%.3f",
                          m_drag_pt_idx + 1, static_cast<double>(pt.x), static_cast<double>(pt.y));
            SetTextColor(dc, kChColors[m_active_ch]);
        } else if (m_hover_pt_idx >= 0 && m_hover_pt_idx < static_cast<int>(pts.size())) {
            const auto& pt = pts[static_cast<size_t>(m_hover_pt_idx)];
            std::swprintf(rbuf, 96, L"Pt #%d  In:%.3f Out:%.3f",
                          m_hover_pt_idx + 1, static_cast<double>(pt.x), static_cast<double>(pt.y));
            SetTextColor(dc, kColText);
        } else if (m_cursor_in_curve) {
            std::swprintf(rbuf, 96, L"In:%.3f Out:%.3f",
                          static_cast<double>(m_cursor_in_x), static_cast<double>(m_cursor_in_y));
        } else {
            std::swprintf(rbuf, 96, L"%ls (%zu/%d)", ch_labels[m_active_ch], pts.size(), kMaxCurvePoints);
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
        if (hpen) {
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
            DeleteObject(hpen);
        }
    }

    for (int i = 1; i <= 3; ++i) {
        const int gx = plot.left + (pw * i) / 4;
        const int gy = plot.top  + (ph * i) / 4;
        draw_line(dc, gx, plot.top, gx, plot.bottom, kColGrid, PS_SOLID);
        draw_line(dc, plot.left, gy, plot.right, gy, kColGrid, PS_SOLID);
    }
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
        if (pen) {
            HGDIOBJ op = SelectObject(dc, pen);
            Polyline(dc, poly.data(), 256);
            SelectObject(dc, op);
            DeleteObject(pen);
        }
    };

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

    {
        std::array<float, 256> active_lut{};
        if (m_active_ch == kGradeChMaster) {
            active_lut = baked.lut_master;
        } else {
            bake_monotone_curve_256(data.curves[static_cast<size_t>(m_active_ch)], active_lut);
        }
        draw_curve_lut(active_lut, kChColors[m_active_ch], (std::max)(2, sc_px(2, dpi)));
    }

    const auto& pts = data.curves[static_cast<size_t>(m_active_ch)];
    for (size_t i = 0; i < pts.size(); ++i) {
        const int px = plot.left + static_cast<int>(std::lround(pts[i].x * static_cast<float>(pw - 1)));
        const int py = plot.bottom - 1 - static_cast<int>(std::lround(pts[i].y * static_cast<float>(ph - 1)));
        const bool is_active = (m_drag_target == DragTarget::CurvePoint && m_drag_pt_idx == static_cast<int>(i))
                            || (m_hover_pt_idx == static_cast<int>(i));
        const int rad = sc_px(is_active ? 6 : 4, dpi);

        HBRUSH br = CreateSolidBrush(is_active ? kChColors[m_active_ch] : kColPlotBg);
        HPEN   pn = CreatePen(PS_SOLID, (std::max)(2, sc_px(2, dpi)), is_active ? RGB(255, 255, 255) : kChColors[m_active_ch]);
        if (br && pn) {
            HGDIOBJ ob = SelectObject(dc, br);
            HGDIOBJ op = SelectObject(dc, pn);
            Ellipse(dc, px - rad, py - rad, px + rad + 1, py + rad + 1);
            SelectObject(dc, op);
            SelectObject(dc, ob);
        }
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

    if (lay.single_wheel_mode) {
        for (int i = 0; i < 3; ++i) {
            draw_pill(dc, lay.btn_wheel_sel[i], w_names[i], m_active_wheel == i, kColCyan, m_font_ui);
        }
    }

    for (int i = 0; i < 3; ++i) {
        const RECT& wrc = lay.wheel_rc[i];
        if (!rect_valid(wrc)) continue;

        const int dia = wrc.right - wrc.left;
        if (dia < 16) continue;

        ensure_wheel_dib(dia);

        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth       = m_wheel_dib_size;
        bmi.bmiHeader.biHeight      = -m_wheel_dib_size;
        bmi.bmiHeader.biPlanes      = 1;
        bmi.bmiHeader.biBitCount    = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        if (rect_valid(lay.wheel_hdr_rc[i])) {
            HGDIOBJ of = SelectObject(dc, m_font_ui);
            SetTextColor(dc, kColText);
            RECT trc = lay.wheel_hdr_rc[i];
            DrawTextW(dc, w_names[i], -1, &trc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            SelectObject(dc, of);
        }

        SetDIBitsToDevice(dc, wrc.left, wrc.top, m_wheel_dib_size, m_wheel_dib_size,
                          0, 0, 0, m_wheel_dib_size, m_wheel_dib.data(), &bmi, DIB_RGB_COLORS);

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
        const float mag = (std::min)(1.0f, std::sqrt(ws[i]->dx * ws[i]->dx + ws[i]->dy * ws[i]->dy));
        float hr = 1.0f, hg = 1.0f, hb = 1.0f;
        hsv_to_rgb_f(hue, mag, 0.92f, hr, hg, hb);
        const COLORREF puck_col = RGB(to_u8(hr), to_u8(hg), to_u8(hb));

        const int pr = sc_px(dia < sc_px(56, dpi) ? 4 : 5, dpi);
        HBRUSH br = CreateSolidBrush(puck_col);
        HPEN   pn = CreatePen(PS_SOLID, (std::max)(2, sc_px(2, dpi)), RGB(255, 255, 255));
        if (br && pn) {
            HGDIOBJ ob = SelectObject(dc, br);
            HGDIOBJ op = SelectObject(dc, pn);
            Ellipse(dc, px - pr, py - pr, px + pr + 1, py + pr + 1);
            SelectObject(dc, op);
            SelectObject(dc, ob);
        }
        if (pn) DeleteObject(pn);
        if (br) DeleteObject(br);

        const RECT& lrc = lay.wheel_luma_rc[i];
        if (rect_valid(lrc)) {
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
}

void GradeDockWindow::draw_sliders_group(HDC dc, const Layout& lay, const GradeSlotData& data, float dpi) {
    if (!lay.show_sliders || lay.slider_count <= 0) return;

    if (lay.sliders_separate_card) {
        fill_rect_solid(dc, lay.sliders_card, kColCard);
        draw_frame(dc, lay.sliders_card, kColBorder);
    }

    const wchar_t* s_names[4] = { tr(L"Contrast"), tr(L"Saturation"), tr(L"Temp"), tr(L"Tint") };
    const float    s_vals[4]  = { data.contrast, data.saturation, data.temp, data.tint };
    const COLORREF s_pos[4]   = { kColCyan, kColGreen, RGB(245, 166, 68), RGB(74, 222, 128) };
    const COLORREF s_neg[4]   = { kColCyan, RGB(148, 163, 184), RGB(76, 158, 250), RGB(224, 98, 224) };

    const int count = (std::min)(lay.slider_count, 4);
    for (int i = 0; i < count; ++i) {
        const RECT& row = lay.slider_row[i];
        const RECT& trk = lay.slider_rc[i];
        if (!rect_valid(row) || trk.right <= trk.left + 8) continue;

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
        RECT thumb{ tx - sc_px(2, dpi), trk.top, tx + sc_px(2, dpi) + 1, trk.bottom };
        fill_rect_solid(dc, thumb, RGB(240, 245, 252));

        SelectObject(dc, m_font_mono);
        SetTextColor(dc, std::abs(s_vals[i]) > 1e-3f ? kColText : kColMuted);
        wchar_t vbuf[24];
        std::swprintf(vbuf, 24, L"%+.2f", static_cast<double>(s_vals[i]));
        RECT vrc{ trk.right + sc_px(3, dpi), row.top, row.right, row.bottom };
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
        fill_rect_solid(hdc, rc, kColBg);
        EndPaint(hwnd, &ps);
        return;
    }

    HGDIOBJ old_bmp = SelectObject(mem_dc, mem_bmp);
    SetBkMode(mem_dc, TRANSPARENT);

    const float dpi = query_dpi_scale(hwnd);
    ensure_fonts(dpi);

    fill_rect_solid(mem_dc, rc, kColBg);

    const BoundObjectTarget bound = g_grade_store ? g_grade_store->bound_object()     : BoundObjectTarget{};
    const GradeSlotData     data  = g_grade_store ? g_grade_store->get_active_data()  : GradeSlotData{};
    const BakedGradeSlot    baked = g_grade_store ? g_grade_store->get_active_baked() : BakedGradeSlot{};
    const ScopeSnapshot     snap  = g_gpu_engine  ? g_gpu_engine->latest_scopes()     : ScopeSnapshot{};
    m_last_hist_seq = snap.frame_seq;

    const Layout lay = compute_layout(W, H, dpi);
    draw_top_bar(mem_dc, lay, baked, bound, dpi);
    if (lay.show_curves)  draw_curves_panel(mem_dc, lay, data, baked, snap, dpi);
    if (lay.show_wheels)  draw_wheels_panel(mem_dc, lay, data, dpi);
    if (lay.show_sliders) draw_sliders_group(mem_dc, lay, data, dpi);

    if (lay.show_footer && rect_valid(lay.footer)) {
        HGDIOBJ of = SelectObject(mem_dc, m_font_mono);
        const uint64_t now_ms = GetTickCount64();
        std::wstring status_snap;
        bool show_msg = false;
        {
            std::lock_guard<std::mutex> lk(m_status_mtx);
            if (!m_status_msg.empty() && now_ms < m_status_expire_ms) {
                status_snap = m_status_msg;
                show_msg = true;
            }
        }
        SetTextColor(mem_dc, show_msg ? kColGreen : kColMuted);
        wchar_t status[180];
        if (show_msg) {
            wcsncpy_s(status, status_snap.c_str(), _TRUNCATE);
        } else if (bound.active) {
            std::swprintf(status, 180,
                          L"%ls | v%llu | %ls",
                          bound.display_label.empty() ? tr(L"Object") : bound.display_label.c_str(),
                          static_cast<unsigned long long>(baked.version),
                          baked.active ? L"ACTIVE" : L"NEUTRAL");
        } else {
            std::swprintf(status, 180,
                          L"%ls %d | v%llu | %ls",
                          tr(L"Slot"),
                          active_slot() + 1,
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

    wchar_t file_buf[MAX_PATH]{};
    if (g_grade_store->is_object_bound()) {
        wcsncpy_s(file_buf, L"Aul2Box_Object_Grade.cube", _TRUNCATE);
    } else {
        std::swprintf(file_buf, MAX_PATH, L"Aul2Box_Grade_Slot%d.cube", active_slot() + 1);
    }

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner   = hwnd;
    ofn.lpstrFilter = L"Adobe 3D LUT (*.cube)\0*.cube\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile   = file_buf;
    ofn.nMaxFile    = MAX_PATH;
    ofn.lpstrDefExt = L"cube";
    ofn.Flags       = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

    if (GetSaveFileNameW(&ofn)) {
        const int grid_sz = get_lut_grid_size();
        if (g_grade_store->export_active_cube_lut(file_buf, grid_sz)) {
            wchar_t prefix[48];
            std::swprintf(prefix, 48, L"Exported %dx%dx%d .cube: ", grid_sz, grid_sz, grid_sz);
            set_status_message((std::wstring(prefix) + file_buf).c_str(), 5000ULL);
        } else {
            set_status_message(L"Failed to write .cube file", 4000ULL);
        }
    }
}

void GradeDockWindow::update_drag(int x, int y, const Layout& lay) {
    if (!g_grade_store || m_drag_target == DragTarget::None) return;
    GradeSlotData data = g_grade_store->get_active_data();

    if (m_drag_target == DragTarget::CurvePoint) {
        auto& pts = data.curves[static_cast<size_t>(m_active_ch)];
        if (m_drag_pt_idx < 0 || m_drag_pt_idx >= static_cast<int>(pts.size())) return;
        const RECT& plot = lay.curve_plot;
        if (!rect_valid(plot)) return;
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
        g_grade_store->set_active_data(data, true);
        notify_grade_changed(false);
        return;
    }

    auto set_wheel_from_xy = [&](int w_idx, WheelState& w) {
        const RECT& rc = lay.wheel_rc[w_idx];
        if (!rect_valid(rc)) return;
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

    g_grade_store->set_active_data(data, true);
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
        if (g_grade_store->is_object_bound()) {
            set_active_slot(active_slot());
        } else {
            set_active_slot((active_slot() + kGradeSlotCount - 1) % kGradeSlotCount);
        }
        return;
    }
    if (pt_in_rect(x, y, lay.btn_slot_next)) {
        if (g_grade_store->is_object_bound()) {
            set_active_slot(active_slot());
        } else {
            set_active_slot((active_slot() + 1) % kGradeSlotCount);
        }
        return;
    }
    for (int i = 0; i < lay.tab_count; ++i) {
        if (pt_in_rect(x, y, lay.btn_tab[i])) {
            set_view_mode(lay.tab_modes[i]);
            return;
        }
    }
    if (pt_in_rect(x, y, lay.btn_reset)) {
        g_grade_store->reset_active();
        set_status_message(L"Reset to neutral", 2000ULL);
        notify_grade_changed(true);
        return;
    }
    if (pt_in_rect(x, y, lay.btn_export)) {
        do_export_cube(hwnd);
        return;
    }
    if (pt_in_rect(x, y, lay.btn_close)) {
        do_hide_on_ui_thread();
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
            g_grade_store->reset_active_channel(m_active_ch);
            notify_grade_changed(true);
            return;
        }
        if (pt_in_rect(x, y, lay.curve_plot)) {
            GradeSlotData data = g_grade_store->get_active_data();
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
                    g_grade_store->set_active_data(data, true);
                    if (inserted_idx >= 0) {
                        m_drag_target = DragTarget::CurvePoint;
                        m_drag_pt_idx = inserted_idx;
                        SetCapture(hwnd);
                    }
                    notify_grade_changed(false);
                }
            }
            return;
        }
    }

    // Wheels interactions
    if (lay.show_wheels) {
        if (lay.single_wheel_mode) {
            for (int i = 0; i < 3; ++i) {
                if (pt_in_rect(x, y, lay.btn_wheel_sel[i])) {
                    m_active_wheel = i;
                    request_repaint();
                    return;
                }
            }
        }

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
    }

    // Sliders interactions (works in Dual, Short Wide, Compact Wheels, Compact Curves, and Tone Tab)
    if (lay.show_sliders) {
        static const DragTarget kSliderTargets[4] = {
            DragTarget::SliderContrast, DragTarget::SliderSaturation, DragTarget::SliderTemp, DragTarget::SliderTint
        };
        const int count = (std::min)(lay.slider_count, 4);
        for (int i = 0; i < count; ++i) {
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
    GradeSlotData data = g_grade_store->get_active_data();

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
            g_grade_store->set_active_data(data, true);
            notify_grade_changed(true);
            return;
        }
        if (best_idx == 0) {
            pts.front().y = 0.0f;
            g_grade_store->set_active_data(data, true);
            notify_grade_changed(true);
            return;
        }
        if (best_idx >= 0 && best_idx + 1 == static_cast<int>(pts.size())) {
            pts.back().y = 1.0f;
            g_grade_store->set_active_data(data, true);
            notify_grade_changed(true);
            return;
        }
    }

    if (lay.show_wheels) {
        WheelState* ws[3] = { &data.lift, &data.gamma, &data.gain };
        for (int i = 0; i < 3; ++i) {
            if (pt_in_rect(x, y, lay.wheel_rc[i])) {
                ws[i]->dx = 0.0f;
                ws[i]->dy = 0.0f;
                g_grade_store->set_active_data(data, true);
                notify_grade_changed(true);
                return;
            }
            if (pt_in_rect(x, y, lay.wheel_luma_rc[i])) {
                ws[i]->luma = 0.0f;
                g_grade_store->set_active_data(data, true);
                notify_grade_changed(true);
                return;
            }
        }
    }

    if (lay.show_sliders) {
        float* sliders[4] = { &data.contrast, &data.saturation, &data.temp, &data.tint };
        const int count = (std::min)(lay.slider_count, 4);
        for (int i = 0; i < count; ++i) {
            if (pt_in_rect(x, y, lay.slider_row[i])) {
                *sliders[i] = 0.0f;
                g_grade_store->set_active_data(data, true);
                notify_grade_changed(true);
                return;
            }
        }
    }
}

void GradeDockWindow::on_lbutton_dblclk(HWND hwnd, int x, int y) {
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

    if (!m_mouse_tracking) {
        TRACKMOUSEEVENT tme{};
        tme.cbSize    = sizeof(tme);
        tme.dwFlags   = TME_LEAVE;
        tme.hwndTrack = hwnd;
        if (TrackMouseEvent(&tme)) {
            m_mouse_tracking = true;
        }
    }

    const bool hover_close = pt_in_rect(x, y, lay.btn_close);
    bool need_repaint = false;
    if (hover_close != m_hover_close) {
        m_hover_close = hover_close;
        need_repaint  = true;
    }

    if (lay.show_curves && pt_in_rect(x, y, lay.curve_plot) && g_grade_store) {
        const RECT& plot = lay.curve_plot;
        const int pw = (std::max)(static_cast<int>(plot.right - plot.left) - 1, 1);
        const int ph = (std::max)(static_cast<int>(plot.bottom - plot.top) - 1, 1);
        m_cursor_in_curve = true;
        m_cursor_in_x = std::clamp(static_cast<float>(x - plot.left) / static_cast<float>(pw), 0.0f, 1.0f);
        m_cursor_in_y = std::clamp(1.0f - static_cast<float>(y - plot.top) / static_cast<float>(ph), 0.0f, 1.0f);

        const GradeSlotData data = g_grade_store->get_active_data();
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
        need_repaint = true;
    } else if (m_cursor_in_curve || m_hover_pt_idx >= 0) {
        m_cursor_in_curve = false;
        m_hover_pt_idx = -1;
        need_repaint = true;
    }
    if (need_repaint) {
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

        case WM_SHOWWINDOW:
            if (wp != FALSE) {
                sync_size_to_parent(hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            break;

        case WM_WINDOWPOSCHANGED:
            if (!m_syncing_size && IsWindowVisible(hwnd)) {
                sync_size_to_parent(hwnd);
            }
            break;

        case WM_SIZE:
            if (!m_syncing_size && wp != SIZE_MINIMIZED && IsWindowVisible(hwnd)) {
                sync_size_to_parent(hwnd);
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;

        case 0x02E0: // WM_DPICHANGED
        case 0x02E3: // WM_DPICHANGED_AFTERPARENT
            if (msg == 0x02E0 && !GetParent(hwnd) && lp != 0) {
                const auto* suggested = reinterpret_cast<const RECT*>(lp);
                SetWindowPos(hwnd, nullptr,
                             suggested->left, suggested->top,
                             suggested->right - suggested->left,
                             suggested->bottom - suggested->top,
                             SWP_NOZORDER | SWP_NOACTIVATE);
            } else {
                sync_size_to_parent(hwnd);
            }
            ensure_fonts(query_dpi_scale(hwnd));
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;

        case WM_TIMER:
            if (wp == kTimerId && IsWindowVisible(hwnd) && !IsIconic(hwnd)) {
                bool need_repaint = sync_size_to_parent(hwnd);
                if (g_gpu_engine) {
                    const ScopeSnapshot snap = g_gpu_engine->latest_scopes();
                    if (snap.valid && snap.frame_seq != m_last_hist_seq) {
                        need_repaint = true;
                    }
                }
                {
                    std::lock_guard<std::mutex> lk(m_status_mtx);
                    if (!m_status_msg.empty() && GetTickCount64() >= m_status_expire_ms) {
                        m_status_msg.clear();
                        need_repaint = true;
                    }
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

        case WM_MOUSELEAVE:
            m_mouse_tracking = false;
            if (m_hover_close || m_cursor_in_curve || m_hover_pt_idx >= 0) {
                m_hover_close     = false;
                m_cursor_in_curve = false;
                m_hover_pt_idx    = -1;
                request_repaint();
            }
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

        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) {
                HWND host_main = (g_edit_handle && g_edit_handle->get_host_app_window)
                               ? g_edit_handle->get_host_app_window() : nullptr;
                HWND root = GetAncestor(hwnd, GA_ROOT);
                if (!GetParent(hwnd) || (root && root != hwnd && host_main && root != host_main)) {
                    do_hide_on_ui_thread();
                    return 0;
                }
            }
            break;

        case WM_PAINT:
            if (!m_syncing_size && IsWindowVisible(hwnd)) {
                sync_size_to_parent(hwnd);
            }
            on_paint(hwnd);
            return 0;

        case kMsgPresentPanel:
            do_present_on_ui_thread();
            return 0;

        case kMsgHidePanel:
            do_hide_on_ui_thread();
            return 0;

        case WM_CLOSE:
            // When hosted inside an AviUtl2 container, do not bounce WM_CLOSE back to root
            // (prevents infinite recursion if the host forwards WM_CLOSE to its child).
            reset_interaction_state(hwnd);
            if (!GetParent(hwnd)) {
                ShowWindow(hwnd, SW_HIDE);
            }
            return 0;

        case kMsgFocusChanged:
            try_follow_focused_object();
            return 0;

        case kMsgQueryLayout: {
            auto* out = reinterpret_cast<GradeLayoutAudit*>(lp);
            if (!out) return 0;
            const int w = (out->width > 0) ? out->width : 320;
            const int h = (out->height > 0) ? out->height : 320;
            const float dpi = (wp >= 50 && wp <= 400) ? (static_cast<float>(wp) / 100.0f) : 1.0f;
            const Layout lay = compute_layout_for(w, h, dpi, out->requested_mode);
            audit_layout(lay, w, h, *out);
            return (out->overlap_count == 0 && out->out_of_bounds_count == 0) ? 1 : 0;
        }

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
            m_hwnd.store(nullptr, std::memory_order_release);
            return DefWindowProcW(hwnd, msg, wp, lp);
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace scio
