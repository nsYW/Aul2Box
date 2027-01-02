#pragma once

#include "common_colorio.hpp"
#include "grade_state.hpp"

namespace scio {

struct GradeLayoutAudit {
    int width                = 0;
    int height               = 0;
    int requested_mode       = 0;
    int effective_mode       = 0;
    int overlap_count        = 0;
    int out_of_bounds_count  = 0;
    int curve_w              = 0;
    int curve_h              = 0;
    int min_wheel_dia        = 0;
    int sliders_left         = 0;
    int left_panel_right     = 0;
    int visible_slider_count = 0;
};

class GradeDockWindow {
public:
    static constexpr const wchar_t* kWindowClass = L"ColorIO_GradeDockClass";
    static constexpr const wchar_t* kWindowTitle = L"Aul2Box Grading Panel";

    static constexpr int kViewCurves = 0;
    static constexpr int kViewWheels = 1;
    static constexpr int kViewBoth   = 2;
    static constexpr int kViewTone   = 3;

    static constexpr UINT_PTR kTimerId           = 202;
    static constexpr UINT     kTimerMs           = 250;
    static constexpr UINT     kMsgDestroyPanel   = WM_APP + 2;
    static constexpr UINT     kMsgQueryLayout    = WM_APP + 3;
    static constexpr UINT     kMsgPresentPanel   = WM_APP + 4;
    static constexpr UINT     kMsgFocusChanged   = WM_APP + 5;
    static constexpr UINT     kMsgHidePanel      = WM_APP + 6;

    GradeDockWindow() = default;
    ~GradeDockWindow() = default; // shutdown() MUST be called from UninitializePlugin!

    GradeDockWindow(const GradeDockWindow&) = delete;
    GradeDockWindow& operator=(const GradeDockWindow&) = delete;

    bool create_and_register(HOST_APP_TABLE* host);
    void shutdown();

    void set_view_mode(int mode) noexcept;
    int  view_mode() const noexcept { return m_view_mode.load(std::memory_order_relaxed); }

    void set_active_slot(int slot_idx) noexcept;
    int  active_slot() const noexcept;

    // Show, activate, and bring the docked/floating grading panel to the user's attention
    void present_and_focus() noexcept;
    void hide_panel() noexcept;
    bool is_panel_visible() const noexcept;
    bool toggle_panel() noexcept;
    void notify_host_focus_changed() noexcept;
    void set_status_message(const wchar_t* msg, uint64_t duration_ms = 2500ULL);

    void request_repaint() noexcept;
    HWND hwnd() const noexcept { return m_hwnd.load(std::memory_order_acquire); }

private:
    enum class DragTarget : int {
        None = 0,
        CurvePoint,
        WheelLift,
        WheelGamma,
        WheelGain,
        LumaLift,
        LumaGamma,
        LumaGain,
        SliderContrast,
        SliderSaturation,
        SliderTemp,
        SliderTint,
    };

    struct Layout {
        int  effective_mode        = kViewCurves;
        bool can_dual              = false;
        bool short_wide            = false;
        bool need_tone_tab         = false;
        bool single_wheel_mode     = false;
        bool show_footer           = true;

        RECT top_bar{};
        RECT btn_slot_prev{};
        RECT rc_slot_label{};
        RECT btn_slot_next{};

        int  tab_count             = 2;
        int  tab_modes[3]          = { kViewCurves, kViewWheels, kViewBoth };
        RECT btn_tab[3]{};

        RECT btn_reset{};
        RECT btn_export{};
        RECT btn_close{};

        bool show_curves           = true;
        bool show_wheels           = false;
        bool show_sliders          = false;
        bool sliders_separate_card = false;
        int  slider_count          = 0;

        RECT curves_card{};
        RECT btn_ch[4]{};          // Master, R, G, B
        RECT btn_reset_ch{};
        RECT rc_curve_readout{};
        RECT curve_plot{};

        RECT wheels_card{};
        RECT btn_wheel_sel[3]{};   // Single-wheel selector pills (narrow mode only)
        RECT wheel_hdr_rc[3]{};    // Title above each visible wheel
        RECT wheel_rc[3]{};        // Lift, Gamma, Gain square bounding boxes
        RECT wheel_luma_rc[3]{};   // Dedicated luminance slider under each visible wheel

        RECT sliders_card{};       // Card hosting tone sliders (separate card in short_wide / Tone tab)
        RECT slider_rc[4]{};       // Contrast, Saturation, Temp, Tint track rects
        RECT slider_row[4]{};      // Full clickable row for each visible slider
        RECT footer{};
    };

    static LRESULT CALLBACK static_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handle_message(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

    Layout compute_layout_for(int client_w, int client_h, float dpi, int requested_mode) const noexcept;
    Layout compute_layout(int client_w, int client_h, float dpi) const noexcept;
    static void audit_layout(const Layout& lay, int client_w, int client_h, GradeLayoutAudit& out) noexcept;

    void   on_paint(HWND hwnd);
    void   on_lbutton_down(HWND hwnd, int x, int y);
    void   on_lbutton_dblclk(HWND hwnd, int x, int y);
    void   on_rbutton_down(HWND hwnd, int x, int y);
    void   on_mouse_move(HWND hwnd, int x, int y);
    void   on_lbutton_up(HWND hwnd);
    void   on_mouse_wheel(HWND hwnd, int delta, int x, int y);

    void   update_drag(int x, int y, const Layout& lay);
    void   do_export_cube(HWND hwnd);
    void   do_present_on_ui_thread() noexcept;
    void   do_hide_on_ui_thread() noexcept;
    void   reset_interaction_state(HWND hwnd) noexcept;
    bool   is_hosted_in_parent() const noexcept;
    bool   sync_size_to_parent(HWND hwnd) noexcept;
    void   try_follow_focused_object();
    void   sync_bound_object_to_host(bool immediate);
    void   notify_grade_changed(bool commit_disk);

    void   draw_top_bar(HDC dc, const Layout& lay, const BakedGradeSlot& baked,
                        const BoundObjectTarget& bound, float dpi);
    void   draw_curves_panel(HDC dc, const Layout& lay, const GradeSlotData& data,
                             const BakedGradeSlot& baked, const ScopeSnapshot& snap, float dpi);
    void   draw_wheels_panel(HDC dc, const Layout& lay, const GradeSlotData& data, float dpi);
    void   draw_sliders_group(HDC dc, const Layout& lay, const GradeSlotData& data, float dpi);
    void   ensure_wheel_dib(int diameter);

    float  query_dpi_scale(HWND hwnd) const noexcept;
    void   ensure_fonts(float dpi_scale);
    void   release_fonts();
    const wchar_t* tr(const wchar_t* key) const noexcept;

    HINSTANCE         m_hinst      = nullptr;
    std::atomic<HWND> m_hwnd{ nullptr };
    bool              m_class_reg  = false;
    std::atomic<int> m_view_mode{ kViewBoth };
    int              m_last_single_tab = kViewCurves;
    int              m_active_ch       = kGradeChMaster;
    int              m_active_wheel    = 0; // 0=Lift, 1=Gamma, 2=Gain (used in ultra-narrow single-wheel mode)

    // Interactive drag / hover state (UI thread only)
    DragTarget       m_drag_target = DragTarget::None;
    int              m_drag_pt_idx = -1;
    int              m_hover_pt_idx = -1;
    bool             m_hover_close  = false;
    bool             m_mouse_tracking = false;
    bool             m_syncing_size = false;
    bool             m_cursor_in_curve = false;
    float            m_cursor_in_x  = 0.0f;
    float            m_cursor_in_y  = 0.0f;
    uint64_t         m_last_host_sync_ms = 0;

    // Cached pre-rendered HSV color wheel bitmap (BGRA top-down)
    int                   m_wheel_dib_size = 0;
    std::vector<uint32_t> m_wheel_dib;

    uint64_t           m_last_hist_seq = 0;
    mutable std::mutex m_status_mtx;
    std::wstring       m_status_msg;
    uint64_t           m_status_expire_ms = 0;

    HFONT            m_font_title = nullptr;
    HFONT            m_font_ui    = nullptr;
    HFONT            m_font_mono  = nullptr;
    float            m_cached_dpi = 0.0f;
};

} // namespace scio
