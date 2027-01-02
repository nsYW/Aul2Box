#pragma once

#include "common_audio.hpp"

namespace saudio {

struct SpectralDenoiseParams {
    double reduction_db = 12.0;   // 0..36 dB max attenuation
    double sensitivity  = 1.5;    // 0.5..4.0 over-subtraction factor
    double floor_db     = -24.0;  // -60..-6 dB minimum gain floor
    double smooth       = 0.85;   // 0..0.98 Ephraim-Malah decision-directed smoothing
    bool   learn_noise  = false;  // Rapid noise-profile capture mode
    double wet_mix      = 1.0;    // 0..1 dry/wet blend
};

class SpectralDenoiseState {
public:
    std::mutex mtx;
    int64_t expected_next_sample = -1;
    int     last_sample_rate     = 0;
    int     last_channels        = 0;
    std::vector<float> buf_l;
    std::vector<float> buf_r;

    SpectralDenoiseState();
    void reset(int sample_rate) noexcept;
    int latency_samples() const noexcept { return kDryLag; }
    void process_block(float* l, float* r, int n, int sample_rate, const SpectralDenoiseParams& p) noexcept;

private:
    static constexpr int kFftN   = 1024;
    static constexpr int kHop    = 256; // 75% overlap (sqrt-Hann COLA = 2.0)
    static constexpr int kBins   = kFftN / 2 + 1;
    static constexpr int kDryLag = kFftN; // 1024 samples exact wet STFT/COLA impulse alignment (M08)

    struct Channel {
        std::array<float, kFftN>   in_fifo{};
        std::array<float, kFftN>   ola_acc{};
        std::array<float, kHop>    out_hop{};
        std::array<float, kDryLag> dry_delay{};
        int                        dry_pos = 0;

        std::array<float, kBins>   smooth_psd{};
        std::array<float, kBins>   noise_psd{};
        std::array<float, kBins>   min_psd{};
        std::array<float, kBins>   prev_post_psd{};
        std::array<float, kBins>   prev_gain{};
        std::array<float, kBins>   cur_gain{};
        int                        min_track_frames = 0;
        bool                       noise_init       = false;

        void reset() noexcept {
            in_fifo.fill(0.0f);
            ola_acc.fill(0.0f);
            out_hop.fill(0.0f);
            dry_delay.fill(0.0f);
            dry_pos = 0;
            smooth_psd.fill(1.0e-9f);
            noise_psd.fill(1.0e-9f);
            min_psd.fill(1.0e-9f);
            prev_post_psd.fill(0.0f);
            prev_gain.fill(1.0f);
            cur_gain.fill(1.0f);
            min_track_frames = 0;
            noise_init       = false;
        }
    };

    std::array<float, kFftN> win_{};
    std::array<float, kFftN> fft_re_{};
    std::array<float, kFftN> fft_im_{};
    Channel                  ch_[2];
    int                      fifo_pos_ = 0;

    void process_stft_frame(Channel& ch, const SpectralDenoiseParams& p) noexcept;
};

}
