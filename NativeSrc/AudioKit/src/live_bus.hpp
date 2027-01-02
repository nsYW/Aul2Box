#pragma once

#include "common_audio.hpp"
#include "dsp_dynamics.hpp"
#include "../../PublicSDK/aul2box_bus.hpp"

namespace saudio {

// Extended telemetry view packed into Aul2AudioLiveBus::reserved[0..4]:
//   reserved[0] = lufs_integrated
//   reserved[1] = true_peak_dbtp
//   reserved[2] = gain_reduction_db
//   reserved[3] = dynamic_range_lu
//   reserved[4] = true_peak_hold_dbtp

inline Aul2AudioLiveBus make_idle_live_bus() noexcept {
    Aul2AudioLiveBus b{};
    b.struct_size    = static_cast<uint32_t>(sizeof(Aul2AudioLiveBus));
    b.lufs_momentary = -70.0f;
    b.lufs_short     = -70.0f;
    b.bpm            = 120.0f;
    b.reserved[0]    = -70.0f;
    b.reserved[1]    = -144.0f;
    b.reserved[2]    = 0.0f;
    b.reserved[3]    = 0.0f;
    b.reserved[4]    = -144.0f;
    return b;
}

class AudioLiveBusHub {
public:
    AudioLiveBusHub();

    void reset() noexcept;

    // Called from AudioKit filter render threads.
    // Supports stream/filter interval tracking (M02), exact 256-sample MIR hop stepping (M03),
    // sample-rate-adaptive YIN pitch tracking (M04), and ITU-R BS.1770-4 gated LUFS (M06).
    void ingest_block(
        const float*             l,
        const float*             r,
        int                      n,
        int                      sample_rate,
        uint64_t                 frame_id,
        const DynamicsTelemetry* dyn_opt      = nullptr,
        int64_t                  stream_id    = 0,
        int64_t                  filter_id    = 0,
        int64_t                  sample_index = -1) noexcept;

    // Race-free try-lock snapshot for C-ABI AudioKit_GetLiveBus, Lua live_bus(), and LUFS Dock Panel (M01).
    // Returns false without tearing or overwriting `out` if busy (except when disabled, where idle floor is written).
    bool read_snapshot(Aul2AudioLiveBus& out) const noexcept;

    void reset_peak_hold() noexcept;

    uint64_t reset_generation() const noexcept { return lufs_reset_generation(); }

    // Diagnostic/test accessors
    double active_stream_time_sec(int64_t stream_id = 0) const noexcept;
    std::unique_lock<std::mutex> lock_publish_for_test() const { return std::unique_lock<std::mutex>(m_pub_mtx); }

private:
    static constexpr int    kFftN       = 1024;
    static constexpr int    kBins       = kFftN / 2 + 1;
    static constexpr int    kMirHop     = 256;
    static constexpr int    kPitchRingN = 16384; // Supports down to 60 Hz even at 384 kHz
    static constexpr size_t kMaxStreams = 4;

    struct AnalysisCore {
        std::array<float, 11>    tp_hist_l{};
        std::array<float, 11>    tp_hist_r{};
        int                      mono_wr       = 0;
        int                      mono_since    = 0;
        int64_t                  total_samples = 0;
        std::array<float, kBins> prev_logmag{};

        double                   flux_ema       = 0.0;
        double                   beat_env       = 0.0;
        double                   time_sec       = 0.0;
        double                   last_onset_sec = -10.0;
        std::array<double, 16>   ioi_ring{};
        int                      ioi_pos        = 0;
        int                      ioi_cnt        = 0;
        float                    est_bpm        = 120.0f;
        float                    est_pitch_hz   = 0.0f;
        float                    bass           = 0.0f;
        float                    mid            = 0.0f;
        float                    treble         = 0.0f;
        float                    onset          = 0.0f;
        float                    lufs_m         = -70.0f;
        float                    lufs_s         = -70.0f;
        float                    lufs_i         = -70.0f;
        float                    tp_dbtp        = -144.0f;
        float                    gr_db          = 0.0f;
        float                    dr_lu          = 0.0f;
    };

    struct StreamContext {
        int64_t                        stream_id     = 0;
        uint64_t                       lru_tick      = 0;
        int                            last_sr       = 48000;
        int64_t                        last_start    = -1;
        int64_t                        last_end      = -1;
        int64_t                        last_filter_id = 0;
        bool                           has_interval  = false;
        bool                           has_checkpoint = false;
        uint64_t                       reset_gen     = 0;

        Bs1770LoudnessMeter            lufs_meter;
        Bs1770LoudnessMeter::Checkpoint prev_lufs_cp{};

        AnalysisCore                   core{};
        AnalysisCore                   prev_core{};

        std::array<float, kPitchRingN> mono_ring{};
        std::array<float, kPitchRingN> prev_mono_ring{};

        void reset_all(int sr) noexcept;
    };

    StreamContext* get_or_create_stream_locked(int64_t stream_id, int sr) noexcept;
    void analyze_fft_and_pitch(StreamContext& sc, int sr, double hop_dt_sec) noexcept;
    void publish_snapshot_locked(const Aul2AudioLiveBus& snap) noexcept;

    // Writer-side DSP state guarded by m_write_mtx
    mutable std::mutex                             m_write_mtx;
    std::array<std::unique_ptr<StreamContext>, kMaxStreams> m_streams{};
    uint64_t                                       m_lru_clock = 0;

    std::array<float, 256 + 11> m_tp_pad{};
    std::array<float, 256>      m_tp_pk{};
    std::array<float, kFftN>    m_hann{};
    std::array<float, kFftN>    m_fft_re{};
    std::array<float, kFftN>    m_fft_im{};

    float m_tp_hold_dbtp = -144.0f;

    // Lightweight mutex guarding ONLY the ~100-byte snapshot copy (eliminates C++ data race — M01)
    mutable std::mutex m_pub_mtx;
    Aul2AudioLiveBus   m_pub{};
};

AudioLiveBusHub& get_live_bus_hub() noexcept;

}

extern "C" bool AudioKit_GetLiveBus(Aul2AudioLiveBus* out_bus);
