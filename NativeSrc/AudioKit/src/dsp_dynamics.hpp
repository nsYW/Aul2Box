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

enum class SidechainMode : int {
    Off          = 0,
    SendToBus    = 1,
    DuckFromBus  = 2,
    InternalDuck = 3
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

    // Cross-track & internal RMS sidechain ducking
    SidechainMode sc_mode       = SidechainMode::Off;
    int           sc_bus        = 1;     // 1..4
    double        sc_thresh_db  = -24.0;
    double        sc_depth_db   = 12.0;
    double        sc_attack_ms  = 10.0;
    double        sc_release_ms = 200.0;
};

struct DynamicsTelemetry {
    double momentary_lufs    = -70.0;
    double short_term_lufs   = -70.0;
    double integrated_lufs   = -70.0;
    double true_peak_dbtp    = -144.0;
    double gain_reduction_db = 0.0;
    double dynamic_range_lu  = 0.0;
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

// ITU-R BS.1770-4 Annex 2 48-tap 4-phase Polyphase FIR True-Peak Coefficients (12 taps/phase, DC gain = 1.0)
struct Bs1770TruePeakTable {
    float phase1[12];
    float phase2[12];
    float phase3[12];
};
const Bs1770TruePeakTable& get_bs1770_true_peak_table() noexcept;

// Exact ITU-R BS.1770-4 Gated Integrated Loudness Measurement (mono & stereo)
double measure_lufs_mono(const float* samples, size_t count, int sample_rate);
double measure_lufs_stereo(const float* left, const float* right, size_t count, int sample_rate);

// Shared ITU-R BS.1770-4 Streaming Loudness Meter (400ms overlapping blocks, -70 LUFS abs + -10 LU rel gating)
// Used identically by both DynamicsState and AudioLiveBusHub (M06/M19), with lightweight block checkpoint/rollback (M02).
class Bs1770LoudnessMeter {
public:
    struct EnergyBin {
        double   sum   = 0.0;
        uint64_t count = 0;
    };

    struct Checkpoint {
        KWeightFilter          kw[2]{};
        int                    hop_samples       = 4800;
        int                    hop_accum_count   = 0;
        double                 hop_energy_sum    = 0.0;
        std::array<double, 30> ring_100ms{};
        int                    ring_100ms_pos    = 0;
        int                    ring_100ms_filled = 0;
        double                 integ_energy_sum  = 0.0;
        uint64_t               integ_block_count = 0;
        double                 momentary_lufs    = -70.0;
        double                 short_term_lufs   = -70.0;
        double                 integrated_lufs   = -70.0;
        double                 dynamic_range_lu  = 0.0;
    };

    void reset(int sample_rate);
    void reset_accumulators_keep_filters() noexcept;
    void configure_sr(int sample_rate) noexcept;

    bool is_initialized() const noexcept { return integrated_bins_.size() == kNumBins; }

    void begin_block(Checkpoint& out_cp) noexcept;
    void rollback_block(const Checkpoint& cp) noexcept;

    void process_sample(double xl, double xr, bool stereo) noexcept;

    double momentary_lufs()  const noexcept { return momentary_lufs_; }
    double short_term_lufs() const noexcept { return short_term_lufs_; }
    double integrated_lufs() const noexcept { return integrated_lufs_; }
    double dynamic_range_lu() const noexcept { return dynamic_range_lu_; }
    int    hops_filled()     const noexcept { return ring_100ms_filled_; }

private:
    static constexpr size_t kNumBins = 14000;

    void meter_block(double z) noexcept;

    KWeightFilter          kw_[2]{};
    int                    hop_samples_       = 4800;
    int                    hop_accum_count_   = 0;
    double                 hop_energy_sum_    = 0.0;
    std::array<double, 30> ring_100ms_{};
    int                    ring_100ms_pos_    = 0;
    int                    ring_100ms_filled_ = 0;
    double                 integ_energy_sum_  = 0.0;
    uint64_t               integ_block_count_ = 0;
    std::vector<EnergyBin> integrated_bins_;
    double                 momentary_lufs_    = -70.0;
    double                 short_term_lufs_   = -70.0;
    double                 integrated_lufs_   = -70.0;
    double                 dynamic_range_lu_  = 0.0;

    // Undo log of bins incremented during the current block (typically 0..2 entries)
    std::array<std::pair<size_t, double>, 32> block_bin_undo_{};
    size_t block_bin_undo_cnt_ = 0;
    bool   block_bin_undo_overflow_ = false;
};

// Cross-track sidechain bus (4 stereo buses, per-source sample-interval tracking — M07)
void sidechain_bus_publish(int bus_1based, float env_lin,
                           int64_t source_id = 0, int64_t sample_index = -1, int sample_count = 0) noexcept;
float sidechain_bus_read(int bus_1based) noexcept;
float sidechain_bus_read_interval(int bus_1based, int64_t sample_index, int sample_count,
                                  int64_t& last_consumed_end) noexcept;
void sidechain_bus_reset_all() noexcept;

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

// Fixed-capacity O(1) amortized Monotonic Deque Sliding-Window Maximum (zero heap allocations)
template <size_t CapPow2>
class MonoDequeMax {
    static_assert((CapPow2 & (CapPow2 - 1)) == 0 && CapPow2 >= 16);
    static constexpr size_t kMask = CapPow2 - 1;
public:
    struct Node {
        uint64_t seq = 0;
        float    val = 0.0f;
    };

    void clear() noexcept {
        head_ = 0;
        tail_ = 0;
    }

    inline float push_and_max(uint64_t seq, float val, uint64_t window_len) noexcept {
        const uint64_t min_seq = (seq >= window_len) ? (seq - window_len + 1u) : 0u;
        return push_and_max_since(seq, val, min_seq);
    }

    inline float push_and_max_since(uint64_t seq, float val, uint64_t min_valid_seq) noexcept {
        while (head_ != tail_) {
            const size_t back = (tail_ - 1) & kMask;
            if (ring_[back].val <= val) {
                tail_ = back;
            } else {
                break;
            }
        }
        ring_[tail_] = { seq, val };
        tail_ = (tail_ + 1) & kMask;
        if (tail_ == head_) {
            head_ = (head_ + 1) & kMask;
        }
        while (head_ != tail_ && ring_[head_].seq < min_valid_seq) {
            head_ = (head_ + 1) & kMask;
        }
        return (head_ != tail_) ? ring_[head_].val : val;
    }

private:
    std::array<Node, CapPow2> ring_{};
    size_t head_ = 0;
    size_t tail_ = 0;
};

class DynamicsState {
public:
    std::mutex mtx;
    int64_t expected_next_sample = -1;
    int     last_sample_rate     = 0;
    int     last_channels        = 0;
    std::vector<float> buf_l;
    std::vector<float> buf_r;

    void reset(int sample_rate);
    void process_block(float* l, float* r, int n, int sample_rate, const DynamicsParams& p,
                       int64_t source_id = 0, int64_t sample_index = -1);

    double last_momentary_lufs() const noexcept { return momentary_lufs_; }
    double last_short_term_lufs() const noexcept { return short_term_lufs_; }
    int lookahead_samples() const noexcept { return la_len_; }
    double last_integrated_lufs() const noexcept { return integrated_lufs_; }
    uint64_t alloc_failure_count() const noexcept { return alloc_failures_; }
    bool is_initialized() const noexcept { return initialized_; }
    DynamicsTelemetry last_telemetry() const noexcept {
        return { momentary_lufs_, short_term_lufs_, integrated_lufs_, true_peak_dbtp_, gain_reduction_db_, dynamic_range_lu_ };
    }

private:
    bool ensure_allocated(int sr, int n, bool stereo) noexcept;

    bool    initialized_    = false;
    uint64_t alloc_failures_ = 0;
    uint64_t lufs_reset_gen_ = 0;

    Lr4ThreeBand xover_[2];
    double band_env_db_[3] = { -120.0, -120.0, -120.0 };

    // Sidechain ducking envelope state
    double  sc_env_lin_        = 0.0;
    double  sc_gain_lin_       = 1.0;
    int64_t sc_last_consumed_  = -1;

    // Streaming ITU-R BS.1770-4 K-weighting + Momentary (400ms), Short-Term (3s) & Integrated LUFS state
    // Separate control meter (pre-norm) and output meter (post-norm & post-limiter) (M06)
    Bs1770LoudnessMeter ctrl_lufs_;
    Bs1770LoudnessMeter out_lufs_;
    double momentary_lufs_    = -70.0;
    double short_term_lufs_   = -70.0;
    double integrated_lufs_   = -70.0;
    double true_peak_dbtp_    = -144.0;
    double gain_reduction_db_ = 0.0;
    double dynamic_range_lu_  = 0.0;
    double lufs_gain_lin_     = 1.0;

    // O(1) Monotonic Deque Lookahead + 48-tap 4x Polyphase BS.1770-4 True-Peak Limiter
    static constexpr int kMaxLookahead = 4096; // 10 ms even at 384 kHz (power of 2)
    static constexpr int kLaMask       = kMaxLookahead - 1;
    std::array<float, kMaxLookahead> la_l_{};
    std::array<float, kMaxLookahead> la_r_{};
    MonoDequeMax<8192>               la_max_dq_;
    uint64_t                         la_seq_   = 0;
    int                              la_wr_    = 0;
    int                              la_len_   = 144;
    double                           la_cur_d_ = 144.0;
    bool                             la_primed_ = false;
    std::array<float, 11>            tp_hist_l_{};
    std::array<float, 11>            tp_hist_r_{};
    std::array<float, 11>            post_hist_l_{}, post_hist_r_{};
    std::vector<float>               tp_pad_l_;
    std::vector<float>               tp_pad_r_;
    std::vector<float>               tp_pk_l_;
    std::vector<float>               tp_pk_r_;
    double                           lim_gain_ = 1.0;
};

}
