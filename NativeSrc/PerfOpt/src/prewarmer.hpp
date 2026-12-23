#pragma once

#include "common_opt.hpp"

namespace sopt {

// Event-Driven Async Asset Pre-Warmer (AviUtl1 Pitfall #5 Hardened!)
// - Subscribes to CHANGE_EDIT_FRAME, CHANGE_EDIT_SCENE, CHANGE_EDIT_STATE via register_event_listener.
// - ZERO polling! ZERO D3D11 calls!
// - Immediately pauses during EDIT_STATE_SAVE (export) or MemoryGovernor WARN/CRIT.
// - Enforces a strict 250 ms circuit breaker so heavy media/disk I/O never freezes UI!
// - Deterministically stops & joins in UninitializePlugin().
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
