#include "memory_governor.hpp"
#include "telemetry_hub.hpp"

namespace sopt {

using Microsoft::WRL::ComPtr;

MemoryGovernor::MemoryGovernor() {
    HMODULE hk32 = GetModuleHandleW(L"kernel32.dll");
    if (hk32) {
        m_fn_get_proc_mem = reinterpret_cast<FnK32GetProcessMemoryInfo>(
            GetProcAddress(hk32, "K32GetProcessMemoryInfo"));
    }
}

void MemoryGovernor::bind_d3d_device(ID3D11Device* dev) {
    ComPtr<IDXGIDevice3>  dxgi_dev3;
    ComPtr<IDXGIAdapter3> adapter3;

    if (dev) {
        dev->QueryInterface(IID_PPV_ARGS(dxgi_dev3.GetAddressOf()));

        ComPtr<IDXGIDevice> dxgi_dev;
        if (SUCCEEDED(dev->QueryInterface(IID_PPV_ARGS(dxgi_dev.GetAddressOf()))) && dxgi_dev) {
            ComPtr<IDXGIAdapter> adapter;
            if (SUCCEEDED(dxgi_dev->GetAdapter(adapter.GetAddressOf())) && adapter) {
                adapter->QueryInterface(IID_PPV_ARGS(adapter3.GetAddressOf()));
            }
        }
    }

    ComPtr<IDXGIAdapter3> old_adapter3;
    ComPtr<IDXGIDevice3>  old_dxgi_dev3;
    {
        std::lock_guard<std::mutex> lk(m_mtx);
        old_adapter3           = std::move(m_adapter3);
        old_dxgi_dev3          = std::move(m_dxgi_dev3);
        m_adapter3             = std::move(adapter3);
        m_dxgi_dev3            = std::move(dxgi_dev3);
        m_dxgi_probed          = (dev != nullptr);
        m_snap.dxgi_trim_ready = (m_dxgi_dev3 != nullptr);
        m_snap.dxgi_available  = false;
        m_snap.vram_used_mb    = 0.0;
        m_snap.vram_ratio      = 0.0;
        m_last_poll_ms         = 0;
    }
    m_next_auto_poll_ms.store(0, std::memory_order_release);
}

void MemoryGovernor::ensure_dxgi_adapter_locked() {
    if (m_adapter3 || m_dxgi_probed) return;
    m_dxgi_probed = true;

    m_dxgi_mod = LoadLibraryExW(L"dxgi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!m_dxgi_mod) return;

    auto fn_create = reinterpret_cast<FnCreateDXGIFactory1>(
        GetProcAddress(m_dxgi_mod, "CreateDXGIFactory1"));
    if (!fn_create) return;

    ComPtr<IDXGIFactory1> factory;
    if (FAILED(fn_create(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(factory.GetAddressOf()))) || !factory) {
        return;
    }

    ComPtr<IDXGIAdapter1> adapter1;
    if (SUCCEEDED(factory->EnumAdapters1(0, adapter1.GetAddressOf())) && adapter1) {
        ComPtr<IDXGIAdapter3> adapter3;
        if (SUCCEEDED(adapter1->QueryInterface(IID_PPV_ARGS(adapter3.GetAddressOf()))) && adapter3) {
            m_adapter3 = std::move(adapter3);
        }
    }
}

bool MemoryGovernor::trim_dxgi_driver() noexcept {
    ComPtr<IDXGIDevice3> dev3;
    {
        std::lock_guard<std::mutex> lk(m_mtx);
        dev3 = m_dxgi_dev3;
    }
    if (!dev3) return false;

    try {
        dev3->Trim();
    } catch (...) {
        return false;
    }

    {
        std::lock_guard<std::mutex> lk(m_mtx);
        ++m_snap.dxgi_trims;
    }
    return true;
}

MemorySnapshot MemoryGovernor::poll(bool force) {
    if (!force && !is_perfopt_enabled()) {
        std::lock_guard<std::mutex> lk(m_mtx);
        return m_snap;
    }

    const uint64_t now_ms = GetTickCount64();
    const uint64_t min_poll_ms = static_cast<uint64_t>(get_perfopt_timer_ms());
    const double configured_budget_mb = static_cast<double>(get_perfopt_vram_budget_mb());
    const bool allow_auto_evict = is_perfopt_enabled() && is_perfopt_auto_evict_enabled();
    const double plugin_vram_mb = g_telemetry ? g_telemetry->total_plugin_vram_mb() : 0.0;

    int trigger_trim_level = 0;
    MemorySnapshot snap_copy{};

    {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (!force && m_last_poll_ms != 0 && (now_ms - m_last_poll_ms) < min_poll_ms) {
            return m_snap;
        }
        m_last_poll_ms = now_ms;

        ensure_dxgi_adapter_locked();

        double eff_budget_mb = configured_budget_mb;
        double dxgi_used_mb  = 0.0;
        bool   dxgi_ok       = false;
        if (m_adapter3) {
            DXGI_QUERY_VIDEO_MEMORY_INFO vmi{};
            if (SUCCEEDED(m_adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &vmi))) {
                dxgi_ok      = true;
                dxgi_used_mb = static_cast<double>(vmi.CurrentUsage) / (1024.0 * 1024.0);
                const double dxgi_budget_mb = static_cast<double>(vmi.Budget) / (1024.0 * 1024.0);
                eff_budget_mb = (dxgi_budget_mb > 1.0)
                    ? (std::min)(dxgi_budget_mb, configured_budget_mb)
                    : configured_budget_mb;
            }
        }
        m_snap.dxgi_available = dxgi_ok;
        const double eff_used_mb = dxgi_ok
            ? (std::max)(dxgi_used_mb, plugin_vram_mb)
            : plugin_vram_mb;
        m_snap.vram_used_mb   = eff_used_mb;
        m_snap.vram_budget_mb = eff_budget_mb;
        m_snap.vram_ratio     = (eff_budget_mb > 1.0) ? (eff_used_mb / eff_budget_mb) : 0.0;

        if (m_fn_get_proc_mem) {
            ProcMemCounters pmc{};
            pmc.cb = sizeof(pmc);
            if (m_fn_get_proc_mem(GetCurrentProcess(), &pmc, sizeof(pmc))) {
                m_snap.ram_working_set_mb = static_cast<double>(pmc.WorkingSetSize) / (1024.0 * 1024.0);
                m_snap.ram_private_mb     = static_cast<double>(pmc.PagefileUsage) / (1024.0 * 1024.0);
            }
        }

        MEMORYSTATUSEX msx{};
        msx.dwLength = sizeof(msx);
        if (GlobalMemoryStatusEx(&msx) && msx.ullTotalPhys > 0) {
            m_snap.sys_ram_ratio = 1.0 - (static_cast<double>(msx.ullAvailPhys) / static_cast<double>(msx.ullTotalPhys));
        }

        PressureLevel lvl = PressureLevel::OK;
        const bool has_vram_signal = m_snap.dxgi_available || plugin_vram_mb > 0.0;
        if ((has_vram_signal && m_snap.vram_ratio >= 0.88) || m_snap.sys_ram_ratio >= 0.90) {
            lvl = PressureLevel::CRIT;
            if (allow_auto_evict && (m_last_crit_trim_ms == 0 || (now_ms - m_last_crit_trim_ms) >= kCritCooldownMs)) {
                m_last_crit_trim_ms = now_ms;
                trigger_trim_level  = 2;
            }
        } else if ((has_vram_signal && m_snap.vram_ratio >= 0.75) || m_snap.sys_ram_ratio >= 0.80) {
            lvl = PressureLevel::WARN;
            if (allow_auto_evict && (m_last_warn_trim_ms == 0 || (now_ms - m_last_warn_trim_ms) >= kWarnCooldownMs)) {
                m_last_warn_trim_ms = now_ms;
                trigger_trim_level  = 1;
            }
        }

        m_snap.pressure = lvl;
        m_pressure.store(static_cast<int>(lvl), std::memory_order_relaxed);
        snap_copy = m_snap;
    }

    if (trigger_trim_level > 0 && allow_auto_evict) {
        // Coordinated purge invokes all registered consumer eviction callbacks AND IDXGIDevice3::Trim()!
        uint64_t freed = perform_coordinated_purge(trigger_trim_level);
        std::lock_guard<std::mutex> lk(m_mtx);
        if (freed > 0 && trigger_trim_level == 1) {
            ++m_snap.evictions;
            if (freed >= kMeaningfulTrimMin) {
                ++m_snap.meaningful_trims;
                m_snap.trim_saved_bytes += freed;
            }
        }
        snap_copy = m_snap;
    }

    return snap_copy;
}

void MemoryGovernor::maybe_poll() noexcept {
    if (!is_perfopt_enabled()) return;

    const uint64_t now_ms  = GetTickCount64();
    const uint64_t next_ms = m_next_auto_poll_ms.load(std::memory_order_relaxed);
    if (next_ms != 0 && now_ms < next_ms) return;

    bool expected = false;
    if (!m_in_auto_poll.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
        return;
    }
    struct AutoPollGuard {
        std::atomic<bool>& flag;
        ~AutoPollGuard() noexcept { flag.store(false, std::memory_order_release); }
    } guard{ m_in_auto_poll };

    const uint64_t interval_ms = (std::max)(kAutoPollIntervalMs, static_cast<uint64_t>(get_perfopt_timer_ms()));
    m_next_auto_poll_ms.store(now_ms + interval_ms, std::memory_order_release);
    try {
        poll(false);
    } catch (...) {
    }
}

void MemoryGovernor::reset_poll_throttle() noexcept {
    m_next_auto_poll_ms.store(0, std::memory_order_release);
    try {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_last_poll_ms = 0;
    } catch (...) {
    }
}

MemorySnapshot MemoryGovernor::latest() const {
    std::lock_guard<std::mutex> lk(m_mtx);
    return m_snap;
}

void MemoryGovernor::record_manual_eviction(uint64_t freed_bytes) noexcept {
    std::lock_guard<std::mutex> lk(m_mtx);
    ++m_snap.evictions;
    if (freed_bytes >= kMeaningfulTrimMin) {
        ++m_snap.meaningful_trims;
        m_snap.trim_saved_bytes += freed_bytes;
    }
}

void MemoryGovernor::shutdown() {
    HMODULE mod_to_free = nullptr;
    ComPtr<IDXGIDevice3>  old_dxgi_dev3;
    ComPtr<IDXGIAdapter3> old_adapter3;
    {
        std::lock_guard<std::mutex> lk(m_mtx);
        old_dxgi_dev3          = std::move(m_dxgi_dev3);
        old_adapter3           = std::move(m_adapter3);
        m_snap.dxgi_trim_ready = false;
        m_snap.dxgi_available  = false;
        m_snap.vram_used_mb    = 0.0;
        m_snap.vram_ratio      = 0.0;
        m_last_poll_ms         = 0;
        mod_to_free            = m_dxgi_mod;
        m_dxgi_mod             = nullptr;
        m_dxgi_probed          = false;
    }
    m_next_auto_poll_ms.store(0, std::memory_order_release);
    old_dxgi_dev3.Reset();
    old_adapter3.Reset();
    if (mod_to_free) {
        FreeLibrary(mod_to_free);
    }
}

}
