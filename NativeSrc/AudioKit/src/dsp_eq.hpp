#pragma once

#include "common_audio.hpp"

namespace saudio {

enum class EqBandType : int {
    Bell      = 0,
    LowShelf  = 1,
    HighShelf = 2,
    HighPass  = 3,
    LowPass   = 4
};

struct EqBandParams {
    EqBandType type    = EqBandType::Bell;
    double     freq_hz = 1000.0;
    double     q       = 1.0;
    double     gain_db = 0.0;
};

struct ParametricEqParams {
    static constexpr int kNumBands = 8;

    std::array<EqBandParams, kNumBands> bands = {{
        { EqBandType::LowShelf,    80.0, 0.71, 0.0 },
        { EqBandType::Bell,       160.0, 1.00, 0.0 },
        { EqBandType::Bell,       350.0, 1.00, 0.0 },
        { EqBandType::Bell,      1000.0, 1.00, 0.0 },
        { EqBandType::Bell,      2500.0, 1.00, 0.0 },
        { EqBandType::Bell,      5000.0, 1.20, 0.0 },
        { EqBandType::Bell,      8000.0, 1.20, 0.0 },
        { EqBandType::HighShelf,12000.0, 0.71, 0.0 }
    }};
    double hpf_hz       = 20.0;
    double lpf_hz       = 22000.0;
    double tilt_db_oct  = 0.0;
    double output_db    = 0.0;
    bool   soft_clip    = true;
};

// Zero-click parameter-ramped RBJ Biquad (BIBO-stable across full 20Hz..20kHz sweeps!)
struct SmoothedBiquadD {
    BiquadD bq;

    EqBandType cur_type  = EqBandType::Bell;
    double cur_logf      = 6.907755278982137; // ln(1000)
    double cur_q         = 1.0;
    double cur_gain_db   = 0.0;

    EqBandType tgt_type  = EqBandType::Bell;
    double tgt_logf      = 6.907755278982137;
    double tgt_q         = 1.0;
    double tgt_gain_db   = 0.0;

    double step_logf     = 0.0;
    double step_q        = 0.0;
    double step_gain_db  = 0.0;
    int    ramp_rem      = 0;
    int    sub_ctr       = 0;
    double sr_           = 48000.0;
    bool   initialized_  = false;
    bool   bypass_       = true;

    void reset() noexcept {
        bq.reset();
        ramp_rem    = 0;
        sub_ctr     = 0;
        initialized_ = false;
    }

    void apply_coeffs(double sr, EqBandType type, double freq_hz, double q, double gain_db) noexcept;
    void set_target(double sr, const EqBandParams& bp, bool snap) noexcept;

    inline double process(double x) noexcept {
        if (ramp_rem > 0) {
            cur_logf    += step_logf;
            cur_q       += step_q;
            cur_gain_db += step_gain_db;
            --ramp_rem;
            if ((++sub_ctr & 7) == 0 || ramp_rem == 0) {
                if (ramp_rem == 0) {
                    cur_logf    = tgt_logf;
                    cur_q       = tgt_q;
                    cur_gain_db = tgt_gain_db;
                    cur_type    = tgt_type;
                }
                apply_coeffs(sr_, cur_type, std::exp(cur_logf), cur_q, cur_gain_db);
            }
        }
        if (bypass_) return x;
        return bq.process(x);
    }
};

struct EqChannelChain {
    static constexpr int kNumBands = ParametricEqParams::kNumBands;

    BiquadD hpf1, hpf2;
    BiquadD lpf1, lpf2;
    std::array<SmoothedBiquadD, kNumBands> bands;
    BiquadD tilt_low;
    BiquadD tilt_high;
    bool    need_snap = true;

    void reset() noexcept;
    void configure(int sample_rate, const ParametricEqParams& p) noexcept;

    inline float process(float x) noexcept {
        double y = static_cast<double>(x);
        y = hpf1.process(y);
        y = hpf2.process(y);
        y = lpf1.process(y);
        y = lpf2.process(y);
        for (int i = 0; i < kNumBands; ++i) {
            y = bands[static_cast<size_t>(i)].process(y);
        }
        y = tilt_low.process(y);
        y = tilt_high.process(y);
        return static_cast<float>(y);
    }
};

class ParametricEqState {
public:
    std::mutex mtx;
    int64_t expected_next_sample = -1;
    int     last_sample_rate     = 0;
    int     last_channels        = 0;
    std::vector<float> buf_l;
    std::vector<float> buf_r;

    void reset(int sample_rate) noexcept;
    void process_block(float* l, float* r, int n, int sample_rate, const ParametricEqParams& p) noexcept;

private:
    EqChannelChain ch_[2];
};

}
