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

class AudioLiveBusHub {
public:
    AudioLiveBusHub();

    void reset() noexcept;

    // Called from AudioKit filter render threads (fast, bounded, zero heap allocs)
    void ingest_block(
        const float*             l,
        const float*             r,
        int                      n,
        int                      sample_rate,
        uint64_t                 frame_id,
        const DynamicsTelemetry* dyn_opt = nullptr) noexcept;

    // Tear-free lock-free seqlock snapshot for C-ABI AudioKit_GetLiveBus, Lua live_bus(), and LUFS Dock Panel
    bool read_snapshot(Aul2AudioLiveBus& out) const noexcept;

    void reset_peak_hold() noexcept;

private:
    static constexpr int kFftN = 1024;
    static constexpr int kBins = kFftN / 2 + 1;

    void analyze_fft_and_pitch(int sr, double block_dt_sec) noexcept;

    // Writer-side DSP state guarded by m_write_mtx (never blocks lock-free readers!)
    std::mutex           m_write_mtx;
    KWeightFilter        m_kw[2];
    int                  m_last_sr          = 48000;
    int                  m_hop_samples      = 4800;
    int                  m_hop_accum_cnt    = 0;
    double               m_hop_energy_sum   = 0.0;
    std::array<double, 30> m_ring_100ms{};
    int                  m_ring_pos         = 0;
    int                  m_ring_filled      = 0;
    double               m_integ_sum        = 0.0;
    int                  m_integ_cnt        = 0;

    std::array<float, 11> m_tp_hist_l{};
    std::array<float, 11> m_tp_hist_r{};
    std::array<float, 256 + 11> m_tp_pad{};
    std::array<float, 256> m_tp_pk{};

    std::array<float, kFftN> m_mono_ring{};
    int                      m_mono_wr      = 0;
    int                      m_mono_since   = 0;
    std::array<float, kFftN> m_hann{};
    std::array<float, kFftN> m_fft_re{};
    std::array<float, kFftN> m_fft_im{};
    std::array<float, kBins> m_prev_logmag{};

    double m_flux_ema        = 0.0;
    double m_beat_env        = 0.0;
    double m_time_sec        = 0.0;
    double m_last_onset_sec  = -10.0;
    std::array<double, 16> m_ioi_ring{};
    int    m_ioi_pos         = 0;
    int    m_ioi_cnt         = 0;
    float  m_est_bpm         = 120.0f;
    float  m_est_pitch_hz    = 0.0f;
    float  m_bass            = 0.0f;
    float  m_mid             = 0.0f;
    float  m_treble          = 0.0f;
    float  m_onset           = 0.0f;
    float  m_lufs_m          = -70.0f;
    float  m_lufs_s          = -70.0f;
    float  m_lufs_i          = -70.0f;
    float  m_tp_dbtp         = -144.0f;
    float  m_gr_db           = 0.0f;
    float  m_dr_lu           = 0.0f;

    std::atomic<float>    m_tp_hold_dbtp{ -144.0f };

    // Lock-free seqlock buffer (even seq = stable, odd seq = writing)
    mutable std::atomic<uint64_t> m_seq{ 0 };
    Aul2AudioLiveBus              m_pub{};
};

AudioLiveBusHub& get_live_bus_hub() noexcept;

}

extern "C" bool AudioKit_GetLiveBus(Aul2AudioLiveBus* out_bus);
