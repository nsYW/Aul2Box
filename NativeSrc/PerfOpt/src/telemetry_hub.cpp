#include "telemetry_hub.hpp"
#include "memory_governor.hpp"

namespace sopt {

namespace {

constexpr const char* kSuitePluginNames[] = {
    "PerfOpt",
    "GfxCore",
    "Mesh3D",
    "SmartFX",
    "ParticleFX",
    "CompKit",
    "ColorIO",
    "TextVec",
    "AudioKit",
    "Lua"
};

double p95(std::array<float, TelemetrySnapshot::kSparklineCount> values, size_t count) {
    if (!count) return 0.0;
    const size_t rank = (95 * count - 1) / 100;
    std::nth_element(values.begin(), values.begin() + rank, values.begin() + count);
    return values[rank];
}

}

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

std::string TelemetryHub::canonical_plugin_name(const char* name) {
    if (!name || name[0] == '\0') return "(unnamed)";
    std::string s(name);
    const size_t sep_colon = s.find("::");
    if (sep_colon != std::string::npos && sep_colon > 0) {
        s.resize(sep_colon);
    } else {
        const size_t sep_slash = s.find('/');
        if (sep_slash != std::string::npos && sep_slash > 0) {
            s.resize(sep_slash);
        }
    }
    if (s.size() > 32) s.resize(32);
    return s;
}

bool TelemetryHub::is_known_suite_plugin(const std::string& name) noexcept {
    for (const char* p : kSuitePluginNames) {
        if (name == p) return true;
    }
    return false;
}

void TelemetryHub::record_metric(const char* name, double us, double gc_kb, int draws, int readbacks) {
    if (!is_perfopt_enabled()) return;
    const double clean_us   = std::clamp(safe_finite(us, 0.0), 0.0, 60000000.0);
    const double clean_gc   = std::clamp(safe_finite(gc_kb, 0.0), -1048576.0, 1048576.0);
    const int    clean_draw = (draws > 0) ? draws : 0;
    const int    clean_rb   = (readbacks > 0) ? readbacks : 0;
    const char*  key        = (name && name[0] != '\0') ? name : "(unnamed)";
    const std::string plugin_key = canonical_plugin_name(key);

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
    m_gpu_ring_ms[m_ring_head] = 0.0f;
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

    auto pit = m_plugins.find(plugin_key);
    if (pit == m_plugins.end() && is_known_suite_plugin(plugin_key) && m_plugins.size() < kMaxPlugins) {
        PluginTelemetryRecord prec{};
        prec.name = plugin_key;
        pit = m_plugins.emplace(plugin_key, std::move(prec)).first;
    }
    if (pit != m_plugins.end()) {
        PluginTelemetryRecord& pr = pit->second;
        const double cpu_ms = clean_us * 0.001;
        pr.cpu_last_ms = cpu_ms;
        pr.cpu_ema_ms  = (pr.calls == 0) ? cpu_ms : (pr.cpu_ema_ms * 0.82 + cpu_ms * 0.18);
        ++pr.calls;
        pr.draws     += static_cast<uint64_t>(clean_draw);
        pr.readbacks += static_cast<uint64_t>(clean_rb);
    }

    if (clean_rb > 0) {
        ++m_alert_count;
    }
}

void TelemetryHub::record_gpu_metric(const char* name, double cpu_us, double gpu_ms, double vram_kb, int draws, int readbacks) {
    if (!is_perfopt_enabled()) return;
    const double clean_cpu_us = std::clamp(safe_finite(cpu_us, 0.0), 0.0, 60000000.0);
    const double clean_gpu_ms = std::clamp(safe_finite(gpu_ms, 0.0), 0.0, 60000.0);
    const double clean_vram   = std::clamp(safe_finite(vram_kb, 0.0), 0.0, 67108864.0);
    const int    clean_draw   = (draws > 0) ? draws : 0;
    const int    clean_rb     = (readbacks > 0) ? readbacks : 0;
    const char*  key          = (name && name[0] != '\0') ? name : "(unnamed)";
    const std::string plugin_key = canonical_plugin_name(key);
    const double cpu_ms       = clean_cpu_us * 0.001;

    {
        std::lock_guard<std::mutex> lk(m_mtx);

        m_last_us = clean_cpu_us;
        if (m_total_samples == 0) {
            m_ema_us = clean_cpu_us;
        } else {
            m_ema_us = m_ema_us * 0.85 + clean_cpu_us * 0.15;
        }
        if (clean_cpu_us > m_max_us) m_max_us = clean_cpu_us;
        ++m_total_samples;
        m_total_draws     += static_cast<uint64_t>(clean_draw);
        m_total_readbacks += static_cast<uint64_t>(clean_rb);

        m_ring_ms[m_ring_head] = static_cast<float>(clean_cpu_us * 0.001);
        m_gpu_ring_ms[m_ring_head] = static_cast<float>(clean_gpu_ms);
        m_ring_head = (m_ring_head + 1u) % kSparklineCap;
        if (m_ring_count < kSparklineCap) ++m_ring_count;

        if (clean_gpu_ms > 0.0) {
            m_last_gpu_ms = clean_gpu_ms;
            if (m_total_gpu_samples == 0) {
                m_ema_gpu_ms = clean_gpu_ms;
            } else {
                m_ema_gpu_ms = m_ema_gpu_ms * 0.85 + clean_gpu_ms * 0.15;
            }
            if (clean_gpu_ms > m_max_gpu_ms) m_max_gpu_ms = clean_gpu_ms;
            ++m_total_gpu_samples;

        }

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
            rec.name         = key;
            rec.last_us      = clean_cpu_us;
            rec.ema_us       = clean_cpu_us;
            rec.max_us       = clean_cpu_us;
            rec.last_gpu_ms  = clean_gpu_ms;
            rec.ema_gpu_ms   = clean_gpu_ms;
            rec.max_gpu_ms   = clean_gpu_ms;
            rec.vram_kb      = clean_vram;
            rec.calls        = 1;
            rec.draws        = static_cast<uint64_t>(clean_draw);
            rec.readbacks    = static_cast<uint64_t>(clean_rb);
            rec.has_gpu_time = (clean_gpu_ms > 0.0);
            m_hotspots.emplace(rec.name, std::move(rec));
        } else {
            HotspotRecord& rec = it->second;
            rec.last_us = clean_cpu_us;
            rec.ema_us  = rec.ema_us * 0.82 + clean_cpu_us * 0.18;
            if (clean_cpu_us > rec.max_us) rec.max_us = clean_cpu_us;
            if (clean_gpu_ms > 0.0) {
                rec.last_gpu_ms = clean_gpu_ms;
                rec.ema_gpu_ms  = rec.has_gpu_time ? (rec.ema_gpu_ms * 0.82 + clean_gpu_ms * 0.18) : clean_gpu_ms;
                if (clean_gpu_ms > rec.max_gpu_ms) rec.max_gpu_ms = clean_gpu_ms;
            }
            rec.has_gpu_time = clean_gpu_ms > 0.0;
            if (clean_vram > 0.0 || vram_kb == 0.0) {
                rec.vram_kb = clean_vram;
            }
            ++rec.calls;
            rec.draws     += static_cast<uint64_t>(clean_draw);
            rec.readbacks += static_cast<uint64_t>(clean_rb);
        }

        auto pit = m_plugins.find(plugin_key);
        if (pit == m_plugins.end() && m_plugins.size() < kMaxPlugins) {
            PluginTelemetryRecord prec{};
            prec.name = plugin_key;
            pit = m_plugins.emplace(plugin_key, std::move(prec)).first;
        }
        if (pit != m_plugins.end()) {
            PluginTelemetryRecord& pr = pit->second;
            pr.cpu_last_ms = cpu_ms;
            pr.cpu_ema_ms  = (pr.calls == 0) ? cpu_ms : (pr.cpu_ema_ms * 0.82 + cpu_ms * 0.18);
            if (clean_gpu_ms > 0.0) {
                pr.gpu_last_ms = clean_gpu_ms;
                pr.gpu_ema_ms  = pr.has_gpu_time ? (pr.gpu_ema_ms * 0.82 + clean_gpu_ms * 0.18) : clean_gpu_ms;
                if (clean_gpu_ms > pr.gpu_max_ms) pr.gpu_max_ms = clean_gpu_ms;
                ++pr.gpu_reports;
            } else {
                pr.gpu_reports = 0;
            }
            pr.has_gpu_time = clean_gpu_ms > 0.0;
            pr.vram_kb = clean_vram;
            ++pr.calls;
            pr.draws     += static_cast<uint64_t>(clean_draw);
            pr.readbacks += static_cast<uint64_t>(clean_rb);
        }

        if (clean_rb > 0) {
            ++m_alert_count;
        }
    }

    if (g_mem_gov) {
        g_mem_gov->maybe_poll();
    }
}

void TelemetryHub::update_plugin_vram(const char* plugin_name, double vram_kb) {
    if (!plugin_name || plugin_name[0] == '\0') return;
    const double clean_vram = std::clamp(safe_finite(vram_kb, 0.0), 0.0, 67108864.0);
    const std::string key = canonical_plugin_name(plugin_name);
    std::lock_guard<std::mutex> lk(m_mtx);
    auto pit = m_plugins.find(key);
    if (pit != m_plugins.end()) {
        pit->second.vram_kb = clean_vram;
    } else if (m_plugins.size() < kMaxPlugins) {
        PluginTelemetryRecord prec{};
        prec.name    = key;
        prec.vram_kb = clean_vram;
        m_plugins.emplace(key, std::move(prec));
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
    m_ring_head         = 0;
    m_ring_count        = 0;
    m_gpu_ring_ms.fill(0.0f);
    m_last_us           = 0.0;
    m_ema_us            = 0.0;
    m_max_us            = 0.0;
    m_last_gpu_ms       = 0.0;
    m_ema_gpu_ms        = 0.0;
    m_max_gpu_ms        = 0.0;
    m_total_gpu_samples = 0;
    m_total_samples     = 0;
    m_total_draws       = 0;
    m_total_readbacks   = 0;
    m_alert_count       = 0;
    m_hotspots.clear();
    m_alerts.clear();
    for (auto it = m_plugins.begin(); it != m_plugins.end();) {
        if (it->second.bus_registered) {
            it->second.cpu_last_ms  = 0.0;
            it->second.cpu_ema_ms   = 0.0;
            it->second.gpu_last_ms  = 0.0;
            it->second.gpu_ema_ms   = 0.0;
            it->second.gpu_max_ms   = 0.0;
            it->second.gpu_reports  = 0;
            it->second.calls        = 0;
            it->second.draws        = 0;
            it->second.readbacks    = 0;
            it->second.has_gpu_time = false;
            ++it;
        } else {
            it = m_plugins.erase(it);
        }
    }
}

TelemetrySnapshot TelemetryHub::snapshot(size_t max_hotspots, bool details) const {
    TelemetrySnapshot snap{};
    {
        std::lock_guard<std::mutex> lk(m_mtx);
        snap.sparkline_len = m_ring_count;
        snap.gpu_sparkline_len = m_ring_count;
        const size_t start = (m_ring_count == kSparklineCap) ? m_ring_head : 0;
        for (size_t i = 0; i < m_ring_count; ++i) {
            const size_t slot = (start + i) % kSparklineCap;
            snap.sparkline_ms[i] = m_ring_ms[slot];
            snap.gpu_sparkline_ms[i] = m_gpu_ring_ms[slot];
        }
        snap.last_us           = m_last_us;
        snap.ema_us            = m_ema_us;
        snap.max_us            = m_max_us;
        snap.last_gpu_ms       = m_last_gpu_ms;
        snap.ema_gpu_ms        = m_ema_gpu_ms;
        snap.max_gpu_ms        = m_max_gpu_ms;
        snap.total_gpu_samples = m_total_gpu_samples;
        snap.total_samples     = m_total_samples;
        snap.total_draws       = m_total_draws;
        snap.total_readbacks   = m_total_readbacks;
        snap.alert_count       = m_alert_count;
        if (details) {
            snap.recent_alerts = m_alerts;
            snap.audit = m_audit;
            snap.top_hotspots.reserve(m_hotspots.size());
            for (const auto& kv : m_hotspots) snap.top_hotspots.push_back(kv.second);
            snap.plugins.reserve(m_plugins.size());
            for (const auto& kv : m_plugins) snap.plugins.push_back(kv.second);
        }
    }

    snap.p95_us = p95(snap.sparkline_ms, snap.sparkline_len) * 1000.0;
    std::array<float, kSparklineCap> gpu_samples{};
    size_t n_gpu = 0;
    for (size_t i = 0; i < snap.gpu_sparkline_len; ++i)
        if (snap.gpu_sparkline_ms[i] > 0.0f) gpu_samples[n_gpu++] = snap.gpu_sparkline_ms[i];
    snap.p95_gpu_ms = p95(gpu_samples, n_gpu);

    const double fps_basis_us = (std::max)(snap.ema_us, snap.ema_gpu_ms * 1000.0);
    if (fps_basis_us > 1.0) {
        snap.fps_est = (std::min)(1000000.0 / fps_basis_us, 9999.0);
    } else if (snap.last_us > 1.0) {
        snap.fps_est = (std::min)(1000000.0 / snap.last_us, 9999.0);
    }

    std::sort(snap.top_hotspots.begin(), snap.top_hotspots.end(),
              [](const HotspotRecord& a, const HotspotRecord& b) {
                  const double score_a = (std::max)(a.ema_us, a.has_gpu_time ? a.ema_gpu_ms * 1000.0 : 0.0);
                  const double score_b = (std::max)(b.ema_us, b.has_gpu_time ? b.ema_gpu_ms * 1000.0 : 0.0);
                  return score_a > score_b;
              });
    if (snap.top_hotspots.size() > max_hotspots) {
        snap.top_hotspots.resize(max_hotspots);
    }

    std::sort(snap.plugins.begin(), snap.plugins.end(),
              [](const PluginTelemetryRecord& a, const PluginTelemetryRecord& b) {
                  if ((a.calls > 0) != (b.calls > 0)) return a.calls > 0;
                  const double sa = (std::max)(a.has_gpu_time ? a.gpu_ema_ms : 0.0, a.cpu_ema_ms);
                  const double sb = (std::max)(b.has_gpu_time ? b.gpu_ema_ms : 0.0, b.cpu_ema_ms);
                  if (sa != sb) return sa > sb;
                  if (a.vram_kb != b.vram_kb) return a.vram_kb > b.vram_kb;
                  if (a.bus_registered != b.bus_registered) return a.bus_registered > b.bus_registered;
                  return a.name < b.name;
              });

    snap.registered_plugins = registered_consumer_count();
    snap.cache_gen          = m_cache_gen.load(std::memory_order_relaxed);
    snap.prewarm_items      = m_prewarm_items.load(std::memory_order_relaxed);
    snap.prewarm_trips      = m_prewarm_trips.load(std::memory_order_relaxed);
    return snap;
}

bool TelemetryHub::register_consumer(const char* name, PerfOpt_EvictCallback cb, void* userdata) {
    return register_consumer_v2(name, aul2box_bus::kBusSdkVersionV1, cb, userdata);
}

bool TelemetryHub::register_consumer_v2(const char* name, uint32_t bus_version, PerfOpt_EvictCallback cb, void* userdata) {
    if (!name || name[0] == '\0' || !cb) return false;
    const uint32_t ver = (bus_version > 0u) ? bus_version : aul2box_bus::kBusSdkVersionV1;
    const std::string plugin_key = canonical_plugin_name(name);
    uint64_t owner_gen = 0;

    {
        std::lock_guard<std::mutex> lk(m_bus_mtx);
        const uint64_t gen = ++m_bus_gen_seq;
        bool updated = false;
        for (auto& c : m_consumers) {
            if (c.name == name) {
                c.owner       = plugin_key;
                c.generation  = gen;
                c.bus_version = ver;
                c.cb          = cb;
                c.userdata    = userdata;
                updated       = true;
                break;
            }
        }
        if (!updated) {
            if (m_consumers.size() >= kMaxPlugins) return false;
            m_consumers.push_back(Consumer{ name, plugin_key, gen, ver, cb, userdata });
        }
        m_bus_owner_gen[plugin_key] = gen;
        owner_gen = gen;
    }

    {
        std::lock_guard<std::mutex> lk(m_mtx);
        auto it = m_plugins.find(plugin_key);
        if (it == m_plugins.end() && m_plugins.size() < kMaxPlugins) {
            PluginTelemetryRecord rec{};
            rec.name           = plugin_key;
            rec.bus_version    = ver;
            rec.bus_registered = true;
            m_plugins.emplace(plugin_key, std::move(rec));
        } else if (it != m_plugins.end()) {
            it->second.bus_version    = ver;
            it->second.bus_registered = true;
        }
        auto& stored_gen = m_plugin_owner_gen[plugin_key];
        if (owner_gen > stored_gen) stored_gen = owner_gen;
    }
    return true;
}

void TelemetryHub::unregister_consumer(const char* name) {
    if (!name || name[0] == '\0') return;
    const std::string plugin_key = canonical_plugin_name(name);
    bool erased = false;
    bool owner_still_active = false;
    uint64_t unreg_gen = 0;
    {
        std::unique_lock<std::mutex> lk(m_bus_mtx);
        const size_t before = m_consumers.size();
        m_consumers.erase(
            std::remove_if(m_consumers.begin(), m_consumers.end(),
                           [name](const Consumer& c) { return c.name == name; }),
            m_consumers.end());
        erased = (m_consumers.size() != before);
        auto oit = m_bus_owner_gen.find(plugin_key);
        if (oit != m_bus_owner_gen.end()) {
            unreg_gen = oit->second;
        }
        const std::thread::id self_tid = std::this_thread::get_id();
        const bool is_reentrant =
            (std::find(m_notify_threads.begin(), m_notify_threads.end(), self_tid) != m_notify_threads.end());
        if (!is_reentrant) {
            m_bus_cv.wait(lk, [this]() { return m_bus_in_flight == 0; });
        }
        for (const auto& c : m_consumers) {
            if (c.owner == plugin_key) {
                owner_still_active = true;
                break;
            }
        }
        auto oit2 = m_bus_owner_gen.find(plugin_key);
        if (oit2 != m_bus_owner_gen.end() && oit2->second > unreg_gen) {
            owner_still_active = true;
        }
    }
    if (erased && !owner_still_active) {
        std::lock_guard<std::mutex> lk(m_mtx);
        auto git = m_plugin_owner_gen.find(plugin_key);
        const bool superseded = (git != m_plugin_owner_gen.end() && git->second > unreg_gen);
        if (!superseded) {
            auto it = m_plugins.find(plugin_key);
            if (it != m_plugins.end()) {
                it->second.bus_registered = false;
                it->second.vram_kb        = 0.0;
            }
            for (auto& kv : m_hotspots) {
                if (canonical_plugin_name(kv.first.c_str()) == plugin_key) {
                    kv.second.vram_kb = 0.0;
                }
            }
        }
    }
}

double TelemetryHub::total_plugin_vram_mb() const noexcept {
    try {
        std::lock_guard<std::mutex> lk(m_mtx);
        double total_kb = 0.0;
        for (const auto& kv : m_plugins) {
            if (kv.second.vram_kb > 0.0) {
                total_kb += kv.second.vram_kb;
            }
        }
        return total_kb / 1024.0;
    } catch (...) {
        return 0.0;
    }
}

uint32_t TelemetryHub::registered_consumer_count() const noexcept {
    std::lock_guard<std::mutex> lk(m_bus_mtx);
    return static_cast<uint32_t>(m_consumers.size());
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
                const uint64_t freed_i = c.cb(pressure_level, c.userdata);
                freed_total += freed_i;
                if (pressure_level >= 2 && freed_i > 0) {
                    update_plugin_vram(c.name.c_str(), 0.0);
                }
            } catch (...) {
            }
        }
    }
    return freed_total;
}

}

// C-ABI Cooperative Memory Bus & Telemetry v1/v2 Exports (discovered via GetModuleHandleW + GetProcAddress)
extern "C" bool PerfOpt_RegisterMemoryConsumer(const char* name, PerfOpt_EvictCallback cb, void* userdata) {
    try {
        auto hub = sopt::acquire_telemetry_hub();
        return hub ? hub->register_consumer(name, cb, userdata) : false;
    } catch (...) {
        return false;
    }
}

extern "C" bool Aul2Box_BusRegisterPluginV2(const char* plugin_name, uint32_t bus_version, PerfOpt_EvictCallback cb, void* userdata) {
    try {
        auto hub = sopt::acquire_telemetry_hub();
        return hub ? hub->register_consumer_v2(plugin_name, bus_version, cb, userdata) : false;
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

extern "C" void PerfOpt_ReportGpuMetrics(const char* name, double cpu_us, double gpu_ms, double vram_kb, int draws, int readbacks) {
    try {
        auto hub = sopt::acquire_telemetry_hub();
        if (hub) hub->record_gpu_metric(name, cpu_us, gpu_ms, vram_kb, draws, readbacks);
    } catch (...) {
    }
}
