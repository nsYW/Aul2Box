#pragma once

#include "common_opt.hpp"
#include "../../PublicSDK/aul2box_bus.hpp"

extern "C" {
    typedef uint64_t (*PerfOpt_EvictCallback)(int pressure_level, void* userdata);
    bool PerfOpt_RegisterMemoryConsumer(const char* name, PerfOpt_EvictCallback cb, void* userdata);
    void PerfOpt_UnregisterMemoryConsumer(const char* name);
    void PerfOpt_ReportMetrics(const char* name, double us, double gc_kb, int draws, int readbacks);
    bool Aul2Box_BusRegisterPluginV2(const char* plugin_name, uint32_t bus_version, PerfOpt_EvictCallback cb, void* userdata);
    void PerfOpt_ReportGpuMetrics(const char* name, double cpu_us, double gpu_ms, double vram_kb, int draws, int readbacks);
}

namespace sopt {

struct HotspotRecord {
    std::string name;
    double   last_us       = 0.0;
    double   ema_us        = 0.0;
    double   max_us        = 0.0;
    double   last_gpu_ms   = 0.0;
    double   ema_gpu_ms    = 0.0;
    double   max_gpu_ms    = 0.0;
    double   vram_kb       = 0.0;
    double   gc_kb_ema     = 0.0;
    uint64_t calls         = 0;
    uint64_t draws         = 0;
    uint64_t readbacks     = 0;
    bool     has_gpu_time  = false;
};

struct PluginTelemetryRecord {
    std::string name;
    uint32_t bus_version    = 0;
    bool     bus_registered = false;
    double   cpu_last_ms    = 0.0;
    double   cpu_ema_ms     = 0.0;
    double   gpu_last_ms    = 0.0;
    double   gpu_ema_ms     = 0.0;
    double   gpu_max_ms     = 0.0;
    double   vram_kb        = 0.0;
    uint64_t gpu_reports    = 0;
    uint64_t calls          = 0;
    uint64_t draws          = 0;
    uint64_t readbacks      = 0;
    bool     has_gpu_time   = false;
};

struct AlertEntry {
    double      timestamp_us = 0.0;
    int         severity     = 0;
    std::string text;
};

struct AuditFinding {
    int         layer    = -1;
    int         frame    = -1;
    int         severity = 1;
    std::string summary;
};

struct AuditReport {
    bool   has_run              = false;
    double elapsed_ms           = 0.0;
    int    objects_scanned      = 0;
    int    layers_scanned       = 0;
    int    active_at_cursor     = 0;
    std::string status_line;
    std::vector<AuditFinding> findings;
};

struct TelemetrySnapshot {
    static constexpr size_t kSparklineCount = 120;

    std::array<float, kSparklineCount> sparkline_ms{};
    size_t   sparkline_len     = 0;

    std::array<float, kSparklineCount> gpu_sparkline_ms{};
    size_t   gpu_sparkline_len = 0;

    double   last_us           = 0.0;
    double   ema_us            = 0.0;
    double   p95_us            = 0.0;
    double   max_us            = 0.0;
    double   fps_est           = 0.0;

    double   last_gpu_ms       = 0.0;
    double   ema_gpu_ms        = 0.0;
    double   p95_gpu_ms        = 0.0;
    double   max_gpu_ms        = 0.0;
    uint64_t total_gpu_samples = 0;

    uint64_t total_samples     = 0;
    uint64_t total_draws       = 0;
    uint64_t total_readbacks   = 0;
    uint64_t alert_count       = 0;
    uint64_t cache_gen         = 0;
    uint64_t prewarm_items     = 0;
    uint64_t prewarm_trips     = 0;
    uint32_t registered_plugins = 0;

    std::vector<HotspotRecord>         top_hotspots;
    std::vector<PluginTelemetryRecord> plugins;
    std::vector<AlertEntry>            recent_alerts;
    AuditReport                        audit;
};

class TelemetryHub {
public:
    static constexpr size_t kSparklineCap = TelemetrySnapshot::kSparklineCount;
    static constexpr size_t kMaxHotspots  = 128;
    static constexpr size_t kMaxPlugins   = 32;
    static constexpr size_t kMaxAlerts    = 32;

    TelemetryHub();

    double qpc_us() const noexcept;

    void record_metric(const char* name, double us, double gc_kb, int draws, int readbacks);
    void record_gpu_metric(const char* name, double cpu_us, double gpu_ms, double vram_kb, int draws, int readbacks);
    void update_plugin_vram(const char* plugin_name, double vram_kb);
    void record_alert(int severity, const char* text);
    void set_audit_report(AuditReport&& report);
    void reset_stats();

    uint64_t bump_cache_gen() noexcept { return m_cache_gen.fetch_add(1, std::memory_order_relaxed) + 1; }
    uint64_t cache_gen() const noexcept { return m_cache_gen.load(std::memory_order_relaxed); }

    void note_prewarm_item() noexcept { m_prewarm_items.fetch_add(1, std::memory_order_relaxed); }
    void note_prewarm_trip() noexcept { m_prewarm_trips.fetch_add(1, std::memory_order_relaxed); }

    TelemetrySnapshot snapshot(size_t max_hotspots = 8, bool details = true) const;
    double            total_plugin_vram_mb() const noexcept;

    // Cooperative memory bus v1 & v2 (never holds mutex across callbacks!)
    bool     register_consumer(const char* name, PerfOpt_EvictCallback cb, void* userdata);
    bool     register_consumer_v2(const char* name, uint32_t bus_version, PerfOpt_EvictCallback cb, void* userdata);
    void     unregister_consumer(const char* name);
    uint64_t notify_consumers(int pressure_level);
    uint32_t registered_consumer_count() const noexcept;

private:
    struct Consumer {
        std::string           name;
        std::string           owner;
        uint64_t              generation  = 0;
        uint32_t              bus_version = aul2box_bus::kBusSdkVersionV1;
        PerfOpt_EvictCallback cb          = nullptr;
        void*                 userdata    = nullptr;
    };

    static std::string canonical_plugin_name(const char* name);
    static bool is_known_suite_plugin(const std::string& name) noexcept;

    LARGE_INTEGER m_qpc_freq{};
    LARGE_INTEGER m_qpc_origin{};

    mutable std::mutex m_mtx;
    std::array<float, kSparklineCap> m_ring_ms{};
    size_t   m_ring_head       = 0;
    size_t   m_ring_count      = 0;

    std::array<float, kSparklineCap> m_gpu_ring_ms{};

    double   m_last_us         = 0.0;
    double   m_ema_us          = 0.0;
    double   m_max_us          = 0.0;
    double   m_last_gpu_ms     = 0.0;
    double   m_ema_gpu_ms      = 0.0;
    double   m_max_gpu_ms      = 0.0;
    uint64_t m_total_gpu_samples = 0;
    uint64_t m_total_samples   = 0;
    uint64_t m_total_draws     = 0;
    uint64_t m_total_readbacks = 0;
    uint64_t m_alert_count     = 0;

    std::unordered_map<std::string, HotspotRecord>         m_hotspots;
    std::unordered_map<std::string, PluginTelemetryRecord> m_plugins;
    std::unordered_map<std::string, uint64_t>              m_plugin_owner_gen;
    std::vector<AlertEntry> m_alerts;
    AuditReport             m_audit;

    std::atomic<uint64_t> m_cache_gen{ 1 };
    std::atomic<uint64_t> m_prewarm_items{ 0 };
    std::atomic<uint64_t> m_prewarm_trips{ 0 };

    mutable std::mutex           m_bus_mtx;
    std::condition_variable      m_bus_cv;
    int                          m_bus_in_flight = 0;
    uint64_t                     m_bus_gen_seq   = 0;
    std::unordered_map<std::string, uint64_t> m_bus_owner_gen;
    std::vector<std::thread::id> m_notify_threads;
    std::vector<Consumer>        m_consumers;
};

}
