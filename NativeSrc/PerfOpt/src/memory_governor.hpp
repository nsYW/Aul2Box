#pragma once

#include "common_opt.hpp"

namespace sopt {

enum class PressureLevel : int {
    OK   = 0,
    WARN = 1,
    CRIT = 2,
};

struct MemorySnapshot {
    double        vram_used_mb       = 0.0;
    double        vram_budget_mb     = 0.0;
    double        vram_ratio         = 0.0;
    double        ram_working_set_mb = 0.0;
    double        ram_private_mb     = 0.0;
    double        sys_ram_ratio      = 0.0;
    PressureLevel pressure           = PressureLevel::OK;
    uint64_t      evictions          = 0;
    uint64_t      meaningful_trims   = 0;
    uint64_t      trim_saved_bytes   = 0;
    uint64_t      dxgi_trims         = 0;
    bool          dxgi_available     = false;
    bool          dxgi_trim_ready    = false;
};

class MemoryGovernor {
public:
    static constexpr uint64_t kPollMinMs          = 250ULL;
    static constexpr uint64_t kAutoPollIntervalMs = 500ULL;
    static constexpr uint64_t kWarnCooldownMs     = 3000ULL;
    static constexpr uint64_t kCritCooldownMs     = 2000ULL;
    static constexpr uint64_t kMeaningfulTrimMin  = 4ULL * 1024ULL * 1024ULL;

    MemoryGovernor();
    ~MemoryGovernor() = default; // shutdown() MUST be called explicitly from UninitializePlugin()!

    MemoryGovernor(const MemoryGovernor&) = delete;
    MemoryGovernor& operator=(const MemoryGovernor&) = delete;

    void bind_d3d_device(ID3D11Device* dev);

    MemorySnapshot poll(bool force = false);

    // Lightweight rate-limited periodic check driven from filter dispatch / telemetry
    // so auto-eviction works without any dock window or explicit get_metrics() polling.
    void maybe_poll() noexcept;

    void reset_poll_throttle() noexcept;

    MemorySnapshot latest() const;

    PressureLevel pressure_level() const noexcept {
        return static_cast<PressureLevel>(m_pressure.load(std::memory_order_relaxed));
    }

    // Invokes IDXGIDevice3::Trim() outside internal locks when bound to a DXGI 1.3+ device.
    bool trim_dxgi_driver() noexcept;

    void record_manual_eviction(uint64_t freed_bytes) noexcept;

    void shutdown();

private:
    void ensure_dxgi_adapter_locked();

    mutable std::mutex m_mtx;

    struct ProcMemCounters {
        DWORD  cb;
        DWORD  PageFaultCount;
        SIZE_T PeakWorkingSetSize;
        SIZE_T WorkingSetSize;
        SIZE_T QuotaPeakPagedPoolUsage;
        SIZE_T QuotaPagedPoolUsage;
        SIZE_T QuotaPeakNonPagedPoolUsage;
        SIZE_T QuotaNonPagedPoolUsage;
        SIZE_T PagefileUsage;
        SIZE_T PeakPagefileUsage;
    };
    using FnK32GetProcessMemoryInfo = BOOL (WINAPI*)(HANDLE, ProcMemCounters*, DWORD);
    using FnCreateDXGIFactory1      = HRESULT (WINAPI*)(REFIID, void**);

    FnK32GetProcessMemoryInfo             m_fn_get_proc_mem = nullptr;
    HMODULE                               m_dxgi_mod        = nullptr;
    bool                                  m_dxgi_probed     = false;
    Microsoft::WRL::ComPtr<IDXGIAdapter3> m_adapter3;
    Microsoft::WRL::ComPtr<IDXGIDevice3>  m_dxgi_dev3;

    MemorySnapshot m_snap{};
    uint64_t       m_last_poll_ms      = 0;
    uint64_t       m_last_warn_trim_ms = 0;
    uint64_t       m_last_crit_trim_ms = 0;

    std::atomic<int>      m_pressure{ 0 };
    std::atomic<uint64_t> m_next_auto_poll_ms{ 0 };
    std::atomic<bool>     m_in_auto_poll{ false };
};

}
