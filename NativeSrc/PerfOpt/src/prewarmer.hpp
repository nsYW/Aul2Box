#pragma once

#include "common_opt.hpp"

namespace sopt {

class AsyncPrewarmer {
public:
    static constexpr uint64_t kDebounceMs       = 150ULL;
    static constexpr double   kCircuitBreakerMs = 250.0;
    static constexpr uint64_t kTripBackoffMs    = 2000ULL;
    static constexpr int      kLookaheadFrames  = 120;

    AsyncPrewarmer() = default;
    ~AsyncPrewarmer() { stop(); }

    AsyncPrewarmer(const AsyncPrewarmer&) = delete;
    AsyncPrewarmer& operator=(const AsyncPrewarmer&) = delete;

    void start();
    void stop();

    void on_frame_or_scene_changed();
    void on_edit_state_changed();

private:
    void worker_loop();
    void run_prewarm_batch();

    std::mutex              m_mtx;
    std::condition_variable m_cv;
    std::thread             m_thread;

    bool     m_started        = false;
    bool     m_stop           = false;
    bool     m_dirty          = false;
    uint64_t m_last_event_ms  = 0;
    uint64_t m_backoff_until  = 0;

    std::atomic<bool> m_paused_export{ false };
};

}
