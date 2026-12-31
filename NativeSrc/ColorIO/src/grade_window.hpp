#pragma once

#include "common_colorio.hpp"
#include "grade_state.hpp"

namespace scio {

class GradeDockWindow {
public:
    static constexpr const wchar_t* kWindowClass = L"ColorIO_GradeDockClass";
    static constexpr const wchar_t* kWindowTitle = L"Aul2Box Grading Panel";

    static constexpr int kViewCurves = 0;
    static constexpr int kViewWheels = 1;
    static constexpr int kViewBoth   = 2;

    static constexpr UINT_PTR kTimerId         = 202;
    static constexpr UINT     kTimerMs         = 250;
    static constexpr UINT     kMsgDestroyPanel = WM_APP + 2;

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

    void request_repaint() noexcept;
    HWND hwnd() const noexcept { return m_hwnd; }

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
        RECT top_bar{};
        RECT btn_slot_prev{};
        RECT rc_slot_label{};
        RECT btn_slot_next{};
        RECT btn_mode[3]{}; // Curves, Wheels, Both
        RECT btn_reset{};
        RECT btn_export{};

        bool show_curves = true;
        bool show_wheels = true;
        RECT curves_card{};
        RECT btn_ch[4]{};   // Master, R, G, B
        RECT btn_reset_ch{};
        RECT rc_curve_readout{};
        RECT curve_plot{};

        RECT wheels_card{};
        RECT wheel_rc[3]{};      // Lift, Gamma, Gain square bounding boxes
        RECT wheel_luma_rc[3]{}; // Dedicated luminance slider under each wheel
        RECT slider_rc[4]{};     // Contrast, Saturation, Temp, Tint track rects
        RECT slider_row[4]{};    // Full clickable row for each slider
        RECT footer{};
    };

    static LRESULT CALLBACK static_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handle_message(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

    Layout compute_layout(int client_w, int client_h, float dpi) const noexcept;
    void   on_paint(HWND hwnd);
    void   on_lbutton_down(HWND hwnd, int x, int y);
    void   on_lbutton_dblclk(HWND hwnd, int x, int y);
    void   on_rbutton_down(HWND hwnd, int x, int y);
    void   on_mouse_move(HWND hwnd, int x, int y);
    void   on_lbutton_up(HWND hwnd);
    void   on_mouse_wheel(HWND hwnd, int delta, int x, int y);

    void   update_drag(int x, int y, const Layout& lay);
    void   do_export_cube(HWND hwnd);
    void   notify_grade_changed(bool commit_disk);

    void   draw_top_bar(HDC dc, const Layout& lay, const BakedGradeSlot& baked, float dpi);
    void   draw_curves_panel(HDC dc, const Layout& lay, const GradeSlotData& data,
                             const BakedGradeSlot& baked, const ScopeSnapshot& snap, float dpi);
    void   draw_wheels_panel(HDC dc, const Layout& lay, const GradeSlotData& data, float dpi);
    void   ensure_wheel_dib(int diameter);

    float  query_dpi_scale(HWND hwnd) const noexcept;
    void   ensure_fonts(float dpi_scale);
    void   release_fonts();
    const wchar_t* tr(const wchar_t* key) const noexcept;

    HINSTANCE        m_hinst      = nullptr;
    HWND             m_hwnd       = nullptr;
    bool             m_class_reg  = false;
    std::atomic<int> m_view_mode{ kViewBoth };
    int              m_active_ch  = kGradeChMaster;

    // Interactive drag / hover state (UI thread only)
    DragTarget       m_drag_target = DragTarget::None;
    int              m_drag_pt_idx = -1;
    int              m_hover_pt_idx = -1;
    bool             m_cursor_in_curve = false;
    float            m_cursor_in_x  = 0.0f;
    float            m_cursor_in_y  = 0.0f;

    // Cached pre-rendered HSV color wheel bitmap (BGRA top-down)
    int                   m_wheel_dib_size = 0;
    std::vector<uint32_t> m_wheel_dib;

    uint64_t         m_last_hist_seq = 0;
    std::wstring     m_status_msg;
    uint64_t         m_status_expire_ms = 0;

    HFONT            m_font_title = nullptr;
    HFONT            m_font_ui    = nullptr;
    HFONT            m_font_mono  = nullptr;
    float            m_cached_dpi = 0.0f;
};

} // namespace scio
