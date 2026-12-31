#pragma once

#include "common_opt.hpp"

namespace sopt {

class PerfDockPanel {
public:
    static constexpr const wchar_t* kWindowTitle = L"PerfOpt Performance Monitor";
    static constexpr const wchar_t* kWindowClass = L"PerfOptMonitorWndClass";

    static constexpr UINT_PTR kTimerId         = 101;
    static constexpr UINT     kTimerMs         = 100;
    static constexpr UINT     kMsgDestroyPanel = WM_APP + 1;
    static constexpr UINT     kMsgUpdateTimer  = WM_APP + 2;
    static constexpr int      kBtnAuditId      = 1001;
    static constexpr int      kBtnPurgeId      = 1002;
    static constexpr int      kBtnResetId      = 1003;

    PerfDockPanel() = default;
    ~PerfDockPanel() { shutdown(); }

    PerfDockPanel(const PerfDockPanel&) = delete;
    PerfDockPanel& operator=(const PerfDockPanel&) = delete;

    bool create_and_register(HOST_APP_TABLE* host);
    void shutdown();

    HWND hwnd() const noexcept { return m_hwnd; }
    static bool sampling_enabled() noexcept {
        return is_perfopt_enabled() && s_visible.load(std::memory_order_relaxed);
    }
    void request_repaint() noexcept;
    void update_refresh_rate(int hz) noexcept;

private:
    inline static std::atomic<bool> s_visible{false};
    static LRESULT CALLBACK static_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handle_message(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

    void layout_buttons(int client_w, int client_h);
    void on_paint(HWND hwnd);
    void ensure_fonts(float dpi_scale);
    void release_fonts();
    float query_dpi_scale(HWND hwnd) const noexcept;

    HWND  m_hwnd            = nullptr;
    HWND  m_btn_audit       = nullptr;
    HWND  m_btn_purge       = nullptr;
    HWND  m_btn_reset       = nullptr;
    bool  m_class_reg       = false;
    HINSTANCE m_hinst       = nullptr;

    float m_cached_dpi      = 0.0f;
    HFONT m_font_title      = nullptr;
    HFONT m_font_ui         = nullptr;
    HFONT m_font_mono       = nullptr;
};

}
