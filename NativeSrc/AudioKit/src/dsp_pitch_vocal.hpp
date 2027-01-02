#pragma once

#include "common_audio.hpp"
#include "dsp_dynamics.hpp"

namespace saudio {

enum class VocalMode : int {
    Off      = 0,
    Isolate  = 1,
    Karaoke  = 2,
};

struct PitchVocalParams {
    double    semitones     = 0.0;
    double    cents         = 0.0;
    VocalMode vocal_mode    = VocalMode::Off;
    double    vocal_strength = 1.0;
    double    vocal_low_hz  = 140.0;
    double    vocal_high_hz = 8000.0;
    bool      keep_subbass  = true;
    double    sub_excite    = 0.0;
};

class PitchVocalState {
public:
    std::mutex mtx;
    int64_t expected_next_sample = -1;
    int     last_sample_rate     = 0;
    int     last_channels        = 0;
    std::vector<float> buf_l;
    std::vector<float> buf_r;

    PitchVocalState();
    void reset(int sample_rate);
    int latency_samples() const noexcept { return win_len_ + delta_max_ + 8; }
    void process_block(float* l, float* r, int n, int sample_rate, const PitchVocalParams& p);

private:
    // WSOLA Streaming Pitch Shifter state
    int    win_len_       = 1024;
    int    hop_s_         = 512;
    int    delta_max_     = 128;
    std::vector<float> hann_;
    std::vector<float> in_l_;
    std::vector<float> in_r_;
    std::vector<float> ola_l_;
    std::vector<float> ola_r_;
    std::vector<float> prev_tpl_;
    int64_t input_count_ = 0;
    size_t ola_ready_     = 0;
    double resamp_phase_  = 0.0;
    bool   wsola_primed_  = false;
    bool   wsola_active_  = false;
    double last_wsola_ratio_ = 1.0;
    int    wsola_xfade_rem_  = 0;
    int    wsola_xfade_tot_  = 1;
    bool   wsola_xfade_to_wet_ = false;

    Lr4ThreeBand voc_xover_[2];
    double  mid_pow_      = 0.0;
    double  side_pow_     = 0.0;

    BiquadD sub_extract_[2];
    BiquadD sub_hpf_[2];
    BiquadD sub_lpf_[2];

    void init_wsola_window(int sample_rate);
    void clear_wsola_output_state() noexcept;
    void process_wsola_sample(float in_l_s, float in_r_s, double ratio, bool stereo,
                              float& out_l_s, float& out_r_s) noexcept;
    void process_wsola(float* l, float* r, int n, double ratio, bool stereo);
};

}
