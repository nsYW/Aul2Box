#include "memory_governor.hpp"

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
    if (!dev) return;
    ComPtr<IDXGIDevice> dxgi_dev;
    if (FAILED(dev->QueryInterface(IID_PPV_ARGS(dxgi_dev.GetAddressOf()))) || !dxgi_dev) {
        return;
    }
    ComPtr<IDXGIAdapter> adapter;
    if (FAILED(dxgi_dev->GetAdapter(adapter.GetAddressOf())) || !adapter) {
        return;
    }
    ComPtr<IDXGIAdapter3> adapter3;
    if (FAILED(adapter->QueryInterface(IID_PPV_ARGS(adapter3.GetAddressOf()))) || !adapter3) {
        return;
    }
    std::lock_guard<std::mutex> lk(m_mtx);
    m_adapter3    = std::move(adapter3);
    m_dxgi_probed = true;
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

MemorySnapshot MemoryGovernor::poll(bool force) {
    const uint64_t now_ms = GetTickCount64();

    int trigger_trim_level = 0;
    MemorySnapshot snap_copy{};

    {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (!force && m_last_poll_ms != 0 && (now_ms - m_last_poll_ms) < kPollMinMs) {
            return m_snap;
        }
        m_last_poll_ms = now_ms;

        ensure_dxgi_adapter_locked();

        if (m_adapter3) {
            DXGI_QUERY_VIDEO_MEMORY_INFO vmi{};
            if (SUCCEEDED(m_adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &vmi))) {
                m_snap.dxgi_available = true;
                m_snap.vram_used_mb   = static_cast<double>(vmi.CurrentUsage) / (1024.0 * 1024.0);
                m_snap.vram_budget_mb = static_cast<double>(vmi.Budget) / (1024.0 * 1024.0);
                m_snap.vram_ratio     = (vmi.Budget > 0)
                    ? (static_cast<double>(vmi.CurrentUsage) / static_cast<double>(vmi.Budget))
                    : 0.0;
            }
        }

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
        if ((m_snap.dxgi_available && m_snap.vram_ratio >= 0.88) || m_snap.sys_ram_ratio >= 0.90) {
            lvl = PressureLevel::CRIT;
            if (m_last_crit_trim_ms == 0 || (now_ms - m_last_crit_trim_ms) >= kCritCooldownMs) {
                m_last_crit_trim_ms = now_ms;
                trigger_trim_level  = 2;
            }
        } else if ((m_snap.dxgi_available && m_snap.vram_ratio >= 0.75) || m_snap.sys_ram_ratio >= 0.80) {
            lvl = PressureLevel::WARN;
            if (m_last_warn_trim_ms == 0 || (now_ms - m_last_warn_trim_ms) >= kWarnCooldownMs) {
                m_last_warn_trim_ms = now_ms;
                trigger_trim_level  = 1;
            }
        }

        m_snap.pressure = lvl;
        m_pressure.store(static_cast<int>(lvl), std::memory_order_relaxed);
        snap_copy = m_snap;
    }

    if (trigger_trim_level > 0) {
        uint64_t freed = perform_coordinated_purge(trigger_trim_level);
        std::lock_guard<std::mutex> lk(m_mtx);
        if (freed > 0) {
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
    {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_adapter3.Reset();
        mod_to_free   = m_dxgi_mod;
        m_dxgi_mod    = nullptr;
        m_dxgi_probed = false;
    }
    if (mod_to_free) {
        FreeLibrary(mod_to_free);
    }
}

}
