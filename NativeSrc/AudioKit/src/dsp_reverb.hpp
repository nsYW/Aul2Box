#pragma once

#include "common_audio.hpp"

namespace saudio {

struct ReverbParams {
    double pre_delay_ms = 15.0;
    double room_size    = 1.0;
    double rt60_sec     = 2.0;
    double hf_damping   = 0.35;
    double wet_mix      = 0.30;
    double stereo_width = 1.0;
    double haas_ms      = 0.0;
};

class HadamardReverbState {
public:
    std::mutex mtx;
    int64_t expected_next_sample = -1;
    int     last_sample_rate     = 0;
    int     last_channels        = 0;
    std::vector<float> buf_l;
    std::vector<float> buf_r;

    HadamardReverbState();
    void reset(int sample_rate) noexcept;
    void process_block(float* l, float* r, int n, int sample_rate, const ReverbParams& p);

private:
    static constexpr int kNumLines       = 8;
    static constexpr int kMaxDelayLen    = 16384;
    static constexpr int kDelayMask      = kMaxDelayLen - 1;
    static constexpr int kMaxPreDelay    = 16384;
    static constexpr int kPreDelayMask   = kMaxPreDelay - 1;
    static constexpr int kMaxHaasDelay   = 4096;
    static constexpr int kHaasMask       = kMaxHaasDelay - 1;

    std::vector<float> delay_lines_;
    std::vector<float> pre_l_;
    std::vector<float> pre_r_;
    std::vector<float> haas_l_;
    std::vector<float> haas_r_;
    std::vector<float> wet_l_tmp_;
    std::vector<float> wet_r_tmp_;

    std::array<int,   kNumLines> write_pos_{};
    std::array<float, kNumLines> damp_state_{};
    std::array<float, kNumLines> dc_x1_{};
    std::array<float, kNumLines> dc_y1_{};
    int pre_pos_  = 0;
    int haas_pos_ = 0;

    static void hadamard8_ortho(float v[8]) noexcept;
};

}
