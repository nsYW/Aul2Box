#pragma once

#include "common_colorio.hpp"

namespace scio {

class ScopeDockWindow {
public:
    static constexpr const wchar_t* kWindowClass = L"ColorIO_ScopesDockClass";
    static constexpr const wchar_t* kWindowTitle = L"ColorIO Video Scopes";

    static constexpr int kModeQuad   = 0;
    static constexpr int kModeWave   = 1;
    static constexpr int kModeParade = 2;
    static constexpr int kModeVector = 3;
    static constexpr int kModeCie    = 4;

    static constexpr int kBtnQuadId   = 2001;
    static constexpr int kBtnWaveId   = 2002;
    static constexpr int kBtnParadeId = 2003;
    static constexpr int kBtnVectorId = 2004;
    static constexpr int kBtnCieId    = 2005;

    static constexpr UINT_PTR kTimerId         = 201;
    static constexpr UINT     kTimerMs         = 33;
    static constexpr UINT     kMsgDestroyPanel = WM_APP + 1;
    static constexpr UINT     kMsgUpdateTimer  = WM_APP + 2;

    ScopeDockWindow() = default;
    ~ScopeDockWindow() = default; // shutdown() MUST be called from UninitializePlugin!

    ScopeDockWindow(const ScopeDockWindow&) = delete;
    ScopeDockWindow& operator=(const ScopeDockWindow&) = delete;

    bool create_and_register(HOST_APP_TABLE* host);
    void shutdown();

    void set_mode(int mode) noexcept;
    int  mode() const noexcept { return m_mode.load(std::memory_order_relaxed); }

    void request_repaint() noexcept;
    void update_refresh_rate(int fps) noexcept;
    HWND hwnd() const noexcept { return m_hwnd.load(std::memory_order_acquire); }

private:
    static LRESULT CALLBACK static_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handle_message(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

    void on_paint(HWND hwnd);
    void layout_buttons(int client_w, int client_h);
    float query_dpi_scale(HWND hwnd) const noexcept;
    void ensure_fonts(float dpi_scale);
    void release_fonts();

    void draw_waveform(HDC dc, const RECT& rc, const ScopeSnapshot& snap, float dpi);
    void draw_parade(HDC dc, const RECT& rc, const ScopeSnapshot& snap, float dpi);
    void draw_vectorscope(HDC dc, const RECT& rc, const ScopeSnapshot& snap, float dpi);
    void draw_cie1931(HDC dc, const RECT& rc, const ScopeSnapshot& snap, float dpi);

    HINSTANCE         m_hinst      = nullptr;
    std::atomic<HWND> m_hwnd{ nullptr };
    HWND              m_btns[5]    = {};
    bool             m_class_reg  = false;
    std::atomic<int> m_mode{ kModeQuad };

    HFONT            m_font_title = nullptr;
    HFONT            m_font_ui    = nullptr;
    HFONT            m_font_mono  = nullptr;
    float            m_cached_dpi = 0.0f;
};

}
