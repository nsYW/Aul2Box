#pragma once

#include "common_audio.hpp"
#include "live_bus.hpp"

namespace saudio {

// Live EBU R128 LUFS / True-Peak / Dynamic Range & MIR Dock Panel (GDI double-buffered HiDPI)
class AudioMeterDock {
public:
    static constexpr const wchar_t* kWindowClass = L"AudioKit_EbuR128_MeterDock_v2";
    static constexpr const wchar_t* kWindowTitle = L"AudioKit LUFS & MIR Meter";

    AudioMeterDock() = default;
    ~AudioMeterDock() { shutdown(); }

    AudioMeterDock(const AudioMeterDock&) = delete;
    AudioMeterDock& operator=(const AudioMeterDock&) = delete;

    bool create_and_register(HOST_APP_TABLE* host);
    void shutdown();

    bool is_ready() const noexcept { return m_hwnd != nullptr && IsWindow(m_hwnd) != FALSE; }
    HWND hwnd() const noexcept { return m_hwnd; }

private:
    static constexpr UINT_PTR kTimerId         = 2026u;
    static constexpr UINT     kTimerMs         = 50u; // 20 Hz smooth live meter refresh
    static constexpr UINT     kMsgDestroyPanel = WM_APP + 21;
    static constexpr int      kBtnResetId      = 3001;

    static LRESULT CALLBACK static_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

    float query_dpi_scale(HWND hwnd) const noexcept;
    void  ensure_fonts(float dpi_scale);
    void  release_fonts();
    void  layout_controls(int w, int h);
    void  paint(HWND hwnd);

    HINSTANCE m_hinst      = nullptr;
    HWND      m_hwnd       = nullptr;
    HWND      m_btn_reset  = nullptr;
    HFONT     m_font_title = nullptr;
    HFONT     m_font_ui    = nullptr;
    HFONT     m_font_mono  = nullptr;
    float     m_cached_dpi = 1.0f;
    bool      m_class_reg  = false;
    Aul2AudioLiveBus m_last_bus       = make_idle_live_bus();
    uint64_t         m_last_reset_gen = 0;
    bool             m_has_valid_bus  = false;
};

}
