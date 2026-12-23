#pragma once

#include "common_compkit.hpp"

namespace scomp {

// Exact Casiez, Roussel, Vogel (CHI 2012) One-Euro Low-Pass Adaptive Filter
// Suppresses high-frequency camera jitter with minimal lag during intentional camera pans!
class OneEuroChannel {
public:
    void reset(double initial = 0.0) noexcept {
        m_initialized = false;
        m_x_prev      = initial;
        m_dx_prev     = 0.0;
    }

    double filter(double x, double dt, double min_cutoff, double beta, double d_cutoff = 1.0) noexcept {
        if (!std::isfinite(x)) return m_x_prev;
        if (!m_initialized) {
            m_initialized = true;
            m_x_prev      = x;
            m_dx_prev     = 0.0;
            return x;
        }
        const double safe_dt = std::clamp(dt, 1e-4, 1.0);
        const double raw_dx  = (x - m_x_prev) / safe_dt;
        const double a_d     = compute_alpha(d_cutoff, safe_dt);
        const double dx_hat  = a_d * raw_dx + (1.0 - a_d) * m_dx_prev;

        const double cutoff  = (std::max)(min_cutoff, 0.01) + (std::max)(beta, 0.0) * std::abs(dx_hat);
        const double a_x     = compute_alpha(cutoff, safe_dt);
        const double x_hat   = a_x * x + (1.0 - a_x) * m_x_prev;

        m_x_prev  = x_hat;
        m_dx_prev = dx_hat;
        return x_hat;
    }

private:
    static double compute_alpha(double cutoff, double dt) noexcept {
        constexpr double kTwoPi = 6.28318530717958647692;
        const double tau = 1.0 / (kTwoPi * (std::max)(cutoff, 1e-4));
        return 1.0 / (1.0 + tau / dt);
    }

    bool   m_initialized = false;
    double m_x_prev      = 0.0;
    double m_dx_prev     = 0.0;
};

struct SimilarityDelta {
    double tx    = 0.0;
    double ty    = 0.0;
    double scale = 0.0;
    double rot   = 0.0;
    int    valid_pixels = 0;
    double mean_luma    = 0.0;
};

inline uint32_t compute_flow_reduce_stride(uint32_t width, uint32_t height) noexcept {
    uint32_t stride = 2u;
    while (stride < 64u) {
        const uint64_t sw = (static_cast<uint64_t>(width)  + stride - 1ULL) / stride;
        const uint64_t sh = (static_cast<uint64_t>(height) + stride - 1ULL) / stride;
        if (sw * sh <= 524288ULL) break;
        stride <<= 1u;
    }
    return stride;
}

inline SimilarityDelta solve_similarity_wls(const int32_t raw[10], uint32_t width, uint32_t height,
                                            bool solve_rot, bool solve_scale,
                                            uint32_t reduce_stride = 0u) noexcept {
    SimilarityDelta out{};
    constexpr double kScale    = 4.0;
    constexpr double kLumScale = 64.0;

    const double W   = static_cast<double>(raw[0]) / kScale;
    const double Su  = static_cast<double>(raw[1]) / kScale;
    const double Sv  = static_cast<double>(raw[2]) / kScale;
    const double Sr2 = static_cast<double>(raw[3]) / kScale;
    const double Svx = static_cast<double>(raw[4]) / kScale;
    const double Svy = static_cast<double>(raw[5]) / kScale;
    const double Ssc = static_cast<double>(raw[6]) / kScale;
    const double Srt = static_cast<double>(raw[7]) / kScale;
    const int    cnt = raw[8];

    const uint32_t stride = (reduce_stride >= 2u) ? reduce_stride : compute_flow_reduce_stride(width, height);
    const uint64_t sub_px =
        ((static_cast<uint64_t>(width)  + stride - 1ULL) / stride) *
        ((static_cast<uint64_t>(height) + stride - 1ULL) / stride);
    out.valid_pixels = cnt;
    out.mean_luma    = (sub_px > 0ULL) ? (static_cast<double>(raw[9]) / (kLumScale * static_cast<double>(sub_px))) : 0.0;

    if (cnt < 16 || W < 4.0) {
        return out;
    }

    if (!solve_rot && !solve_scale) {
        out.tx = std::clamp(Svx / W, -128.0, 128.0);
        out.ty = std::clamp(Svy / W, -128.0, 128.0);
        return out;
    }

    const double reg_t = 1e-3;
    const double reg_r = solve_rot   ? 1.0 : 1e9;
    const double reg_s = solve_scale ? 1.0 : 1e9;

    double A[4][5] = {
        { W + reg_t,  0.0,       Su,          -Sv,           Svx },
        { 0.0,        W + reg_t, Sv,           Su,           Svy },
        { Su,         Sv,        Sr2 + reg_s,  0.0,          Ssc },
        { -Sv,        Su,        0.0,          Sr2 + reg_r,  Srt }
    };

    for (int col = 0; col < 4; ++col) {
        int piv = col;
        double best = std::abs(A[col][col]);
        for (int r = col + 1; r < 4; ++r) {
            if (std::abs(A[r][col]) > best) {
                best = std::abs(A[r][col]);
                piv  = r;
            }
        }
        if (best < 1e-10) {
            out.tx = std::clamp(Svx / W, -128.0, 128.0);
            out.ty = std::clamp(Svy / W, -128.0, 128.0);
            return out;
        }
        if (piv != col) {
            for (int c = col; c < 5; ++c) {
                std::swap(A[col][c], A[piv][c]);
            }
        }
        const double inv_p = 1.0 / A[col][col];
        for (int c = col; c < 5; ++c) {
            A[col][c] *= inv_p;
        }
        for (int r = 0; r < 4; ++r) {
            if (r == col) continue;
            const double f = A[r][col];
            for (int c = col; c < 5; ++c) {
                A[r][c] -= f * A[col][c];
            }
        }
    }

    const double rad = (std::max)(0.5 * static_cast<double>((std::max)(width, height)), 1.0);
    out.tx    = std::isfinite(A[0][4]) ? std::clamp(A[0][4], -128.0, 128.0) : 0.0;
    out.ty    = std::isfinite(A[1][4]) ? std::clamp(A[1][4], -128.0, 128.0) : 0.0;
    out.scale = (solve_scale && std::isfinite(A[2][4])) ? std::clamp(A[2][4] / rad, -0.15, 0.15) : 0.0;
    out.rot   = (solve_rot   && std::isfinite(A[3][4])) ? std::clamp(A[3][4] / rad, -0.25, 0.25) : 0.0;
    return out;
}

struct StabilizerTrajectory {
    double cum_x     = 0.0;
    double cum_y     = 0.0;
    double cum_rot   = 0.0;
    double cum_log_s = 0.0;

    OneEuroChannel euro_x;
    OneEuroChannel euro_y;
    OneEuroChannel euro_rot;
    OneEuroChannel euro_scale;

    double last_corr_x     = 0.0;
    double last_corr_y     = 0.0;
    double last_corr_rot   = 0.0;
    double last_corr_scale = 1.0;

    void reset() noexcept {
        cum_x = cum_y = cum_rot = cum_log_s = 0.0;
        euro_x.reset(0.0);
        euro_y.reset(0.0);
        euro_rot.reset(0.0);
        euro_scale.reset(0.0);
        last_corr_x = last_corr_y = last_corr_rot = 0.0;
        last_corr_scale = 1.0;
    }

    void update(const SimilarityDelta& d, double dt, double min_cutoff, double beta,
                double strength, double max_shift_px, double max_rot_rad) noexcept {
        cum_x     += d.tx;
        cum_y     += d.ty;
        cum_rot   += d.rot;
        cum_log_s += std::log(std::clamp(1.0 + d.scale, 0.85, 1.15));

        const double sm_x = euro_x.filter(cum_x, dt, min_cutoff, beta);
        const double sm_y = euro_y.filter(cum_y, dt, min_cutoff, beta);
        const double sm_r = euro_rot.filter(cum_rot, dt, min_cutoff, beta);
        const double sm_s = euro_scale.filter(cum_log_s, dt, min_cutoff, beta);

        const double s = std::clamp(strength, 0.0, 1.0);
        last_corr_x     = std::clamp((sm_x - cum_x) * s, -max_shift_px, max_shift_px);
        last_corr_y     = std::clamp((sm_y - cum_y) * s, -max_shift_px, max_shift_px);
        last_corr_rot   = std::clamp((sm_r - cum_rot) * s, -max_rot_rad, max_rot_rad);
        last_corr_scale = std::exp(std::clamp((sm_s - cum_log_s) * s, -0.25, 0.25));
    }
};

}
