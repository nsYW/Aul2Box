#pragma once

#include "common_audio.hpp"

namespace saudio {

enum class ReverbEngine : int {
    HadamardFdn    = 0,
    FftConvolution = 1
};

enum class ReverbIrPreset : int {
    ConcertHall = 0,
    StudioRoom  = 1,
    VintagePlate = 2,
    Cathedral   = 3
};

struct ReverbParams {
    ReverbEngine   engine       = ReverbEngine::HadamardFdn;
    ReverbIrPreset ir_preset    = ReverbIrPreset::ConcertHall;
    std::wstring   ir_wav_path;
    double         pre_delay_ms = 15.0;
    double         room_size    = 1.0;
    double         rt60_sec     = 2.0;
    double         hf_damping   = 0.35;
    double         wet_mix      = 0.30;
    double         stereo_width = 1.0;
    double         haas_ms      = 0.0;
};

struct PartitionedIrAsset {
    static constexpr int kBlockSize     = 256;
    static constexpr int kFftSize       = 512;
    static constexpr int kBins          = kFftSize / 2 + 1; // 257 Hermitian bins
    static constexpr int kMaxPartitions = 384;              // Up to ~2.05s @ 48kHz

    int sample_rate    = 48000;
    int ir_length      = 0;
    int num_tail_parts = 0;

    // Head FIR taps h[0..255] stored in REVERSED order [h[255]..h[0]] for contiguous AVX2 dot product
    std::array<float, kBlockSize> head_l_rev{};
    std::array<float, kBlockSize> head_r_rev{};

    // Tail partitions p = 0..num_tail_parts-1 corresponding to h[(p+1)*B .. (p+2)*B - 1]
    // Layout: [p * kBins + bin]
    std::vector<float> tail_l_re;
    std::vector<float> tail_l_im;
    std::vector<float> tail_r_re;
    std::vector<float> tail_r_im;

    uint64_t approx_bytes() const noexcept {
        return sizeof(*this)
             + (tail_l_re.size() + tail_l_im.size() + tail_r_re.size() + tail_r_im.size()) * sizeof(float);
    }
};

// Evict global convolution IR cache (called on clear_cache & PerfOpt v2 cooperative eviction)
uint64_t clear_reverb_ir_cache() noexcept;

class HadamardReverbState {
public:
    std::mutex mtx;
    int64_t expected_next_sample = -1;
    int     last_sample_rate     = 0;
    int     last_channels        = 0;
    std::vector<float> buf_l;
    std::vector<float> buf_r;

    HadamardReverbState();
    void reset(int sample_rate);
    void process_block(float* l, float* r, int n, int sample_rate, const ReverbParams& p);

private:
    static constexpr int kNumLines       = 8;
    static constexpr int kMinDelayLen    = 16384;
    static constexpr int kMinPreDelay    = 16384;
    static constexpr int kMinHaasDelay   = 4096;

    static constexpr int kConvB          = PartitionedIrAsset::kBlockSize;
    static constexpr int kConvN          = PartitionedIrAsset::kFftSize;
    static constexpr int kConvBins       = PartitionedIrAsset::kBins;
    static constexpr int kConvMaxParts   = PartitionedIrAsset::kMaxPartitions;

    // Sample-rate-scaled ring buffer capacities & masks (M16: full 200ms pre-delay & 30ms Haas up to 384 kHz)
    int delay_cap_  = kMinDelayLen;
    int delay_mask_ = kMinDelayLen - 1;
    int pre_cap_    = kMinPreDelay;
    int pre_mask_   = kMinPreDelay - 1;
    int haas_cap_   = kMinHaasDelay;
    int haas_mask_  = kMinHaasDelay - 1;

    // Hadamard FDN buffers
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

    // Zero-Latency Hybrid Uniform-Partitioned Overlap-Save FFT Convolver state
    std::shared_ptr<PartitionedIrAsset> active_ir_;
    std::wstring                        active_ir_key_;
    int                                 conv_block_pos_ = 0;
    int                                 fdl_head_       = 0;
    std::array<float, kConvB * 2>       head_hist_l_{};   // [prev_B | cur_B] linear history for AVX2 dot
    std::array<float, kConvB * 2>       head_hist_r_{};
    std::array<float, kConvB>           prev_blk_l_{};
    std::array<float, kConvB>           prev_blk_r_{};
    std::array<float, kConvB>           cur_blk_l_{};
    std::array<float, kConvB>           cur_blk_r_{};
    std::array<float, kConvB>           tail_out_l_{};
    std::array<float, kConvB>           tail_out_r_{};
    std::vector<float>                  fdl_l_re_;        // kConvMaxParts * kConvBins
    std::vector<float>                  fdl_l_im_;
    std::vector<float>                  fdl_r_re_;
    std::vector<float>                  fdl_r_im_;
    std::array<float, kConvN>           fft_re_{};
    std::array<float, kConvN>           fft_im_{};
    std::array<float, kConvBins>        acc_re_{};
    std::array<float, kConvBins>        acc_im_{};

    void ensure_delay_capacities(int sr);
    void reset_convolver() noexcept;
    void ensure_ir_loaded(int sr, const ReverbParams& p);
    void advance_conv_partition(bool stereo) noexcept;
    void process_fft_convolution(float* l, float* r, int n, int sr, const ReverbParams& p);

    static void hadamard8_ortho(float v[8]) noexcept;
};

}
