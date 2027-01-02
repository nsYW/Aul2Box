#include "dsp_dynamics.hpp"
#include "audio_simd.hpp"

namespace saudio {

namespace {

constexpr int kNumSidechainBuses = 4;
constexpr int kMaxSidechainSources = 8;

struct SidechainSlot {
    int64_t  source_id    = 0;
    int64_t  start_sample = 0;
    int64_t  end_sample   = 0;
    float    env_lin      = 0.0f;
    uint64_t seq          = 0;
    bool     valid        = false;
    bool     has_interval = false;
};

struct SidechainBusState {
    std::mutex                                  mtx;
    std::array<SidechainSlot, kMaxSidechainSources> slots{};
    uint64_t                                    seq = 0;
};

std::array<SidechainBusState, kNumSidechainBuses> g_sidechain_buses{};

// Modified Bessel function of the first kind I0(x) for Kaiser window construction
double bessel_i0(double x) noexcept {
    double sum = 1.0;
    double term = 1.0;
    const double half_x2 = 0.25 * x * x;
    for (int k = 1; k <= 24; ++k) {
        term *= half_x2 / (static_cast<double>(k) * static_cast<double>(k));
        sum += term;
        if (term < 1.0e-15 * sum) break;
    }
    return sum;
}

Bs1770TruePeakTable build_bs1770_true_peak_table() noexcept {
    // 48-tap (12 taps x 4 phases) Kaiser-windowed sinc prototype matching ITU-R BS.1770-4 Annex 2
    // Cutoff = 0.25 * fs_4x (Nyquist of base rate), beta = 6.2 (>65 dB stopband, <0.01 dB ripple)
    Bs1770TruePeakTable tbl{};
    constexpr int    kTaps = 12;
    constexpr double kBeta = 6.2;
    const double inv_i0 = 1.0 / bessel_i0(kBeta);

    auto fill_phase = [&](int phase, float out[kTaps]) {
        const double frac = static_cast<double>(phase) * 0.25; // 0.25, 0.50, 0.75 between s[5] and s[6]
        double coeffs[kTaps];
        double sum = 0.0;
        const double half_span = 6.0;
        for (int k = 0; k < kTaps; ++k) {
            const double t = (5.0 + frac) - static_cast<double>(k); // distance from sample k in base-rate samples
            const double sinc_v = (std::fabs(t) < 1.0e-12) ? 1.0 : (std::sin(kPi * t) / (kPi * t));
            const double u = t / half_span;
            const double w = (std::fabs(u) < 1.0) ? (bessel_i0(kBeta * std::sqrt(1.0 - u * u)) * inv_i0) : 0.0;
            coeffs[k] = sinc_v * w;
            sum += coeffs[k];
        }
        const double inv_sum = (std::fabs(sum) > 1.0e-12) ? (1.0 / sum) : 1.0;
        for (int k = 0; k < kTaps; ++k) {
            out[k] = static_cast<float>(coeffs[k] * inv_sum);
        }
    };

    fill_phase(1, tbl.phase1);
    fill_phase(2, tbl.phase2);
    fill_phase(3, tbl.phase3);
    return tbl;
}

} // namespace

const Bs1770TruePeakTable& get_bs1770_true_peak_table() noexcept {
    static const Bs1770TruePeakTable kTable = build_bs1770_true_peak_table();
    return kTable;
}

void sidechain_bus_publish(int bus_1based, float env_lin,
                           int64_t source_id, int64_t sample_index, int sample_count) noexcept {
    const int idx = std::clamp(bus_1based - 1, 0, kNumSidechainBuses - 1);
    auto& bus = g_sidechain_buses[static_cast<size_t>(idx)];
    std::lock_guard<std::mutex> lk(bus.mtx);

    size_t target = kMaxSidechainSources;
    size_t free_idx = kMaxSidechainSources;
    size_t oldest_idx = 0;
    uint64_t oldest_seq = UINT64_MAX;

    for (size_t i = 0; i < bus.slots.size(); ++i) {
        const auto& s = bus.slots[i];
        if (s.valid && s.source_id == source_id) {
            target = i;
            break;
        }
        if (!s.valid && free_idx == kMaxSidechainSources) {
            free_idx = i;
        }
        if (s.valid && s.seq < oldest_seq) {
            oldest_seq = s.seq;
            oldest_idx = i;
        }
    }
    if (target == kMaxSidechainSources) {
        target = (free_idx < kMaxSidechainSources) ? free_idx : oldest_idx;
    }

    auto& slot = bus.slots[target];
    slot.source_id    = source_id;
    slot.env_lin      = clamp_f(env_lin, 0.0f, 16.0f);
    slot.seq          = ++bus.seq;
    slot.valid        = true;
    slot.has_interval = (sample_index >= 0 && sample_count > 0);
    slot.start_sample = slot.has_interval ? sample_index : 0;
    slot.end_sample   = slot.has_interval ? (sample_index + static_cast<int64_t>(sample_count)) : 0;
}

float sidechain_bus_read(int bus_1based) noexcept {
    const int idx = std::clamp(bus_1based - 1, 0, kNumSidechainBuses - 1);
    auto& bus = g_sidechain_buses[static_cast<size_t>(idx)];
    std::lock_guard<std::mutex> lk(bus.mtx);
    float best = 0.0f;
    for (const auto& s : bus.slots) {
        if (s.valid && s.env_lin > best) best = s.env_lin;
    }
    return best;
}

float sidechain_bus_read_interval(int bus_1based, int64_t sample_index, int sample_count,
                                  int64_t& last_consumed_end) noexcept {
    if (sample_index < 0 || sample_count <= 0) {
        return sidechain_bus_read(bus_1based);
    }
    const int idx = std::clamp(bus_1based - 1, 0, kNumSidechainBuses - 1);
    auto& bus = g_sidechain_buses[static_cast<size_t>(idx)];
    std::lock_guard<std::mutex> lk(bus.mtx);

    const int64_t rec_start = sample_index;
    const int64_t rec_end   = sample_index + static_cast<int64_t>(sample_count);

    // Pass 1: exact overlapping sender intervals on this bus (supports multiple active sources)
    bool    found_overlap = false;
    float   best_overlap  = 0.0f;
    int64_t max_end       = last_consumed_end;
    for (const auto& s : bus.slots) {
        if (!s.valid || !s.has_interval) continue;
        if (s.start_sample < rec_end && s.end_sample > rec_start) {
            found_overlap = true;
            if (s.env_lin > best_overlap) best_overlap = s.env_lin;
            if (s.end_sample > max_end)   max_end      = s.end_sample;
        }
    }
    if (found_overlap) {
        last_consumed_end = max_end;
        return best_overlap;
    }

    // Pass 2: receiver ran before sender on this block — allow at most one unconsumed immediately-adjacent block
    bool    found_lag = false;
    float   best_lag  = 0.0f;
    int64_t lag_end   = last_consumed_end;
    for (const auto& s : bus.slots) {
        if (!s.valid || !s.has_interval) continue;
        if (s.end_sample == rec_start && s.end_sample > last_consumed_end) {
            found_lag = true;
            if (s.env_lin > best_lag) best_lag = s.env_lin;
            if (s.end_sample > lag_end) lag_end = s.end_sample;
        }
    }
    if (found_lag) {
        last_consumed_end = lag_end;
        return best_lag;
    }

    // No fresh sender covering this interval -> decay back to 0.0 via normal release
    return 0.0f;
}

void sidechain_bus_reset_all() noexcept {
    for (auto& bus : g_sidechain_buses) {
        std::lock_guard<std::mutex> lk(bus.mtx);
        for (auto& s : bus.slots) s = SidechainSlot{};
        bus.seq = 0;
    }
}

void KWeightFilter::configure(int sample_rate) noexcept {
    const int sr = clamp_sr(sample_rate);
    if (sr == 48000) {
        // Exact ITU-R BS.1770-4 Table 1 & Table 2 coefficients at 48 kHz
        stage1.set_coeffs(
            1.53512485958697,
           -2.69169618940638,
            1.19839281085285,
           -1.69065929318241,
            0.73248077421585);
        stage2.set_coeffs(
            1.0,
           -2.0,
            1.0,
           -1.99004745483398,
            0.99007225036621);
        return;
    }

    const double fs = static_cast<double>(sr);
    {
        constexpr double f0 = 1681.974450955533;
        constexpr double G  = 3.999843853973347;
        constexpr double Q  = 0.7071752369554196;
        const double K  = std::tan(kPi * f0 / fs);
        const double Vh = std::pow(10.0, G / 20.0);
        const double Vb = std::pow(Vh, 0.4996667741545416);
        const double a0 = 1.0 + K / Q + K * K;
        stage1.set_coeffs(
            (Vh + Vb * K / Q + K * K) / a0,
            2.0 * (K * K - Vh) / a0,
            (Vh - Vb * K / Q + K * K) / a0,
            2.0 * (K * K - 1.0) / a0,
            (1.0 - K / Q + K * K) / a0);
    }
    {
        constexpr double f0 = 38.13547087602444;
        constexpr double Q  = 0.5003270373238773;
        const double K  = std::tan(kPi * f0 / fs);
        const double a0 = 1.0 + K / Q + K * K;
        stage2.set_coeffs(
            1.0,
           -2.0,
            1.0,
            2.0 * (K * K - 1.0) / a0,
            (1.0 - K / Q + K * K) / a0);
    }
}

static const double absolute_gate = std::pow(10.0, (-70.0 + 0.691) / 10.0);

void Bs1770LoudnessMeter::reset(int sample_rate) {
    const int sr = clamp_sr(sample_rate);
    if (integrated_bins_.size() != kNumBins) {
        integrated_bins_.assign(kNumBins, EnergyBin{});
    } else {
        std::fill(integrated_bins_.begin(), integrated_bins_.end(), EnergyBin{});
    }
    kw_[0].configure(sr);
    kw_[1].configure(sr);
    kw_[0].reset();
    kw_[1].reset();
    hop_samples_             = std::max(64, sr / 10);
    hop_accum_count_         = 0;
    hop_energy_sum_          = 0.0;
    ring_100ms_.fill(0.0);
    ring_100ms_pos_          = 0;
    ring_100ms_filled_       = 0;
    integ_energy_sum_        = 0.0;
    integ_block_count_       = 0;
    momentary_lufs_          = -70.0;
    short_term_lufs_         = -70.0;
    integrated_lufs_         = -70.0;
    dynamic_range_lu_        = 0.0;
    block_bin_undo_cnt_      = 0;
    block_bin_undo_overflow_ = false;
}

void Bs1770LoudnessMeter::reset_accumulators_keep_filters() noexcept {
    std::fill(integrated_bins_.begin(), integrated_bins_.end(), EnergyBin{});
    hop_accum_count_         = 0;
    hop_energy_sum_          = 0.0;
    ring_100ms_.fill(0.0);
    ring_100ms_pos_          = 0;
    ring_100ms_filled_       = 0;
    integ_energy_sum_        = 0.0;
    integ_block_count_       = 0;
    momentary_lufs_          = -70.0;
    short_term_lufs_         = -70.0;
    integrated_lufs_         = -70.0;
    dynamic_range_lu_        = 0.0;
    block_bin_undo_cnt_      = 0;
    block_bin_undo_overflow_ = false;
}

void Bs1770LoudnessMeter::configure_sr(int sample_rate) noexcept {
    const int sr = clamp_sr(sample_rate);
    kw_[0].configure(sr);
    kw_[1].configure(sr);
    hop_samples_ = std::max(64, sr / 10);
}

void Bs1770LoudnessMeter::begin_block(Checkpoint& out_cp) noexcept {
    out_cp.kw[0]             = kw_[0];
    out_cp.kw[1]             = kw_[1];
    out_cp.hop_samples       = hop_samples_;
    out_cp.hop_accum_count   = hop_accum_count_;
    out_cp.hop_energy_sum    = hop_energy_sum_;
    out_cp.ring_100ms        = ring_100ms_;
    out_cp.ring_100ms_pos    = ring_100ms_pos_;
    out_cp.ring_100ms_filled = ring_100ms_filled_;
    out_cp.integ_energy_sum  = integ_energy_sum_;
    out_cp.integ_block_count = integ_block_count_;
    out_cp.momentary_lufs    = momentary_lufs_;
    out_cp.short_term_lufs   = short_term_lufs_;
    out_cp.integrated_lufs   = integrated_lufs_;
    out_cp.dynamic_range_lu  = dynamic_range_lu_;
    block_bin_undo_cnt_      = 0;
    block_bin_undo_overflow_ = false;
}

void Bs1770LoudnessMeter::rollback_block(const Checkpoint& cp) noexcept {
    if (!block_bin_undo_overflow_ && integrated_bins_.size() == kNumBins) {
        for (size_t i = 0; i < block_bin_undo_cnt_; ++i) {
            const size_t idx = block_bin_undo_[i].first;
            const double z   = block_bin_undo_[i].second;
            auto& bin = integrated_bins_[idx];
            if (bin.count <= 1u) {
                bin.count = 0u;
                bin.sum   = 0.0;
            } else {
                --bin.count;
                bin.sum = std::max(0.0, bin.sum - z);
            }
        }
    }
    block_bin_undo_cnt_      = 0;
    block_bin_undo_overflow_ = false;
    kw_[0]                   = cp.kw[0];
    kw_[1]                   = cp.kw[1];
    hop_samples_             = cp.hop_samples;
    hop_accum_count_         = cp.hop_accum_count;
    hop_energy_sum_          = cp.hop_energy_sum;
    ring_100ms_              = cp.ring_100ms;
    ring_100ms_pos_          = cp.ring_100ms_pos;
    ring_100ms_filled_       = cp.ring_100ms_filled;
    integ_energy_sum_        = cp.integ_energy_sum;
    integ_block_count_       = cp.integ_block_count;
    momentary_lufs_          = cp.momentary_lufs;
    short_term_lufs_         = cp.short_term_lufs;
    integrated_lufs_         = cp.integrated_lufs;
    dynamic_range_lu_        = cp.dynamic_range_lu;
}

void Bs1770LoudnessMeter::meter_block(double z) noexcept {
    if (!(z > absolute_gate) || integrated_bins_.size() != kNumBins) return;
    const auto bucket = [](double energy) noexcept {
        return static_cast<size_t>(std::clamp(static_cast<int>(1000.0 * std::log10(energy / absolute_gate)), 0, 13999));
    };
    const size_t bidx = bucket(z);
    auto& b = integrated_bins_[bidx];
    b.sum += z;
    ++b.count;
    if (block_bin_undo_cnt_ < block_bin_undo_.size()) {
        block_bin_undo_[block_bin_undo_cnt_++] = { bidx, z };
    } else {
        block_bin_undo_overflow_ = true;
    }
    integ_energy_sum_ += z;
    ++integ_block_count_;
    const double gate = std::max(absolute_gate, 0.1 * integ_energy_sum_ / static_cast<double>(integ_block_count_));
    double energy = 0.0;
    uint64_t count = 0;
    for (size_t i = bucket(gate); i < integrated_bins_.size(); ++i) {
        const auto& bin = integrated_bins_[i];
        if (bin.count > 0u && bin.sum > static_cast<double>(bin.count) * gate) {
            energy += bin.sum;
            count += bin.count;
        }
    }
    integrated_lufs_ = count ? (-0.691 + 10.0 * std::log10(energy / static_cast<double>(count))) : -70.0;
}

void Bs1770LoudnessMeter::process_sample(double xl, double xr, bool stereo) noexcept {
    const double kl = kw_[0].process(xl);
    const double kr = stereo ? kw_[1].process(xr) : 0.0;
    hop_energy_sum_ += stereo ? (kl * kl + kr * kr) : (kl * kl);
    ++hop_accum_count_;
    if (hop_accum_count_ < hop_samples_) return;

    const double z = hop_energy_sum_ / static_cast<double>(hop_accum_count_);
    hop_energy_sum_  = 0.0;
    hop_accum_count_ = 0;

    ring_100ms_[static_cast<size_t>(ring_100ms_pos_)] = z;
    ring_100ms_pos_ = (ring_100ms_pos_ + 1) % 30;
    if (ring_100ms_filled_ < 30) ++ring_100ms_filled_;

    // Momentary LUFS (last 400ms = 4 overlapping 100ms hops)
    const int m_cnt = std::min(4, ring_100ms_filled_);
    double m_sum = 0.0;
    for (int k = 0; k < m_cnt; ++k) {
        const int idx = (ring_100ms_pos_ - 1 - k + 30) % 30;
        m_sum += ring_100ms_[static_cast<size_t>(idx)];
    }
    const double m_z = m_sum / static_cast<double>(std::max(1, m_cnt));
    momentary_lufs_ = (m_z > 1.0e-12) ? (-0.691 + 10.0 * std::log10(m_z)) : -70.0;

    // Short-Term LUFS (3.0s = 30 hops) + Dynamic Range (LRA spread)
    double st_sum = 0.0;
    double lo_lufs = 0.0, hi_lufs = -70.0;
    int active_hops = 0;
    for (int k = 0; k < ring_100ms_filled_; ++k) {
        const double hz = ring_100ms_[static_cast<size_t>(k)];
        st_sum += hz;
        if (hz > 1.0e-7) {
            const double lu = -0.691 + 10.0 * std::log10(hz);
            if (active_hops == 0) { lo_lufs = hi_lufs = lu; }
            else { lo_lufs = std::min(lo_lufs, lu); hi_lufs = std::max(hi_lufs, lu); }
            ++active_hops;
        }
    }
    const double st_z = st_sum / static_cast<double>(ring_100ms_filled_);
    short_term_lufs_  = (st_z > 1.0e-12) ? (-0.691 + 10.0 * std::log10(st_z)) : -70.0;
    dynamic_range_lu_ = (active_hops >= 2) ? clamp_d(hi_lufs - lo_lufs, 0.0, 40.0) : 0.0;

    if (m_cnt == 4) {
        meter_block(m_z);
    } else {
        integrated_lufs_ = momentary_lufs_;
    }
}

static double compute_bs1770_gated_lufs(const std::vector<double>& block_z) noexcept {
    if (block_z.empty()) return -70.0;

    const double abs_thresh = absolute_gate;
    double sum_abs = 0.0;
    size_t cnt_abs = 0;
    for (double z : block_z) {
        if (z > abs_thresh) {
            sum_abs += z;
            ++cnt_abs;
        }
    }
    if (cnt_abs == 0) return -70.0;
    const double mean_abs = sum_abs / static_cast<double>(cnt_abs);

    const double rel_thresh = mean_abs * 0.1;
    double sum_rel = 0.0;
    size_t cnt_rel = 0;
    for (double z : block_z) {
        if (z > abs_thresh && z > rel_thresh) {
            sum_rel += z;
            ++cnt_rel;
        }
    }
    if (cnt_rel == 0) {
        return -0.691 + 10.0 * std::log10(std::max(mean_abs, 1.0e-12));
    }
    const double mean_rel = sum_rel / static_cast<double>(cnt_rel);
    return -0.691 + 10.0 * std::log10(std::max(mean_rel, 1.0e-12));
}

double measure_lufs_mono(const float* samples, size_t count, int sample_rate) {
    if (!samples || count == 0) return -70.0;
    const int sr = clamp_sr(sample_rate);
    KWeightFilter kw;
    kw.configure(sr);

    const size_t block_len = static_cast<size_t>(std::max(1, (sr * 4) / 10));
    const size_t hop_len   = static_cast<size_t>(std::max(1, sr / 10));

    if (count < block_len) {
        double sum_sq = 0.0;
        for (size_t i = 0; i < count; ++i) {
            double y = kw.process(static_cast<double>(sanitize_sample(samples[i])));
            sum_sq += y * y;
        }
        double z = sum_sq / static_cast<double>(count);
        if (z <= 1.0e-12) return -70.0;
        return -0.691 + 10.0 * std::log10(z);
    }

    std::vector<double> hop_e;
    hop_e.reserve(count / hop_len + 1);
    for (size_t pos = 0; pos + hop_len <= count; pos += hop_len) {
        double e = 0.0;
        for (size_t i = 0; i < hop_len; ++i) {
            double y = kw.process(static_cast<double>(sanitize_sample(samples[pos + i])));
            e += y * y;
        }
        hop_e.push_back(e / static_cast<double>(hop_len));
    }
    if (hop_e.size() < 4) {
        double avg = 0.0;
        for (double v : hop_e) avg += v;
        avg /= static_cast<double>(std::max<size_t>(1, hop_e.size()));
        if (avg <= 1.0e-12) return -70.0;
        return -0.691 + 10.0 * std::log10(avg);
    }

    std::vector<double> block_z;
    block_z.reserve(hop_e.size() - 3);
    for (size_t i = 0; i + 4 <= hop_e.size(); ++i) {
        block_z.push_back(0.25 * (hop_e[i] + hop_e[i + 1] + hop_e[i + 2] + hop_e[i + 3]));
    }
    return compute_bs1770_gated_lufs(block_z);
}

double measure_lufs_stereo(const float* left, const float* right, size_t count, int sample_rate) {
    if (!left || count == 0) return -70.0;
    if (!right) return measure_lufs_mono(left, count, sample_rate);

    const int sr = clamp_sr(sample_rate);
    KWeightFilter kw_l, kw_r;
    kw_l.configure(sr);
    kw_r.configure(sr);

    const size_t block_len = static_cast<size_t>(std::max(1, (sr * 4) / 10));
    const size_t hop_len   = static_cast<size_t>(std::max(1, sr / 10));

    if (count < block_len) {
        double sum_sq = 0.0;
        for (size_t i = 0; i < count; ++i) {
            double yl = kw_l.process(static_cast<double>(sanitize_sample(left[i])));
            double yr = kw_r.process(static_cast<double>(sanitize_sample(right[i])));
            sum_sq += yl * yl + yr * yr;
        }
        double z = sum_sq / static_cast<double>(count);
        if (z <= 1.0e-12) return -70.0;
        return -0.691 + 10.0 * std::log10(z);
    }

    std::vector<double> hop_e;
    hop_e.reserve(count / hop_len + 1);
    for (size_t pos = 0; pos + hop_len <= count; pos += hop_len) {
        double e = 0.0;
        for (size_t i = 0; i < hop_len; ++i) {
            double yl = kw_l.process(static_cast<double>(sanitize_sample(left[pos + i])));
            double yr = kw_r.process(static_cast<double>(sanitize_sample(right[pos + i])));
            e += yl * yl + yr * yr;
        }
        hop_e.push_back(e / static_cast<double>(hop_len));
    }
    if (hop_e.size() < 4) {
        double avg = 0.0;
        for (double v : hop_e) avg += v;
        avg /= static_cast<double>(std::max<size_t>(1, hop_e.size()));
        if (avg <= 1.0e-12) return -70.0;
        return -0.691 + 10.0 * std::log10(avg);
    }

    std::vector<double> block_z;
    block_z.reserve(hop_e.size() - 3);
    for (size_t i = 0; i + 4 <= hop_e.size(); ++i) {
        block_z.push_back(0.25 * (hop_e[i] + hop_e[i + 1] + hop_e[i + 2] + hop_e[i + 3]));
    }
    return compute_bs1770_gated_lufs(block_z);
}

void Lr4ThreeBand::configure(int sample_rate, double f_low, double f_high) noexcept {
    constexpr double kInvSqrt2 = 0.70710678118654752440;
    const double sr = static_cast<double>(clamp_sr(sample_rate));
    const double fl = clamp_d(f_low, 40.0, sr * 0.25);
    const double fh = clamp_d(std::max(f_high, fl * 1.5), 200.0, sr * 0.45);

    lp_low1.set_lowpass(sr, fl, kInvSqrt2);
    lp_low2.set_lowpass(sr, fl, kInvSqrt2);
    hp_low1.set_highpass(sr, fl, kInvSqrt2);
    hp_low2.set_highpass(sr, fl, kInvSqrt2);

    ap_low_align.set_allpass(sr, fh, kInvSqrt2);

    lp_high1.set_lowpass(sr, fh, kInvSqrt2);
    lp_high2.set_lowpass(sr, fh, kInvSqrt2);
    hp_high1.set_highpass(sr, fh, kInvSqrt2);
    hp_high2.set_highpass(sr, fh, kInvSqrt2);
}

void Lr4ThreeBand::reset() noexcept {
    lp_low1.reset(); lp_low2.reset();
    hp_low1.reset(); hp_low2.reset();
    ap_low_align.reset();
    lp_high1.reset(); lp_high2.reset();
    hp_high1.reset(); hp_high2.reset();
}

void DynamicsState::reset(int sample_rate) {
    const int sr = clamp_sr(sample_rate);
    initialized_ = false;
    xover_[0].reset();
    xover_[1].reset();
    band_env_db_[0] = -120.0;
    band_env_db_[1] = -120.0;
    band_env_db_[2] = -120.0;

    sc_env_lin_       = 0.0;
    sc_gain_lin_      = 1.0;
    sc_last_consumed_ = -1;

    try {
        ctrl_lufs_.reset(sr);
        out_lufs_.reset(sr);
    } catch (const std::bad_alloc&) {
        expected_next_sample = -1;
        ++alloc_failures_;
        log_error(L"AudioKit Dynamics: out of memory during reset");
        throw;
    }
    lufs_reset_gen_    = lufs_reset_generation();
    momentary_lufs_    = -70.0;
    short_term_lufs_   = -70.0;
    integrated_lufs_   = -70.0;
    true_peak_dbtp_    = -144.0;
    gain_reduction_db_ = 0.0;
    dynamic_range_lu_  = 0.0;
    lufs_gain_lin_     = 1.0;

    la_l_.fill(0.0f);
    la_r_.fill(0.0f);
    la_max_dq_.clear();
    la_seq_    = 0;
    la_wr_     = 0;
    la_len_    = std::clamp(static_cast<int>(std::lround(0.003 * sr)), 11, kMaxLookahead - 2);
    la_cur_d_  = static_cast<double>(la_len_);
    la_primed_ = false;
    post_hist_l_.fill(0.0f);
    post_hist_r_.fill(0.0f);
    tp_hist_l_.fill(0.0f);
    tp_hist_r_.fill(0.0f);
    lim_gain_   = 1.0;
    initialized_ = true;
}

bool DynamicsState::ensure_allocated(int sr, int n, bool stereo) noexcept {
    try {
        if (!initialized_ || !out_lufs_.is_initialized() || !ctrl_lufs_.is_initialized()) {
            reset(sr);
        }
        const size_t pad_sz = static_cast<size_t>(n) + 11u;
        if (tp_pad_l_.size() < pad_sz) tp_pad_l_.resize(pad_sz);
        if (tp_pk_l_.size()  < static_cast<size_t>(n)) tp_pk_l_.resize(static_cast<size_t>(n));
        if (stereo) {
            if (tp_pad_r_.size() < pad_sz) tp_pad_r_.resize(pad_sz);
            if (tp_pk_r_.size()  < static_cast<size_t>(n)) tp_pk_r_.resize(static_cast<size_t>(n));
        }
        return true;
    } catch (const std::bad_alloc&) {
        initialized_         = false;
        expected_next_sample = -1;
        ++alloc_failures_;
        log_error(L"AudioKit Dynamics: out of memory allocating buffers; bypassing block");
        return false;
    }
}

static inline double compute_soft_knee_gain_db(double in_db, double thresh_db, double ratio) noexcept {
    if (ratio <= 1.001) return 0.0;
    constexpr double kKnee = 3.0;
    const double over = in_db - thresh_db;
    if (over <= -kKnee * 0.5) {
        return 0.0;
    } else if (over >= kKnee * 0.5) {
        return over * (1.0 / ratio - 1.0);
    } else {
        const double x = over + kKnee * 0.5;
        return (1.0 / ratio - 1.0) * (x * x) / (2.0 * kKnee);
    }
}

void DynamicsState::process_block(float* l, float* r, int n, int sample_rate, const DynamicsParams& p,
                                  int64_t source_id, int64_t sample_index) {
    if (!is_audiokit_enabled() || !l || n <= 0) return;
    const int sr = clamp_sr(sample_rate);
    const double fs = static_cast<double>(sr);
    const bool stereo = (r != nullptr);

    // M10: perform ALL heap allocations before touching caller audio buffers (zero corruption on bad_alloc!)
    if (!ensure_allocated(sr, n, stereo)) {
        return;
    }

    // M19: synchronize LUFS/Peak reset generation with LiveBus / MeterDock / Lua bridge
    const uint64_t cur_gen = lufs_reset_generation();
    if (cur_gen != lufs_reset_gen_) {
        out_lufs_.reset_accumulators_keep_filters();
        momentary_lufs_   = -70.0;
        short_term_lufs_  = -70.0;
        integrated_lufs_  = -70.0;
        true_peak_dbtp_   = -144.0;
        dynamic_range_lu_ = 0.0;
        lufs_reset_gen_   = cur_gen;
    }

    simd_sanitize_input(l, n);
    if (stereo) simd_sanitize_input(r, n);

    xover_[0].configure(sr, p.xover_low_hz, p.xover_high_hz);
    if (stereo) xover_[1].configure(sr, p.xover_low_hz, p.xover_high_hz);
    ctrl_lufs_.configure_sr(sr);
    out_lufs_.configure_sr(sr);

    const BandCompParams bands[3] = { p.low, p.mid, p.high };
    double atk_c[3], rel_c[3], makeup_lin[3], thresh[3], ratio[3];
    bool any_mb_active = false;
    for (int b = 0; b < 3; ++b) {
        const double ams = clamp_d(bands[b].attack_ms, 0.5, 200.0);
        const double rms = clamp_d(bands[b].release_ms, 10.0, 1500.0);
        atk_c[b]      = std::exp(-1.0 / (ams * 0.001 * fs));
        rel_c[b]      = std::exp(-1.0 / (rms * 0.001 * fs));
        thresh[b]     = clamp_d(bands[b].thresh_db, -48.0, 0.0);
        ratio[b]      = clamp_d(bands[b].ratio, 1.0, 20.0);
        makeup_lin[b] = db_to_lin(clamp_d(bands[b].makeup_db, -12.0, 18.0));
        if (ratio[b] > 1.001 || std::fabs(bands[b].makeup_db) > 1.0e-3) {
            any_mb_active = true;
        }
    }

    // Sidechain ducking parameters (M07: interval-aware cross-track bus read with decay on missing sender)
    const double sc_atk_c     = std::exp(-1.0 / (clamp_d(p.sc_attack_ms, 1.0, 200.0) * 0.001 * fs));
    const double sc_rel_c     = std::exp(-1.0 / (clamp_d(p.sc_release_ms, 20.0, 1500.0) * 0.001 * fs));
    const double sc_thresh_db = clamp_d(p.sc_thresh_db, -48.0, 0.0);
    const double sc_depth_db  = clamp_d(p.sc_depth_db, 0.0, 36.0);
    const double sc_bus_key   = (p.sc_mode == SidechainMode::DuckFromBus)
                                    ? static_cast<double>(sidechain_bus_read_interval(
                                          p.sc_bus, sample_index, n, sc_last_consumed_))
                                    : 0.0;

    // Publish sidechain RMS key if configured as SendToBus
    if (p.sc_mode == SidechainMode::SendToBus) {
        double sq = simd_sum_squares(l, n);
        if (stereo) sq = 0.5 * (sq + simd_sum_squares(r, n));
        const double blk_rms = std::sqrt(sq / static_cast<double>(n));
        sc_env_lin_ = (blk_rms > sc_env_lin_) ? (0.35 * sc_env_lin_ + 0.65 * blk_rms)
                                              : (0.85 * sc_env_lin_ + 0.15 * blk_rms);
        sidechain_bus_publish(p.sc_bus, static_cast<float>(sc_env_lin_), source_id, sample_index, n);
    }

    const double lufs_slew_c = std::exp(-1.0 / (0.400 * fs));
    const double lufs_target = clamp_d(p.lufs_target, -30.0, -6.0);
    double max_gr_db = 0.0;

    // Stage 1: Multiband Compression + Sidechain Ducking + Pre-Norm LUFS Control Gain
    for (int i = 0; i < n; ++i) {
        double xl = static_cast<double>(l[i]);
        double xr = stereo ? static_cast<double>(r[i]) : xl;

        if (any_mb_active) {
            double bl[3], br[3];
            xover_[0].split(xl, bl[0], bl[1], bl[2]);
            if (stereo) {
                xover_[1].split(xr, br[0], br[1], br[2]);
            } else {
                br[0] = bl[0]; br[1] = bl[1]; br[2] = bl[2];
            }

            double sum_l = 0.0, sum_r = 0.0;
            for (int b = 0; b < 3; ++b) {
                double det = std::max(std::fabs(bl[b]), std::fabs(br[b]));
                double det_db = lin_to_db(det);
                double env = band_env_db_[b];
                env = (det_db > env) ? (atk_c[b] * env + (1.0 - atk_c[b]) * det_db)
                                     : (rel_c[b] * env + (1.0 - rel_c[b]) * det_db);
                band_env_db_[b] = std::max(env, -144.0);
                double gr_db = compute_soft_knee_gain_db(band_env_db_[b], thresh[b], ratio[b]);
                if (-gr_db > max_gr_db) max_gr_db = -gr_db;
                double g = db_to_lin(gr_db) * makeup_lin[b];
                sum_l += bl[b] * g;
                sum_r += br[b] * g;
            }
            xl = sum_l;
            xr = sum_r;
        }

        // Sidechain Ducking (Cross-Track Bus or Internal RMS)
        if (p.sc_mode == SidechainMode::DuckFromBus || p.sc_mode == SidechainMode::InternalDuck) {
            const double key_in = (p.sc_mode == SidechainMode::DuckFromBus)
                                      ? sc_bus_key
                                      : std::sqrt(0.5 * (xl * xl + xr * xr));
            sc_env_lin_ = (key_in > sc_env_lin_)
                              ? (sc_atk_c * sc_env_lin_ + (1.0 - sc_atk_c) * key_in)
                              : (sc_rel_c * sc_env_lin_ + (1.0 - sc_rel_c) * key_in);
            const double key_db = lin_to_db(sc_env_lin_);
            double duck_db = 0.0;
            if (key_db > sc_thresh_db && sc_depth_db > 1.0e-3) {
                const double over = clamp_d((key_db - sc_thresh_db) / 12.0, 0.0, 1.0);
                duck_db = -sc_depth_db * over;
            }
            const double tgt_g = db_to_lin(duck_db);
            sc_gain_lin_ = (tgt_g < sc_gain_lin_)
                               ? (sc_atk_c * sc_gain_lin_ + (1.0 - sc_atk_c) * tgt_g)
                               : (sc_rel_c * sc_gain_lin_ + (1.0 - sc_rel_c) * tgt_g);
            const double cur_sc_gr = -lin_to_db(sc_gain_lin_);
            if (cur_sc_gr > max_gr_db) max_gr_db = cur_sc_gr;
            xl *= sc_gain_lin_;
            xr *= sc_gain_lin_;
        }

        // Control-path LUFS normalizer (uses dedicated pre-norm meter so output meter measures true post-norm/post-limiter PCM!)
        if (p.lufs_enable) {
            ctrl_lufs_.process_sample(xl, xr, stereo);
            const double ref_lufs = (ctrl_lufs_.hops_filled() >= 4)
                                        ? ctrl_lufs_.short_term_lufs()
                                        : ctrl_lufs_.integrated_lufs();
            double desired_gain = 1.0;
            if (ref_lufs > -60.0) {
                const double delta_db = clamp_d(lufs_target - ref_lufs, -18.0, 18.0);
                desired_gain = db_to_lin(delta_db);
            }
            lufs_gain_lin_ = lufs_slew_c * lufs_gain_lin_ + (1.0 - lufs_slew_c) * desired_gain;
            xl *= lufs_gain_lin_;
            xr *= lufs_gain_lin_;
        } else {
            lufs_gain_lin_ = 1.0;
        }

        l[i] = static_cast<float>(xl);
        if (stereo) r[i] = static_cast<float>(xr);
    }

    // Stage 2: AVX2 48-Tap 4x Oversampled ITU-R BS.1770-4 True-Peak Detection + O(1) Monotonic Deque Limiter
    std::memcpy(tp_pad_l_.data(), tp_hist_l_.data(), 11u * sizeof(float));
    std::memcpy(tp_pad_l_.data() + 11u, l, static_cast<size_t>(n) * sizeof(float));
    std::memcpy(tp_hist_l_.data(), tp_pad_l_.data() + n, 11u * sizeof(float));

    const auto& tbl = get_bs1770_true_peak_table();
    simd_true_peak_4x_fir12_block(tp_pad_l_.data(), n, tbl.phase1, tbl.phase2, tbl.phase3, tp_pk_l_.data());

    if (stereo) {
        std::memcpy(tp_pad_r_.data(), tp_hist_r_.data(), 11u * sizeof(float));
        std::memcpy(tp_pad_r_.data() + 11u, r, static_cast<size_t>(n) * sizeof(float));
        std::memcpy(tp_hist_r_.data(), tp_pad_r_.data() + n, 11u * sizeof(float));
        simd_true_peak_4x_fir12_block(tp_pad_r_.data(), n, tbl.phase1, tbl.phase2, tbl.phase3, tp_pk_r_.data());
    }

    // A 12-tap interpolator sees a sample in eleven subsequent windows.
    // Keep that minimum causal delay even at nominal zero lookahead.
    const int desired_la = !p.limiter_enable ? 0 : std::clamp(
        static_cast<int>(std::lround(clamp_d(p.lookahead_ms, 0.0, 10.0) * 0.001 * fs)),
        11, kMaxLookahead - 2);
    if (p.limiter_enable && !la_primed_) {
        la_cur_d_  = static_cast<double>(desired_la);
        la_len_    = desired_la;
        la_primed_ = true;
    } else if (!p.limiter_enable) {
        la_len_    = 0;
        la_primed_ = false;
    }

    const double ceiling_lin = db_to_lin(clamp_d(p.ceiling_db, -6.0, 0.0));
    const double lim_rel_c   = std::exp(-1.0 / (0.060 * fs));
    const float  c_f         = static_cast<float>(ceiling_lin);
    constexpr double kMaxDelaySlew = 0.05; // Strictly monotonic read pointer (0.95..1.05x): zero holes, zero dup/missed transients (M11)

    for (int i = 0; i < n; ++i) {
        float out_l = l[i];
        float out_r = stereo ? r[i] : out_l;
        const float cur_tp = stereo ? std::max(tp_pk_l_[static_cast<size_t>(i)], tp_pk_r_[static_cast<size_t>(i)])
                                    : tp_pk_l_[static_cast<size_t>(i)];

        // Always keep continuous ring buffer fed (NEVER zeroed on lookahead change — M11)
        la_l_[static_cast<size_t>(la_wr_)] = out_l;
        la_r_[static_cast<size_t>(la_wr_)] = out_r;
        ++la_seq_;

        if (p.limiter_enable) {
            // Smoothly slew lookahead delay without clearing ring buffer or monotonic deque
            const double diff = static_cast<double>(desired_la) - la_cur_d_;
            if (std::fabs(diff) <= kMaxDelaySlew) {
                la_cur_d_ = static_cast<double>(desired_la);
            } else {
                la_cur_d_ += (diff > 0.0) ? kMaxDelaySlew : -kMaxDelaySlew;
            }

            const int   d0   = std::clamp(static_cast<int>(std::floor(la_cur_d_)), 0, kMaxLookahead - 2);
            const float frac = static_cast<float>(la_cur_d_ - static_cast<double>(d0));
            const int   rd0  = (la_wr_ - d0) & kLaMask;
            float delayed_l  = la_l_[static_cast<size_t>(rd0)];
            float delayed_r  = la_r_[static_cast<size_t>(rd0)];
            if (frac > 1.0e-6f) {
                const int rd1 = (la_wr_ - (d0 + 1)) & kLaMask;
                delayed_l += frac * (la_l_[static_cast<size_t>(rd1)] - delayed_l);
                delayed_r += frac * (la_r_[static_cast<size_t>(rd1)] - delayed_r);
            }

            // Monotonic non-decreasing lower bound on valid lookahead sequence
            const uint64_t back_span     = static_cast<uint64_t>(d0 + 1);
            const uint64_t min_valid_seq = (la_seq_ > back_span) ? (la_seq_ - back_span) : 1u;
            const float    window_pk     = la_max_dq_.push_and_max_since(la_seq_, cur_tp, min_valid_seq);

            const float inst_pk = std::max(std::fabs(delayed_l), std::fabs(delayed_r));
            const float eff_pk  = std::max(window_pk, inst_pk);

            const double target_gain = (eff_pk > c_f && eff_pk > 1.0e-12f)
                                           ? (ceiling_lin / static_cast<double>(eff_pk))
                                           : 1.0;

            lim_gain_ = std::min(target_gain, lim_rel_c * lim_gain_ + (1.0 - lim_rel_c) * target_gain);
            const double final_g = lim_gain_;
            const double cur_gr  = -lin_to_db(final_g);
            if (cur_gr > max_gr_db) max_gr_db = cur_gr;

            out_l = std::clamp(static_cast<float>(static_cast<double>(delayed_l) * final_g), -c_f, c_f);
            out_r = std::clamp(static_cast<float>(static_cast<double>(delayed_r) * final_g), -c_f, c_f);
        }

        la_wr_ = (la_wr_ + 1) & kLaMask;

        const float final_l = sanitize_output_sample(out_l);
        const float final_r = stereo ? sanitize_output_sample(out_r) : final_l;
        l[i] = final_l;
        if (stereo) r[i] = final_r;

        // M06: Meter final post-normalization & post-limiter output PCM via BS.1770-4
        out_lufs_.process_sample(static_cast<double>(final_l), static_cast<double>(final_r), stereo);
    }

    if (p.limiter_enable) {
        la_len_ = static_cast<int>(std::lround(la_cur_d_));
    }

    momentary_lufs_   = out_lufs_.momentary_lufs();
    short_term_lufs_  = out_lufs_.short_term_lufs();
    integrated_lufs_  = out_lufs_.integrated_lufs();
    dynamic_range_lu_ = out_lufs_.dynamic_range_lu();

    // Meter the actual delayed output with independent FIR history, including
    // block boundaries. Never clamp telemetry to the requested ceiling.
    auto measure_output = [&](const float* samples, auto& hist) {
        auto* buf = tp_pad_l_.data();
        std::memcpy(buf, hist.data(), 11 * sizeof(float));
        std::memcpy(buf + 11, samples, static_cast<size_t>(n) * sizeof(float));
        std::memcpy(hist.data(), buf + n, 11 * sizeof(float));
        simd_true_peak_4x_fir12_block(buf, n, tbl.phase1, tbl.phase2, tbl.phase3, tp_pk_l_.data());
        return *std::max_element(tp_pk_l_.begin(), tp_pk_l_.begin() + n);
    };
    float block_max_tp = measure_output(l, post_hist_l_);
    if (stereo) block_max_tp = std::max(block_max_tp, measure_output(r, post_hist_r_));
    true_peak_dbtp_    = lin_to_db(static_cast<double>(block_max_tp));
    gain_reduction_db_ = clamp_d(max_gr_db, 0.0, 48.0);
}

}
