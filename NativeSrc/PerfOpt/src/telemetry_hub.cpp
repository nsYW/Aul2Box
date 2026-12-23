#include "telemetry_hub.hpp"

namespace sopt {

TelemetryHub::TelemetryHub() {
    QueryPerformanceFrequency(&m_qpc_freq);
    if (m_qpc_freq.QuadPart <= 0) m_qpc_freq.QuadPart = 10000000LL;
    QueryPerformanceCounter(&m_qpc_origin);
}

double TelemetryHub::qpc_us() const noexcept {
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    const int64_t delta = now.QuadPart - m_qpc_origin.QuadPart;
    return (static_cast<double>(delta) * 1000000.0) / static_cast<double>(m_qpc_freq.QuadPart);
}

void TelemetryHub::record_metric(const char* name, double us, double gc_kb, int draws, int readbacks) {
    const double clean_us   = std::clamp(safe_finite(us, 0.0), 0.0, 60000000.0);
    const double clean_gc   = std::clamp(safe_finite(gc_kb, 0.0), -1048576.0, 1048576.0);
    const int    clean_draw = (draws > 0) ? draws : 0;
    const int    clean_rb   = (readbacks > 0) ? readbacks : 0;
    const char*  key        = (name && name[0] != '\0') ? name : "(unnamed)";

    std::lock_guard<std::mutex> lk(m_mtx);

    m_last_us = clean_us;
    if (m_total_samples == 0) {
        m_ema_us = clean_us;
    } else {
        m_ema_us = m_ema_us * 0.85 + clean_us * 0.15;
    }
    if (clean_us > m_max_us) m_max_us = clean_us;
    ++m_total_samples;
    m_total_draws     += static_cast<uint64_t>(clean_draw);
    m_total_readbacks += static_cast<uint64_t>(clean_rb);

    m_ring_ms[m_ring_head] = static_cast<float>(clean_us * 0.001);
    m_ring_head = (m_ring_head + 1u) % kSparklineCap;
    if (m_ring_count < kSparklineCap) ++m_ring_count;

    auto it = m_hotspots.find(key);
    if (it == m_hotspots.end()) {
        if (m_hotspots.size() >= kMaxHotspots) {
            auto victim = m_hotspots.begin();
            for (auto vit = m_hotspots.begin(); vit != m_hotspots.end(); ++vit) {
                if (vit->second.ema_us < victim->second.ema_us) {
                    victim = vit;
                }
            }
            m_hotspots.erase(victim);
        }
        HotspotRecord rec{};
        rec.name      = key;
        rec.last_us   = clean_us;
        rec.ema_us    = clean_us;
        rec.max_us    = clean_us;
        rec.gc_kb_ema = clean_gc;
        rec.calls     = 1;
        rec.draws     = static_cast<uint64_t>(clean_draw);
        rec.readbacks = static_cast<uint64_t>(clean_rb);
        m_hotspots.emplace(rec.name, std::move(rec));
    } else {
        HotspotRecord& rec = it->second;
        rec.last_us    = clean_us;
        rec.ema_us     = rec.ema_us * 0.82 + clean_us * 0.18;
        if (clean_us > rec.max_us) rec.max_us = clean_us;
        rec.gc_kb_ema  = rec.gc_kb_ema * 0.85 + clean_gc * 0.15;
        ++rec.calls;
        rec.draws     += static_cast<uint64_t>(clean_draw);
        rec.readbacks += static_cast<uint64_t>(clean_rb);
    }

    if (clean_rb > 0) {
        ++m_alert_count;
    }
}

void TelemetryHub::record_alert(int severity, const char* text) {
    if (!text || text[0] == '\0') return;
    AlertEntry e{};
    e.timestamp_us = qpc_us();
    e.severity     = clamp_i(severity, 0, 2);
    e.text         = text;
    if (e.text.size() > 240) e.text.resize(240);

    std::lock_guard<std::mutex> lk(m_mtx);
    ++m_alert_count;
    if (m_alerts.size() >= kMaxAlerts) {
        m_alerts.erase(m_alerts.begin());
    }
    m_alerts.push_back(std::move(e));
}

void TelemetryHub::set_audit_report(AuditReport&& report) {
    std::lock_guard<std::mutex> lk(m_mtx);
    m_audit = std::move(report);
}

void TelemetryHub::reset_stats() {
    std::lock_guard<std::mutex> lk(m_mtx);
    m_ring_ms.fill(0.0f);
    m_ring_head       = 0;
    m_ring_count      = 0;
    m_last_us         = 0.0;
    m_ema_us          = 0.0;
    m_max_us          = 0.0;
    m_total_samples   = 0;
    m_total_draws     = 0;
    m_total_readbacks = 0;
    m_alert_count     = 0;
    m_hotspots.clear();
    m_alerts.clear();
}

TelemetrySnapshot TelemetryHub::snapshot(size_t max_hotspots) const {
    TelemetrySnapshot snap{};
    std::vector<float> sorted_ms;
    {
        std::lock_guard<std::mutex> lk(m_mtx);
        snap.sparkline_len   = m_ring_count;
        if (m_ring_count > 0) {
            const size_t start = (m_ring_count == kSparklineCap) ? m_ring_head : 0;
            sorted_ms.reserve(m_ring_count);
            for (size_t i = 0; i < m_ring_count; ++i) {
                float v = m_ring_ms[(start + i) % kSparklineCap];
                snap.sparkline_ms[i] = v;
                sorted_ms.push_back(v);
            }
        }
        snap.last_us         = m_last_us;
        snap.ema_us          = m_ema_us;
        snap.max_us          = m_max_us;
        snap.total_samples   = m_total_samples;
        snap.total_draws     = m_total_draws;
        snap.total_readbacks = m_total_readbacks;
        snap.alert_count     = m_alert_count;
        snap.recent_alerts   = m_alerts;
        snap.audit           = m_audit;

        snap.top_hotspots.reserve(m_hotspots.size());
        for (const auto& kv : m_hotspots) {
            snap.top_hotspots.push_back(kv.second);
        }
    }

    if (!sorted_ms.empty()) {
        std::sort(sorted_ms.begin(), sorted_ms.end());
        size_t p95_idx = static_cast<size_t>(static_cast<double>(sorted_ms.size() - 1) * 0.95);
        snap.p95_us = static_cast<double>(sorted_ms[p95_idx]) * 1000.0;
    }

    if (snap.ema_us > 1.0) {
        snap.fps_est = std::min(1000000.0 / snap.ema_us, 9999.0);
    } else if (snap.last_us > 1.0) {
        snap.fps_est = std::min(1000000.0 / snap.last_us, 9999.0);
    }

    std::sort(snap.top_hotspots.begin(), snap.top_hotspots.end(),
              [](const HotspotRecord& a, const HotspotRecord& b) {
                  return a.ema_us > b.ema_us;
              });
    if (snap.top_hotspots.size() > max_hotspots) {
        snap.top_hotspots.resize(max_hotspots);
    }

    snap.cache_gen     = m_cache_gen.load(std::memory_order_relaxed);
    snap.prewarm_items = m_prewarm_items.load(std::memory_order_relaxed);
    snap.prewarm_trips = m_prewarm_trips.load(std::memory_order_relaxed);
    return snap;
}

bool TelemetryHub::register_consumer(const char* name, PerfOpt_EvictCallback cb, void* userdata) {
    if (!name || name[0] == '\0' || !cb) return false;
    std::lock_guard<std::mutex> lk(m_bus_mtx);
    for (auto& c : m_consumers) {
        if (c.name == name) {
            c.cb       = cb;
            c.userdata = userdata;
            return true;
        }
    }
    if (m_consumers.size() >= 32) return false;
    m_consumers.push_back(Consumer{ name, cb, userdata });
    return true;
}

void TelemetryHub::unregister_consumer(const char* name) {
    if (!name || name[0] == '\0') return;
    std::unique_lock<std::mutex> lk(m_bus_mtx);
    m_consumers.erase(
        std::remove_if(m_consumers.begin(), m_consumers.end(),
                       [name](const Consumer& c) { return c.name == name; }),
        m_consumers.end());
    const std::thread::id self_tid = std::this_thread::get_id();
    const bool is_reentrant =
        (std::find(m_notify_threads.begin(), m_notify_threads.end(), self_tid) != m_notify_threads.end());
    if (!is_reentrant) {
        m_bus_cv.wait(lk, [this]() { return m_bus_in_flight == 0; });
    }
}

uint64_t TelemetryHub::notify_consumers(int pressure_level) {
    // Snapshot callbacks under lock, invoke strictly outside lock (zero deadlock risk!)
    // while tracking in-flight invocations so unregister_consumer waits deterministically.
    std::vector<Consumer> copy;
    const std::thread::id self_tid = std::this_thread::get_id();
    {
        std::lock_guard<std::mutex> lk(m_bus_mtx);
        copy = m_consumers;
        ++m_bus_in_flight;
        m_notify_threads.push_back(self_tid);
    }
    struct InFlightGuard {
        TelemetryHub*   hub;
        std::thread::id tid;
        ~InFlightGuard() noexcept {
            std::lock_guard<std::mutex> lk(hub->m_bus_mtx);
            if (hub->m_bus_in_flight > 0) --hub->m_bus_in_flight;
            auto it = std::find(hub->m_notify_threads.begin(), hub->m_notify_threads.end(), tid);
            if (it != hub->m_notify_threads.end()) hub->m_notify_threads.erase(it);
            if (hub->m_bus_in_flight == 0) {
                hub->m_bus_cv.notify_all();
            }
        }
    } in_flight_guard{ this, self_tid };

    uint64_t freed_total = 0;
    for (const auto& c : copy) {
        if (c.cb) {
            try {
                freed_total += c.cb(pressure_level, c.userdata);
            } catch (...) {
            }
        }
    }
    return freed_total;
}

}

// C-ABI Cooperative Memory Bus Exports (discovered via GetModuleHandleW + GetProcAddress)
extern "C" bool PerfOpt_RegisterMemoryConsumer(const char* name, PerfOpt_EvictCallback cb, void* userdata) {
    try {
        auto hub = sopt::acquire_telemetry_hub();
        return hub ? hub->register_consumer(name, cb, userdata) : false;
    } catch (...) {
        return false;
    }
}

extern "C" void PerfOpt_UnregisterMemoryConsumer(const char* name) {
    try {
        auto hub = sopt::acquire_telemetry_hub();
        if (hub) hub->unregister_consumer(name);
    } catch (...) {
    }
}

extern "C" void PerfOpt_ReportMetrics(const char* name, double us, double gc_kb, int draws, int readbacks) {
    try {
        auto hub = sopt::acquire_telemetry_hub();
        if (hub) hub->record_metric(name, us, gc_kb, draws, readbacks);
    } catch (...) {
    }
}
