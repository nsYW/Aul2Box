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

    // Smoothly pull internal filter state toward target during tracking-loss recovery
    // so resuming tracking on the next sharp frame has zero step discontinuity.
    void pull_toward(double target, double keep) noexcept {
        if (!m_initialized || !std::isfinite(target)) return;
        const double k = std::clamp(keep, 0.0, 1.0);
        m_x_prev  = target + (m_x_prev - target) * k;
        m_dx_prev *= k;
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

struct Affine6DofDelta {
    double tx     = 0.0;
    double ty     = 0.0;
    double a0     = 0.0; // dvx / du (normalized pixel units)
    double a1     = 0.0; // dvx / dv
    double b0     = 0.0; // dvy / du
    double b1     = 0.0; // dvy / dv
    double rot    = 0.0; // decomposed rotation (rad)
    double log_sx = 0.0; // decomposed log scale X
    double log_sy = 0.0; // decomposed log scale Y
    double shear  = 0.0; // decomposed shear/skew
    int    valid_pixels = 0;
    double total_weight = 0.0;
    bool   valid_motion = false;
    double mean_luma    = 0.0;
};

inline uint32_t compute_flow_reduce_stride(uint32_t width, uint32_t height) noexcept {
    uint32_t stride = 2u;
    while (stride < 64u) {
        const uint64_t sw = (static_cast<uint64_t>(width)  + stride - 1ULL) / stride;
        const uint64_t sh = (static_cast<uint64_t>(height) + stride - 1ULL) / stride;
        if (sw * sh <= 131072ULL) break;
        stride <<= 1u;
    }
    return stride;
}

inline double compute_flow_reduce_rhs_scale(uint32_t width, uint32_t height, uint32_t stride, double max_disp) noexcept {
    const uint32_t s_eff = (stride >= 2u) ? stride : compute_flow_reduce_stride(width, height);
    const uint64_t sw = (static_cast<uint64_t>(width)  + s_eff - 1ULL) / s_eff;
    const uint64_t sh = (static_cast<uint64_t>(height) + s_eff - 1ULL) / s_eff;
    const double max_sum = static_cast<double>(sw * sh) * std::clamp(max_disp, 64.0, 512.0);
    // Keep global int32 InterlockedAdd worst-case magnitude <= 0.5 * INT32_MAX (1,073,741,824).
    constexpr double kSafeLimit = 1073741824.0;
    if (max_sum <= 1.0) return 256.0;
    const double ratio = kSafeLimit / max_sum;
    if (ratio >= 256.0) return 256.0;
    if (ratio >= 128.0) return 128.0;
    if (ratio >= 64.0)  return 64.0;
    if (ratio >= 32.0)  return 32.0;
    if (ratio >= 16.0)  return 16.0;
    if (ratio >= 8.0)   return 8.0;
    if (ratio >= 4.0)   return 4.0;
    if (ratio >= 2.0)   return 2.0;
    return 1.0;
}

inline bool solve_linear_system_3x3(double G[3][3], const double b[3], double x[3]) noexcept {
    double A[3][4] = {
        { G[0][0], G[0][1], G[0][2], b[0] },
        { G[1][0], G[1][1], G[1][2], b[1] },
        { G[2][0], G[2][1], G[2][2], b[2] }
    };
    for (int col = 0; col < 3; ++col) {
        int piv = col;
        double best = std::abs(A[col][col]);
        for (int r = col + 1; r < 3; ++r) {
            if (std::abs(A[r][col]) > best) {
                best = std::abs(A[r][col]);
                piv  = r;
            }
        }
        if (best < 1e-10) return false;
        if (piv != col) {
            for (int c = col; c < 4; ++c) std::swap(A[col][c], A[piv][c]);
        }
        const double inv_p = 1.0 / A[col][col];
        for (int c = col; c < 4; ++c) A[col][c] *= inv_p;
        for (int r = 0; r < 3; ++r) {
            if (r == col) continue;
            const double f = A[r][col];
            for (int c = col; c < 4; ++c) A[r][c] -= f * A[col][c];
        }
    }
    x[0] = A[0][3];
    x[1] = A[1][3];
    x[2] = A[2][3];
    return std::isfinite(x[0]) && std::isfinite(x[1]) && std::isfinite(x[2]);
}

inline Affine6DofDelta decompose_affine(Affine6DofDelta out, double rad,
                                      bool solve_rot, bool solve_scale, bool solve_shear) noexcept {
    // QR decomposition of 2x2 Jacobian J = [[1 + a0/R, a1/R], [b0/R, 1 + b1/R]] = R(theta) * [[sx, sx*shear], [0, sy]]
    const double m00 = 1.0 + out.a0 / rad;
    const double m01 =       out.a1 / rad;
    const double m10 =       out.b0 / rad;
    const double m11 = 1.0 + out.b1 / rad;

    const double theta = std::atan2(m10, m00);
    const double c = std::cos(theta);
    const double s = std::sin(theta);

    // R(-theta) * M
    const double r00 =  c * m00 + s * m10;
    const double r01 =  c * m01 + s * m11;
    const double r11 = -s * m01 + c * m11;

    const double sc_x = std::clamp(r00, 0.85, 1.15);
    const double sc_y = std::clamp(r11, 0.85, 1.15);
    const double sh   = std::clamp(r01 / (std::max)(sc_x, 0.25), -0.15, 0.15);

    out.rot = solve_rot ? std::clamp(theta, -0.25, 0.25) : 0.0;
    if (solve_scale) {
        if (solve_shear) {
            out.log_sx = std::log(sc_x);
            out.log_sy = std::log(sc_y);
        } else {
            const double iso = std::log(std::clamp(0.5 * (sc_x + sc_y), 0.85, 1.15));
            out.log_sx = iso;
            out.log_sy = iso;
        }
    }
    out.shear = solve_shear ? sh : 0.0;
    return out;
}

// Solves 6-DOF affine motion (tx, ty, rot, scale_x, scale_y, shear) from 14 int32 GPU reduction sums
inline Affine6DofDelta solve_affine_6dof_wls(
    const int32_t raw[14], uint32_t width, uint32_t height,
    bool solve_rot, bool solve_scale, bool solve_shear,
    uint32_t reduce_stride = 0u, double rhs_scale = 16.0) noexcept {

    Affine6DofDelta out{};
    constexpr double kGramScale = 1024.0;
    const double     kRhsScale  = std::clamp(rhs_scale, 1.0, 256.0);
    constexpr double kLumScale  = 64.0;

    const double W    = static_cast<double>(raw[0])  / kGramScale;
    const double Su   = static_cast<double>(raw[1])  / kGramScale;
    const double Sv   = static_cast<double>(raw[2])  / kGramScale;
    const double Suu  = static_cast<double>(raw[3])  / kGramScale;
    const double Suv  = static_cast<double>(raw[4])  / kGramScale;
    const double Svv  = static_cast<double>(raw[5])  / kGramScale;
    const double Svx  = static_cast<double>(raw[6])  / kRhsScale;
    const double Suvx = static_cast<double>(raw[7])  / kRhsScale;
    const double Svvx = static_cast<double>(raw[8])  / kRhsScale;
    const double Svy  = static_cast<double>(raw[9])  / kRhsScale;
    const double Suvy = static_cast<double>(raw[10]) / kRhsScale;
    const double Svvy = static_cast<double>(raw[11]) / kRhsScale;
    const int    cnt  = raw[12];

    const uint32_t stride = (reduce_stride >= 2u) ? reduce_stride : compute_flow_reduce_stride(width, height);
    const uint64_t sub_px =
        ((static_cast<uint64_t>(width)  + stride - 1ULL) / stride) *
        ((static_cast<uint64_t>(height) + stride - 1ULL) / stride);
    out.total_weight = W;
    out.mean_luma    = (sub_px > 0ULL) ? (static_cast<double>(raw[13]) / (kLumScale * static_cast<double>(sub_px))) : 0.0;

    if (cnt < 16 || W <= 1e-4) {
        out.valid_pixels = 0;
        out.valid_motion = false;
        return out;
    }

    out.valid_pixels = cnt;
    out.valid_motion = true;

    const double max_tx = (std::max)(32.0, 0.35 * static_cast<double>(width));
    const double max_ty = (std::max)(32.0, 0.35 * static_cast<double>(height));

    if (!solve_rot && !solve_scale && !solve_shear) {
        out.tx = std::clamp(Svx / W, -max_tx, max_tx);
        out.ty = std::clamp(Svy / W, -max_ty, max_ty);
        return out;
    }

    const double reg_t = 1e-3;
    const double reg_l = (solve_rot || solve_scale || solve_shear) ? 1.5 : 1e9;
    double G[3][3] = {
        { W + reg_t, Su,           Sv          },
        { Su,        Suu + reg_l,  Suv         },
        { Sv,        Suv,          Svv + reg_l }
    };
    const double bx[3] = { Svx, Suvx, Svvx };
    const double by[3] = { Svy, Suvy, Svvy };
    double sx_sol[3] = {}, sy_sol[3] = {};

    if (!solve_linear_system_3x3(G, bx, sx_sol) || !solve_linear_system_3x3(G, by, sy_sol)) {
        out.tx = std::clamp(Svx / W, -max_tx, max_tx);
        out.ty = std::clamp(Svy / W, -max_ty, max_ty);
        return out;
    }

    const double rad = (std::max)(0.5 * static_cast<double>((std::max)(width, height)), 1.0);
    out.tx = std::clamp(sx_sol[0], -max_tx, max_tx);
    out.ty = std::clamp(sy_sol[0], -max_ty, max_ty);
    out.a0 = std::clamp(sx_sol[1], -0.25 * rad, 0.25 * rad);
    out.a1 = std::clamp(sx_sol[2], -0.25 * rad, 0.25 * rad);
    out.b0 = std::clamp(sy_sol[1], -0.25 * rad, 0.25 * rad);
    out.b1 = std::clamp(sy_sol[2], -0.25 * rad, 0.25 * rad);

    return decompose_affine(out, rad, solve_rot, solve_scale, solve_shear);
}

struct StabilizerTrajectory {
    // Alpha-beta tracking on cumulative position follows a constant pan
    // without a steady lag. Place both observer poles at exp(-omega * dt).
    struct Path {
        double pos=0., speed=0.;
        double track(double sample,double dt) noexcept {
            const double pole=std::exp(-6.283185307179586*1.15*dt);
            pos+=speed*dt;
            const double innovation=sample-pos;
            pos+=(1.-pole*pole)*innovation;
            speed+=(1.-pole)*(1.-pole)*innovation/dt;
            return pos;
        }
    };
    Path paths[6]{};
    double cum_x      = 0.0;
    double cum_y      = 0.0;
    double cum_rot    = 0.0;
    double cum_log_sx = 0.0;
    double cum_log_sy = 0.0;
    double cum_shear  = 0.0;

    OneEuroChannel euro_x;
    OneEuroChannel euro_y;
    OneEuroChannel euro_rot;
    OneEuroChannel euro_sx;
    OneEuroChannel euro_sy;
    OneEuroChannel euro_shear;

    // Raw unscaled correction estimates (strength applied dynamically on draw/warp assembly)
    double raw_corr_x      = 0.0;
    double raw_corr_y      = 0.0;
    double raw_corr_rot    = 0.0;
    double raw_corr_log_sx = 0.0;
    double raw_corr_log_sy = 0.0;
    double raw_corr_shear  = 0.0;
    double max_shift_x     = 640.0;
    double max_shift_y     = 360.0;
    double max_rot         = 0.25;

    double last_corr_x     = 0.0;
    double last_corr_y     = 0.0;
    double last_corr_rot   = 0.0;
    double last_corr_sx    = 1.0;
    double last_corr_sy    = 1.0;
    double last_corr_shear = 0.0;

    Affine6DofDelta last_delta{};
    bool            has_delta      = false;
    double          last_mean_luma = -1.0;

    void reset() noexcept {
        cum_x = cum_y = cum_rot = cum_log_sx = cum_log_sy = cum_shear = 0.0;
        for(auto& path:paths) path={};
        euro_x.reset(0.0);
        euro_y.reset(0.0);
        euro_rot.reset(0.0);
        euro_sx.reset(0.0);
        euro_sy.reset(0.0);
        euro_shear.reset(0.0);
        raw_corr_x = raw_corr_y = raw_corr_rot = raw_corr_log_sx = raw_corr_log_sy = raw_corr_shear = 0.0;
        last_corr_x = last_corr_y = last_corr_rot = last_corr_shear = 0.0;
        last_corr_sx = last_corr_sy = 1.0;
        last_delta = Affine6DofDelta{};
        has_delta  = false;
        last_mean_luma = -1.0;
    }

    void apply_strength(double strength) noexcept {
        const double s = std::clamp(strength, 0.0, 1.0);
        last_corr_x     = std::clamp(raw_corr_x * s, -max_shift_x, max_shift_x);
        last_corr_y     = std::clamp(raw_corr_y * s, -max_shift_y, max_shift_y);
        last_corr_rot   = std::clamp(raw_corr_rot * s, -max_rot, max_rot);
        last_corr_sx    = std::exp(std::clamp(raw_corr_log_sx * s, -0.25, 0.25));
        last_corr_sy    = std::exp(std::clamp(raw_corr_log_sy * s, -0.25, 0.25));
        last_corr_shear = std::clamp(raw_corr_shear * s, -0.18, 0.18);
    }

    // Smooth exponential decay toward identity on transient whip-pan blur / occlusion
    // so corrections release cleanly without a 1-frame snap and resume glitch-free.
    void decay_toward_identity(double dt, double tau = 0.18) noexcept {
        const double safe_dt = std::clamp(dt, 1e-4, 1.0);
        const double keep    = std::exp(-safe_dt / (std::max)(tau, 1e-3));

        raw_corr_x      *= keep;
        raw_corr_y      *= keep;
        raw_corr_rot    *= keep;
        raw_corr_log_sx *= keep;
        raw_corr_log_sy *= keep;
        raw_corr_shear  *= keep;

        last_corr_x     *= keep;
        last_corr_y     *= keep;
        last_corr_rot   *= keep;
        last_corr_shear *= keep;
        last_corr_sx     = std::exp(std::log((std::max)(last_corr_sx, 0.25)) * keep);
        last_corr_sy     = std::exp(std::log((std::max)(last_corr_sy, 0.25)) * keep);

        const double cums[6] = { cum_x, cum_y, cum_rot, cum_log_sx, cum_log_sy, cum_shear };
        for (int i = 0; i < 6; ++i) {
            paths[i].pos   = cums[i] + (paths[i].pos - cums[i]) * keep;
            paths[i].speed *= keep;
        }
        euro_x.pull_toward(cum_x, keep);
        euro_y.pull_toward(cum_y, keep);
        euro_rot.pull_toward(cum_rot, keep);
        euro_sx.pull_toward(cum_log_sx, keep);
        euro_sy.pull_toward(cum_log_sy, keep);
        euro_shear.pull_toward(cum_shear, keep);

        last_delta.tx *= keep;
        last_delta.ty *= keep;
        last_delta.a0 *= keep;
        last_delta.a1 *= keep;
        last_delta.b0 *= keep;
        last_delta.b1 *= keep;
        last_delta.rot *= keep;
        last_delta.log_sx *= keep;
        last_delta.log_sy *= keep;
        last_delta.shear *= keep;
    }

    void update(const Affine6DofDelta& d, double dt, double min_cutoff, double beta,
                double strength, double max_shift_x_px, double max_rot_rad, bool automatic=false,
                double max_shift_y_px = -1.0) noexcept {
        last_delta  = d;
        has_delta   = true;
        if (d.mean_luma > 0.0) last_mean_luma = d.mean_luma;

        cum_x      += d.tx;
        cum_y      += d.ty;
        cum_rot    += d.rot;
        cum_log_sx += d.log_sx;
        cum_log_sy += d.log_sy;
        cum_shear  += d.shear;

        auto smooth=[&](int i,OneEuroChannel& euro,double v){
            return automatic ? paths[i].track(v,dt) : euro.filter(v,dt,min_cutoff,beta);
        };
        const double sm_x  = smooth(0,euro_x,cum_x);
        const double sm_y  = smooth(1,euro_y,cum_y);
        const double sm_r  = smooth(2,euro_rot,cum_rot);
        const double sm_sx = smooth(3,euro_sx,cum_log_sx);
        const double sm_sy = smooth(4,euro_sy,cum_log_sy);
        const double sm_sh = smooth(5,euro_shear,cum_shear);

        max_shift_x = (std::max)(max_shift_x_px, 1.0);
        max_shift_y = (max_shift_y_px > 0.0) ? max_shift_y_px : max_shift_x;
        max_rot     = (std::max)(max_rot_rad, 0.01);

        raw_corr_x      = std::clamp(sm_x - cum_x, -max_shift_x, max_shift_x);
        raw_corr_y      = std::clamp(sm_y - cum_y, -max_shift_y, max_shift_y);
        raw_corr_rot    = std::clamp(sm_r - cum_rot, -max_rot, max_rot);
        raw_corr_log_sx = std::clamp(sm_sx - cum_log_sx, -0.25, 0.25);
        raw_corr_log_sy = std::clamp(sm_sy - cum_log_sy, -0.25, 0.25);
        raw_corr_shear  = std::clamp(sm_sh - cum_shear, -0.18, 0.18);

        apply_strength(strength);
    }

    // Builds 3x3 inverse pixel-space affine warp matrix mapping dst pixel -> src pixel.
    // When strength >= 0, scales the unscaled raw correction estimate dynamically (strength == 0 -> exact identity).
    void build_inverse_warp_matrix(uint32_t w, uint32_t h, bool auto_zoom, double max_zoom,
                                   float out_h[9], double strength = -1.0) const noexcept {
        double corr_x     = last_corr_x;
        double corr_y     = last_corr_y;
        double corr_rot   = last_corr_rot;
        double corr_sx    = last_corr_sx;
        double corr_sy    = last_corr_sy;
        double corr_shear = last_corr_shear;
        if (strength >= 0.0) {
            const double s = std::clamp(strength, 0.0, 1.0);
            corr_x     = std::clamp(raw_corr_x * s, -max_shift_x, max_shift_x);
            corr_y     = std::clamp(raw_corr_y * s, -max_shift_y, max_shift_y);
            corr_rot   = std::clamp(raw_corr_rot * s, -max_rot, max_rot);
            corr_sx    = std::exp(std::clamp(raw_corr_log_sx * s, -0.25, 0.25));
            corr_sy    = std::exp(std::clamp(raw_corr_log_sy * s, -0.25, 0.25));
            corr_shear = std::clamp(raw_corr_shear * s, -0.18, 0.18);
        }

        const double cx = 0.5 * static_cast<double>(w);
        const double cy = 0.5 * static_cast<double>(h);

        // Base centered linear inverse before auto-zoom: L0 = R(-rot) * [[1/sx, -shear/sy], [0, 1/sy]]
        const double inv_sx0 = 1.0 / (std::max)(corr_sx, 0.25);
        const double inv_sy0 = 1.0 / (std::max)(corr_sy, 0.25);
        const double sh      = -corr_shear;
        const double cr      = std::cos(-corr_rot);
        const double sr      = std::sin(-corr_rot);

        const double b00 = cr * inv_sx0;
        const double b01 = cr * (sh * inv_sy0) - sr * inv_sy0;
        const double b10 = sr * inv_sx0;
        const double b11 = sr * (sh * inv_sy0) + cr * inv_sy0;

        double zoom = 1.0;
        if (auto_zoom) {
            // Exact 4-corner enclosure in pixel-center bounds [0.5, w-0.5] x [0.5, h-0.5]:
            //   max_{sx,sy in {-1,+1}} | (b00*sx*hw + b01*sy*hh)/zoom - corr_x | <= hw
            //   => zoom >= (|b00|*hw + |b01|*hh) / (hw - |corr_x|), and similarly for Y.
            const double hw      = (std::max)(cx - 0.5, 1.0);
            const double hh      = (std::max)(cy - 0.5, 1.0);
            const double reach_x = std::abs(b00) * hw + std::abs(b01) * hh;
            const double reach_y = std::abs(b10) * hw + std::abs(b11) * hh;
            const double max_z   = std::clamp(max_zoom, 1.0, 2.0);
            const double denom_x = hw - std::abs(corr_x);
            const double denom_y = hh - std::abs(corr_y);
            const double req_x   = (denom_x > 1e-3) ? (reach_x / denom_x) : max_z;
            const double req_y   = (denom_y > 1e-3) ? (reach_y / denom_y) : max_z;
            const double z_req   = (std::max)(1.0, (std::max)(req_x, req_y));
            zoom = (std::min)(z_req, max_z);
        }

        const double inv_z = 1.0 / zoom;
        const double l00 = b00 * inv_z;
        const double l01 = b01 * inv_z;
        const double l10 = b10 * inv_z;
        const double l11 = b11 * inv_z;

        // src = L * (dst - C) + C - (corr_x, corr_y)
        const double tx = cx - corr_x - (l00 * cx + l01 * cy);
        const double ty = cy - corr_y - (l10 * cx + l11 * cy);

        out_h[0] = static_cast<float>(l00); out_h[1] = static_cast<float>(l01); out_h[2] = static_cast<float>(tx);
        out_h[3] = static_cast<float>(l10); out_h[4] = static_cast<float>(l11); out_h[5] = static_cast<float>(ty);
        out_h[6] = 0.0f;                    out_h[7] = 0.0f;                    out_h[8] = 1.0f;
    }
};

// 3x3 Homography utilities & Hartley-normalized Cauchy IRLS 8-DOF Solver (for 4-Point Planar Tracker)
inline void mat3_identity(double H[9]) noexcept {
    H[0] = 1.0; H[1] = 0.0; H[2] = 0.0;
    H[3] = 0.0; H[4] = 1.0; H[5] = 0.0;
    H[6] = 0.0; H[7] = 0.0; H[8] = 1.0;
}

inline void mat3_mul(const double A[9], const double B[9], double C[9]) noexcept {
    double tmp[9] = {};
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            tmp[r * 3 + c] =
                A[r * 3 + 0] * B[0 * 3 + c] +
                A[r * 3 + 1] * B[1 * 3 + c] +
                A[r * 3 + 2] * B[2 * 3 + c];
        }
    }
    const double nrm = (std::abs(tmp[8]) > 1e-12) ? (1.0 / tmp[8]) : 1.0;
    for (int i = 0; i < 9; ++i) C[i] = tmp[i] * nrm;
}

inline bool mat3_invert(const double H[9], double inv[9]) noexcept {
    const double a = H[0], b = H[1], c = H[2];
    const double d = H[3], e = H[4], f = H[5];
    const double g = H[6], h = H[7], i = H[8];

    const double c00 =  (e * i - f * h);
    const double c01 = -(d * i - f * g);
    const double c02 =  (d * h - e * g);
    const double det = a * c00 + b * c01 + c * c02;
    if (!std::isfinite(det) || std::abs(det) < 1e-12) {
        mat3_identity(inv);
        return false;
    }
    const double inv_det = 1.0 / det;
    inv[0] = c00 * inv_det;
    inv[1] = -(b * i - c * h) * inv_det;
    inv[2] =  (b * f - c * e) * inv_det;
    inv[3] = c01 * inv_det;
    inv[4] =  (a * i - c * g) * inv_det;
    inv[5] = -(a * f - c * d) * inv_det;
    inv[6] = c02 * inv_det;
    inv[7] = -(a * h - b * g) * inv_det;
    inv[8] =  (a * e - b * d) * inv_det;
    return true;
}

inline void mat3_project(const double H[9], double x, double y, double& ox, double& oy) noexcept {
    const double w = H[6] * x + H[7] * y + H[8];
    const double iw = (std::abs(w) > 1e-9) ? (1.0 / w) : 1.0;
    ox = (H[0] * x + H[1] * y + H[2]) * iw;
    oy = (H[3] * x + H[4] * y + H[5]) * iw;
}

struct PlanarCorrSample {
    float x0, y0, x1, y1, conf, valid;
};

inline bool solve_linear_system_8x8(double M[8][9], double sol[8]) noexcept {
    for (int col = 0; col < 8; ++col) {
        int piv = col;
        double best = std::abs(M[col][col]);
        for (int r = col + 1; r < 8; ++r) {
            if (std::abs(M[r][col]) > best) {
                best = std::abs(M[r][col]);
                piv  = r;
            }
        }
        if (best < 1e-11) return false;
        if (piv != col) {
            for (int c = col; c < 9; ++c) std::swap(M[col][c], M[piv][c]);
        }
        const double inv_p = 1.0 / M[col][col];
        for (int c = col; c < 9; ++c) M[col][c] *= inv_p;
        for (int r = 0; r < 8; ++r) {
            if (r == col) continue;
            const double f = M[r][col];
            for (int c = col; c < 9; ++c) M[r][c] -= f * M[col][c];
        }
    }
    for (int i = 0; i < 8; ++i) {
        if (!std::isfinite(M[i][8])) return false;
        sol[i] = M[i][8];
    }
    return true;
}

// Solves 8-DOF perspective homography H mapping (x0, y0) -> (x1, y1) via Hartley-normalized Cauchy IRLS DLT
inline bool solve_homography_dlt_irls(const PlanarCorrSample* samples, int count, double out_H[9]) noexcept {
    mat3_identity(out_H);
    if (!samples || count < 4) return false;

    double mx0 = 0.0, my0 = 0.0, mx1 = 0.0, my1 = 0.0, wsum = 0.0;
    int valid_cnt = 0;
    for (int i = 0; i < count; ++i) {
        if (samples[i].valid > 0.5f && samples[i].conf > 0.05f &&
            std::isfinite(samples[i].x0) && std::isfinite(samples[i].y0) &&
            std::isfinite(samples[i].x1) && std::isfinite(samples[i].y1)) {
            const double w = static_cast<double>(samples[i].conf);
            mx0 += samples[i].x0 * w;
            my0 += samples[i].y0 * w;
            mx1 += samples[i].x1 * w;
            my1 += samples[i].y1 * w;
            wsum += w;
            ++valid_cnt;
        }
    }
    if (valid_cnt < 4 || wsum < 1e-4) return false;
    mx0 /= wsum; my0 /= wsum;
    mx1 /= wsum; my1 /= wsum;

    double d0 = 0.0, d1 = 0.0;
    for (int i = 0; i < count; ++i) {
        if (samples[i].valid > 0.5f && samples[i].conf > 0.05f) {
            const double w = static_cast<double>(samples[i].conf);
            d0 += std::hypot(samples[i].x0 - mx0, samples[i].y0 - my0) * w;
            d1 += std::hypot(samples[i].x1 - mx1, samples[i].y1 - my1) * w;
        }
    }
    const double s0 = (d0 / wsum > 1e-3) ? (1.4142135623730951 / (d0 / wsum)) : 1.0;
    const double s1 = (d1 / wsum > 1e-3) ? (1.4142135623730951 / (d1 / wsum)) : 1.0;

    double h_norm[9];
    mat3_identity(h_norm);

    for (int iter = 0; iter < 4; ++iter) {
        double M[8][9] = {};
        for (int i = 0; i < count; ++i) {
            if (samples[i].valid <= 0.5f || samples[i].conf <= 0.05f) continue;
            const double x = (samples[i].x0 - mx0) * s0;
            const double y = (samples[i].y0 - my0) * s0;
            const double u = (samples[i].x1 - mx1) * s1;
            const double v = (samples[i].y1 - my1) * s1;

            double w = static_cast<double>(samples[i].conf);
            if (iter > 0) {
                double pu = 0.0, pv = 0.0;
                mat3_project(h_norm, x, y, pu, pv);
                const double r2 = (pu - u) * (pu - u) + (pv - v) * (pv - v);
                w *= 1.0 / (1.0 + r2 / (0.04 * 0.04));
            }

            // Row 1: h0*x + h1*y + h2 - h6*x*u - h7*y*u = u
            const double r1[8] = { x, y, 1.0, 0.0, 0.0, 0.0, -x * u, -y * u };
            // Row 2: h3*x + h4*y + h5 - h6*x*v - h7*y*v = v
            const double r2[8] = { 0.0, 0.0, 0.0, x, y, 1.0, -x * v, -y * v };

            for (int r = 0; r < 8; ++r) {
                for (int c = 0; c < 8; ++c) {
                    M[r][c] += w * (r1[r] * r1[c] + r2[r] * r2[c]);
                }
                M[r][8] += w * (r1[r] * u + r2[r] * v);
            }
        }

        // Mild Tikhonov prior toward identity (especially stabilizing perspective terms h6, h7 on noisy frames)
        const double reg_lin = 1e-4;
        const double reg_per = 1e-3;
        M[0][0] += reg_lin; M[0][8] += reg_lin;
        M[1][1] += reg_lin;
        M[2][2] += reg_lin;
        M[3][3] += reg_lin;
        M[4][4] += reg_lin; M[4][8] += reg_lin;
        M[5][5] += reg_lin;
        M[6][6] += reg_per;
        M[7][7] += reg_per;

        double sol[8] = {};
        if (!solve_linear_system_8x8(M, sol)) {
            if (iter == 0) return false;
            break;
        }
        h_norm[0] = sol[0]; h_norm[1] = sol[1]; h_norm[2] = sol[2];
        h_norm[3] = sol[3]; h_norm[4] = sol[4]; h_norm[5] = sol[5];
        h_norm[6] = sol[6]; h_norm[7] = sol[7]; h_norm[8] = 1.0;
    }

    // Denormalize: H = inv(T1) * H_norm * T0
    const double T0[9] = { s0, 0.0, -s0 * mx0, 0.0, s0, -s0 * my0, 0.0, 0.0, 1.0 };
    const double invT1[9] = { 1.0 / s1, 0.0, mx1, 0.0, 1.0 / s1, my1, 0.0, 0.0, 1.0 };
    double tmp[9];
    mat3_mul(h_norm, T0, tmp);
    mat3_mul(invT1, tmp, out_H);
    return std::isfinite(out_H[0]) && std::isfinite(out_H[4]) && std::isfinite(out_H[8]);
}

} // namespace scomp
