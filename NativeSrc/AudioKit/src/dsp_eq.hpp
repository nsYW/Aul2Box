#pragma once

#include "common_audio.hpp"

namespace saudio {

struct ParametricEqParams {
    double sub_db       = 0.0;
    double low_mid_db   = 0.0;
    double mid_db       = 0.0;
    double presence_db  = 0.0;
    double air_db       = 0.0;
    double mid_q        = 1.0;
    double hpf_hz       = 20.0;
    double lpf_hz       = 22000.0;
    double tilt_db_oct  = 0.0;
    double output_db    = 0.0;
    bool   soft_clip    = true;    // Smooth knee soft-clip safety limiter
};

struct EqChannelChain {
    BiquadD hpf1, hpf2;
    BiquadD lpf1, lpf2;
    BiquadD sub_shelf;
    BiquadD low_mid_peak;
    BiquadD mid_peak;
    BiquadD presence_peak;
    BiquadD air_shelf;
    BiquadD tilt_low;
    BiquadD tilt_high;

    void reset() noexcept;
    void configure(int sample_rate, const ParametricEqParams& p) noexcept;
    inline float process(float x) noexcept {
        double y = static_cast<double>(x);
        y = hpf1.process(y);
        y = hpf2.process(y);
        y = lpf1.process(y);
        y = lpf2.process(y);
        y = sub_shelf.process(y);
        y = low_mid_peak.process(y);
        y = mid_peak.process(y);
        y = presence_peak.process(y);
        y = air_shelf.process(y);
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
