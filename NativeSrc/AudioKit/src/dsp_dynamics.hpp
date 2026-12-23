#pragma once

#include "common_audio.hpp"

namespace saudio {

struct BandCompParams {
    double thresh_db  = -18.0;
    double ratio      = 2.0;
    double attack_ms  = 10.0;
    double release_ms = 100.0;
    double makeup_db  = 0.0;
};

struct DynamicsParams {
    double xover_low_hz   = 200.0;
    double xover_high_hz  = 2500.0;
    BandCompParams low    = { -18.0, 1.0, 15.0, 150.0, 0.0 };
    BandCompParams mid    = { -18.0, 1.0, 10.0, 100.0, 0.0 };
    BandCompParams high   = { -18.0, 1.0,  5.0,  70.0, 0.0 };
    bool   lufs_enable    = false;
    double lufs_target    = -14.0;
    bool   limiter_enable = true;
    double ceiling_db     = -0.3;
    double lookahead_ms   = 3.0;
};

// ITU-R BS.1770-4 K-Weighting Filter (2-stage biquad: +4dB head shelf + RLB HPF)
struct KWeightFilter {
    BiquadD stage1;
    BiquadD stage2;

    void configure(int sample_rate) noexcept;
    void reset() noexcept {
        stage1.reset();
        stage2.reset();
    }
    inline double process(double x) noexcept {
        return stage2.process(stage1.process(x));
    }
};

// Exact ITU-R BS.1770-4 Gated Integrated Loudness Measurement (mono & stereo)
double measure_lufs_mono(const float* samples, size_t count, int sample_rate);
double measure_lufs_stereo(const float* left, const float* right, size_t count, int sample_rate);

struct Lr4ThreeBand {
    BiquadD lp_low1, lp_low2;
    BiquadD hp_low1, hp_low2;
    BiquadD ap_low_align;
    BiquadD lp_high1, lp_high2;
    BiquadD hp_high1, hp_high2;

    void configure(int sample_rate, double f_low, double f_high) noexcept;
    void reset() noexcept;
    inline void split(double x, double& out_low, double& out_mid, double& out_high) noexcept {
        double lo = lp_low2.process(lp_low1.process(x));
        double hi = hp_low2.process(hp_low1.process(x));
        out_low   = ap_low_align.process(lo);
        out_mid   = lp_high2.process(lp_high1.process(hi));
        out_high  = hp_high2.process(hp_high1.process(hi));
    }
};

class DynamicsState {
public:
    std::mutex mtx;
    int64_t expected_next_sample = -1;
    int     last_sample_rate     = 0;
    int     last_channels        = 0;
    std::vector<float> buf_l;
    std::vector<float> buf_r;

    void reset(int sample_rate) noexcept;
    void process_block(float* l, float* r, int n, int sample_rate, const DynamicsParams& p) noexcept;

    double last_short_term_lufs() const noexcept { return short_term_lufs_; }
    double last_integrated_lufs() const noexcept { return integrated_lufs_; }

private:
    Lr4ThreeBand xover_[2];
    double band_env_db_[3] = { -120.0, -120.0, -120.0 };

    // Streaming ITU-R BS.1770-4 K-weighting + short-term (3s) & integrated loudness state
    KWeightFilter kw_[2];
    int    hop_samples_       = 4800;
    int    hop_accum_count_   = 0;
    double hop_energy_sum_    = 0.0;
    std::array<double, 30> ring_100ms_{};
    int    ring_100ms_pos_    = 0;
    int    ring_100ms_filled_ = 0;
    double integ_energy_sum_  = 0.0;
    int    integ_block_count_ = 0;
    double short_term_lufs_   = -70.0;
    double integrated_lufs_   = -70.0;
    double lufs_gain_lin_     = 1.0;

    static constexpr int kMaxLookahead = 512;
    std::array<float, kMaxLookahead> la_l_{};
    std::array<float, kMaxLookahead> la_r_{};
    std::array<float, kMaxLookahead> la_pk_{};
    int   la_pos_      = 0;
    int   la_len_      = 144;
    float prev_tp_l_[3] = { 0.0f, 0.0f, 0.0f };
    float prev_tp_r_[3] = { 0.0f, 0.0f, 0.0f };
    double lim_gain_   = 1.0;

    static float compute_4x_true_peak(float x0, float x1, float x2, float x3) noexcept;
};

}
