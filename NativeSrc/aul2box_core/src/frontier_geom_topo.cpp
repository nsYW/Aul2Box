#include "aul2box_common.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

namespace sgfx {

// ============================================================================
// 1. Shewchuk Adaptive-Filter Robust Predicates (Hardware/Exact std::fma)
// ============================================================================
#pragma float_control(precise, on, push)
#pragma fp_contract(off)
namespace shewchuk {

static constexpr double EPS = 1.1102230246251565e-16;
static constexpr double CCW_ERR_A = (3.0 + 16.0 * EPS) * EPS;
static constexpr double ICC_ERR_A = (10.0 + 96.0 * EPS) * EPS;

struct EF { double x, y; };

static inline EF two_sum(double a, double b) noexcept {
    double x = a + b;
    double bv = x - a;
    double av = x - bv;
    return { x, (a - av) + (b - bv) };
}

static inline EF two_diff(double a, double b) noexcept {
    double x = a - b;
    double bv = a - x;
    double av = x + bv;
    return { x, (a - av) + (bv - b) };
}

static inline EF two_prod(double a, double b) noexcept {
    double x = a * b;
    return { x, std::fma(a, b, -x) };
}

static inline int two_two_diff(double a1, double a0, double b1, double b0, double h[4]) noexcept {
    EF s1 = two_diff(a0, b0);
    EF s2 = two_diff(a1, b1);
    EF s3 = two_sum(s2.y, s1.x);
    EF s4 = two_sum(s2.x, s3.x);
    int idx = 0;
    if (s1.y != 0.0) h[idx++] = s1.y;
    if (s3.y != 0.0) h[idx++] = s3.y;
    if (s4.y != 0.0) h[idx++] = s4.y;
    if (s4.x != 0.0 || idx == 0) h[idx++] = s4.x;
    return idx;
}

static int exp_sum_zeroelim(int elen, const double* e, int flen, const double* f, double* h) noexcept {
    double Q = 0.0;
    int eindex = 0, findex = 0, hindex = 0;
    double enow = e[0], fnow = f[0];
    if ((fnow > enow) == (fnow > -enow)) {
        Q = enow; enow = (++eindex < elen) ? e[eindex] : 0.0;
    } else {
        Q = fnow; fnow = (++findex < flen) ? f[findex] : 0.0;
    }
    if (eindex < elen && findex < flen) {
        EF s;
        if ((fnow > enow) == (fnow > -enow)) {
            s = two_sum(enow, Q); enow = (++eindex < elen) ? e[eindex] : 0.0;
        } else {
            s = two_sum(fnow, Q); fnow = (++findex < flen) ? f[findex] : 0.0;
        }
        Q = s.x;
        if (s.y != 0.0) h[hindex++] = s.y;
        while (eindex < elen && findex < flen) {
            if ((fnow > enow) == (fnow > -enow)) {
                s = two_sum(Q, enow); enow = (++eindex < elen) ? e[eindex] : 0.0;
            } else {
                s = two_sum(Q, fnow); fnow = (++findex < flen) ? f[findex] : 0.0;
            }
            Q = s.x;
            if (s.y != 0.0) h[hindex++] = s.y;
        }
    }
    while (eindex < elen) {
        EF s = two_sum(Q, enow);
        Q = s.x;
        if (s.y != 0.0) h[hindex++] = s.y;
        enow = (++eindex < elen) ? e[eindex] : 0.0;
    }
    while (findex < flen) {
        EF s = two_sum(Q, fnow);
        Q = s.x;
        if (s.y != 0.0) h[hindex++] = s.y;
        fnow = (++findex < flen) ? f[findex] : 0.0;
    }
    if (Q != 0.0 || hindex == 0) h[hindex++] = Q;
    return hindex;
}

static int exp_scale_zeroelim(int elen, const double* e, double b, double* h) noexcept {
    int hindex = 0;
    EF p0 = two_prod(e[0], b);
    double Q = p0.x;
    if (p0.y != 0.0) h[hindex++] = p0.y;
    for (int i = 1; i < elen; ++i) {
        EF pr = two_prod(e[i], b);
        EF s1 = two_sum(Q, pr.y);
        if (s1.y != 0.0) h[hindex++] = s1.y;
        EF s2 = two_sum(pr.x, s1.x);
        Q = s2.x;
        if (s2.y != 0.0) h[hindex++] = s2.y;
    }
    if (Q != 0.0 || hindex == 0) h[hindex++] = Q;
    return hindex;
}

static inline int det2_exact(double ax, double ay, double bx, double by, double h[4]) noexcept {
    EF p1 = two_prod(ax, by);
    EF p2 = two_prod(ay, bx);
    return two_two_diff(p1.x, p1.y, p2.x, p2.y, h);
}

static double orient2d_exact(double ax, double ay, double bx, double by, double cx, double cy) noexcept {
    double ab[4], bc[4], ca[4], abbc[8], tot[12];
    int lab = det2_exact(ax, ay, bx, by, ab);
    int lbc = det2_exact(bx, by, cx, cy, bc);
    int lca = det2_exact(cx, cy, ax, ay, ca);
    int l1  = exp_sum_zeroelim(lab, ab, lbc, bc, abbc);
    int lt  = exp_sum_zeroelim(l1, abbc, lca, ca, tot);
    return tot[lt - 1];
}

static double orient2d(double ax, double ay, double bx, double by, double cx, double cy) noexcept {
    double dl = (ax - cx) * (by - cy);
    double dr = (ay - cy) * (bx - cx);
    double det = dl - dr;
    double detsum = 0.0;
    if (dl > 0.0) {
        if (dr <= 0.0) return det;
        detsum = dl + dr;
    } else if (dl < 0.0) {
        if (dr >= 0.0) return det;
        detsum = -dl - dr;
    } else {
        return det;
    }
    if (std::fabs(det) >= CCW_ERR_A * detsum) return det;
    return orient2d_exact(ax, ay, bx, by, cx, cy);
}

static int neg_exp(int len, const double* in, double* out) noexcept {
    for (int i = 0; i < len; ++i) out[i] = -in[i];
    return len;
}

static int lift_term_exact(int dlen, const double* det, double px, double py, double out[96]) noexcept {
    double t1[24], t2[48], t3[24], t4[48];
    int l1 = exp_scale_zeroelim(dlen, det, px, t1);
    int l2 = exp_scale_zeroelim(l1, t1, px, t2);
    int l3 = exp_scale_zeroelim(dlen, det, py, t3);
    int l4 = exp_scale_zeroelim(l3, t3, py, t4);
    return exp_sum_zeroelim(l2, t2, l4, t4, out);
}

static double incircle_exact(double ax, double ay, double bx, double by,
                             double cx, double cy, double dx, double dy) noexcept {
    double ab[4], bc[4], cd[4], da[4], ac[4], bd[4];
    int lab = det2_exact(ax, ay, bx, by, ab);
    int lbc = det2_exact(bx, by, cx, cy, bc);
    int lcd = det2_exact(cx, cy, dx, dy, cd);
    int lda = det2_exact(dx, dy, ax, ay, da);
    int lac = det2_exact(ax, ay, cx, cy, ac);
    int lbd = det2_exact(bx, by, dx, dy, bd);

    double n_bd[4], n_ac[4], t8[8];
    double cda[12], dab[12], abc[12], bcd[12];
    neg_exp(lbd, bd, n_bd);
    neg_exp(lac, ac, n_ac);

    // Cofactor of a: +(bc + cd - bd)
    int l1 = exp_sum_zeroelim(lbc, bc, lcd, cd, t8);
    int lbcd = exp_sum_zeroelim(l1, t8, lbd, n_bd, bcd);

    // Cofactor of b: -(cd + da + ac)
    int l2 = exp_sum_zeroelim(lcd, cd, lda, da, t8);
    int lcda = exp_sum_zeroelim(l2, t8, lac, ac, cda);
    double n_cda[12]; neg_exp(lcda, cda, n_cda);

    // Cofactor of c: +(da + ab + bd)
    int l3 = exp_sum_zeroelim(lda, da, lab, ab, t8);
    int ldab = exp_sum_zeroelim(l3, t8, lbd, bd, dab);

    // Cofactor of d: -(ab + bc - ac)
    int l4 = exp_sum_zeroelim(lab, ab, lbc, bc, t8);
    int labc = exp_sum_zeroelim(l4, t8, lac, n_ac, abc);
    double n_abc[12]; neg_exp(labc, abc, n_abc);

    double la_exp[96], lb_exp[96], lc_exp[96], ld_exp[96];
    int nla = lift_term_exact(lbcd, bcd, ax, ay, la_exp);
    int nlb = lift_term_exact(lcda, n_cda, bx, by, lb_exp);
    int nlc = lift_term_exact(ldab, dab, cx, cy, lc_exp);
    int nld = lift_term_exact(labc, n_abc, dx, dy, ld_exp);

    double sab[192], scd[192], final_exp[384];
    int nsab = exp_sum_zeroelim(nla, la_exp, nlb, lb_exp, sab);
    int nscd = exp_sum_zeroelim(nlc, lc_exp, nld, ld_exp, scd);
    int ntot = exp_sum_zeroelim(nsab, sab, nscd, scd, final_exp);
    return final_exp[ntot - 1];
}

static double incircle(double ax, double ay, double bx, double by,
                       double cx, double cy, double dx, double dy) noexcept {
    double adx = ax - dx, ady = ay - dy;
    double bdx = bx - dx, bdy = by - dy;
    double cdx = cx - dx, cdy = cy - dy;

    double bdxcdy = bdx * cdy, cdxbdy = cdx * bdy;
    double alift  = adx * adx + ady * ady;
    double cdxady = cdx * ady, adxcdy = adx * cdy;
    double blift  = bdx * bdx + bdy * bdy;
    double adxbdy = adx * bdy, bdxady = bdx * ady;
    double clift  = cdx * cdx + cdy * cdy;

    double det = alift * (bdxcdy - cdxbdy)
               + blift * (cdxady - adxcdy)
               + clift * (adxbdy - bdxady);
    double perm = (std::fabs(bdxcdy) + std::fabs(cdxbdy)) * alift
                + (std::fabs(cdxady) + std::fabs(adxcdy)) * blift
                + (std::fabs(adxbdy) + std::fabs(bdxady)) * clift;
    if (std::fabs(det) >= ICC_ERR_A * perm) return det;
    return incircle_exact(ax, ay, bx, by, cx, cy, dx, dy);
}

}
#pragma float_control(pop)

double shewchuk_orient2d(double ax, double ay, double bx, double by, double cx, double cy) noexcept {
    return shewchuk::orient2d(ax, ay, bx, by, cx, cy);
}

double shewchuk_incircle(double ax, double ay, double bx, double by,
                         double cx, double cy, double dx, double dy) noexcept {
    return shewchuk::incircle(ax, ay, bx, by, cx, cy, dx, dy);
}

// ============================================================================
// 2. 3D Projective Geometric Algebra (R_{3,0,1}) Motor Algebra & ScLERP
// ============================================================================
namespace pga {

struct Motor {
    double s = 1.0;
    double a1 = 0.0, a2 = 0.0, a3 = 0.0;
    double b1 = 0.0, b2 = 0.0, b3 = 0.0;
    double p = 0.0;
};

static inline Motor normalize_study(Motor m) noexcept {
    double alpha = m.s * m.s + m.a1 * m.a1 + m.a2 * m.a2 + m.a3 * m.a3;
    if (alpha < 1e-12 || !std::isfinite(alpha)) return Motor{};
    double beta = m.s * m.p - (m.a1 * m.b1 + m.a2 * m.b2 + m.a3 * m.b3);
    double r0 = 1.0 / std::sqrt(alpha);
    double r4 = -beta / (alpha * std::sqrt(alpha));
    return {
        r0 * m.s,
        r0 * m.a1, r0 * m.a2, r0 * m.a3,
        r0 * m.b1 - r4 * m.a1,
        r0 * m.b2 - r4 * m.a2,
        r0 * m.b3 - r4 * m.a3,
        r0 * m.p  + r4 * m.s
    };
}

static inline Motor rev(const Motor& m) noexcept {
    return { m.s, -m.a1, -m.a2, -m.a3, -m.b1, -m.b2, -m.b3, m.p };
}

static inline Motor mul(const Motor& m1, const Motor& m2) noexcept {
    Motor r;
    r.s  = m1.s * m2.s - (m1.a1 * m2.a1 + m1.a2 * m2.a2 + m1.a3 * m2.a3);
    r.a1 = m1.s * m2.a1 + m2.s * m1.a1 - (m1.a2 * m2.a3 - m1.a3 * m2.a2);
    r.a2 = m1.s * m2.a2 + m2.s * m1.a2 - (m1.a3 * m2.a1 - m1.a1 * m2.a3);
    r.a3 = m1.s * m2.a3 + m2.s * m1.a3 - (m1.a1 * m2.a2 - m1.a2 * m2.a1);
    r.b1 = m1.s * m2.b1 + m2.s * m1.b1 - m1.p * m2.a1 - m2.p * m1.a1
         - (m1.a2 * m2.b3 - m1.a3 * m2.b2) - (m1.b2 * m2.a3 - m1.b3 * m2.a2);
    r.b2 = m1.s * m2.b2 + m2.s * m1.b2 - m1.p * m2.a2 - m2.p * m1.a2
         - (m1.a3 * m2.b1 - m1.a1 * m2.b3) - (m1.b3 * m2.a1 - m1.b1 * m2.a3);
    r.b3 = m1.s * m2.b3 + m2.s * m1.b3 - m1.p * m2.a3 - m2.p * m1.a3
         - (m1.a1 * m2.b2 - m1.a2 * m2.b1) - (m1.b1 * m2.a2 - m1.b2 * m2.a1);
    r.p  = m1.s * m2.p + m2.s * m1.p
         + (m1.a1 * m2.b1 + m1.a2 * m2.b2 + m1.a3 * m2.b3)
         + (m1.b1 * m2.a1 + m1.b2 * m2.a2 + m1.b3 * m2.a3);
    return r;
}

static inline void log_motor(Motor m, double w[3], double v[3]) noexcept {
    if (m.s < 0.0) {
        m.s = -m.s; m.a1 = -m.a1; m.a2 = -m.a2; m.a3 = -m.a3;
        m.b1 = -m.b1; m.b2 = -m.b2; m.b3 = -m.b3; m.p = -m.p;
    }
    double a2 = m.a1 * m.a1 + m.a2 * m.a2 + m.a3 * m.a3;
    double a  = std::sqrt(a2);
    double phi = std::atan2(a, m.s);
    double invsinc = 1.0, zeta = 1.0 / 3.0;
    if (phi < 1e-3) {
        double p2 = phi * phi;
        invsinc = 1.0 + p2 * (1.0 / 6.0) + p2 * p2 * (7.0 / 360.0);
        zeta    = (1.0 / 3.0) + p2 * (2.0 / 15.0) + p2 * p2 * (2.0 / 63.0);
    } else {
        invsinc = phi / a;
        zeta    = (1.0 - m.s * invsinc) / a2;
    }
    w[0] = invsinc * m.a1; w[1] = invsinc * m.a2; w[2] = invsinc * m.a3;
    v[0] = invsinc * m.b1 + m.p * zeta * m.a1;
    v[1] = invsinc * m.b2 + m.p * zeta * m.a2;
    v[2] = invsinc * m.b3 + m.p * zeta * m.a3;
}

static inline Motor exp_bivector(const double w[3], const double v[3]) noexcept {
    double phi2 = w[0] * w[0] + w[1] * w[1] + w[2] * w[2];
    double phi  = std::sqrt(phi2);
    double gamma = w[0] * v[0] + w[1] * v[1] + w[2] * v[2];
    double sc = 1.0, eta = 1.0 / 3.0;
    if (phi < 1e-3) {
        sc  = 1.0 - phi2 * (1.0 / 6.0) + phi2 * phi2 * (1.0 / 120.0);
        eta = (1.0 / 3.0) - phi2 * (1.0 / 30.0) + phi2 * phi2 * (1.0 / 840.0);
    } else {
        sc  = std::sin(phi) / phi;
        eta = (std::sin(phi) - phi * std::cos(phi)) / (phi2 * phi);
    }
    Motor m;
    m.s  = std::cos(phi);
    m.a1 = sc * w[0]; m.a2 = sc * w[1]; m.a3 = sc * w[2];
    m.b1 = sc * v[0] - gamma * eta * w[0];
    m.b2 = sc * v[1] - gamma * eta * w[1];
    m.b3 = sc * v[2] - gamma * eta * w[2];
    m.p  = gamma * sc;
    return m;
}

static inline Motor sclerp(Motor m0, Motor m1, double t) noexcept {
    m0 = normalize_study(m0);
    m1 = normalize_study(m1);
    double dp = m0.s * m1.s + m0.a1 * m1.a1 + m0.a2 * m1.a2 + m0.a3 * m1.a3;
    if (dp < 0.0) {
        m1.s = -m1.s; m1.a1 = -m1.a1; m1.a2 = -m1.a2; m1.a3 = -m1.a3;
        m1.b1 = -m1.b1; m1.b2 = -m1.b2; m1.b3 = -m1.b3; m1.p = -m1.p;
    }
    Motor delta = normalize_study(mul(rev(m0), m1));
    double w[3], v[3];
    log_motor(delta, w, v);
    w[0] *= t; w[1] *= t; w[2] *= t;
    v[0] *= t; v[1] *= t; v[2] *= t;
    return normalize_study(mul(m0, exp_bivector(w, v)));
}

static bool read_motor_param(SCRIPT_MODULE_PARAM* p, int idx, Motor& out) {
    auto arr = param_array_doubles(p, idx, 16);
    if (arr.size() < 8) return false;
    out = { arr[0], arr[1], arr[2], arr[3], arr[4], arr[5], arr[6], arr[7] };
    return true;
}

}

// Hamilton xyzw dual quaternions use the opposite bivector signs to PGA.
void mod_dual_quat_sclerp(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto a = param_array_doubles(p, 0, 8), b = param_array_doubles(p, 1, 8);
    if (a.size() != 8 || b.size() != 8) { p->set_error("dual_quat_sclerp requires two 8-element arrays"); return; }
    const auto motor = [](const auto& q) {
        return pga::Motor{q[3],-q[0],-q[1],-q[2],-q[4],-q[5],-q[6],-q[7]};
    };
    const double t = safe_clamp(param_dbl(p, 2, 0.5), 0.0, 1.0, 0.5);
    auto m = pga::sclerp(motor(a), motor(b), t);
    if (param_int(p, 3, 0) == 1) {
        // Compatibility: slerp rotation but interpolate translation separately.
        const auto translation = [](pga::Motor q) {
            q = pga::normalize_study(q);
            return pga::mul(q, {q.s,-q.a1,-q.a2,-q.a3,0,0,0,0});
        };
        auto x = translation(motor(a)), y = translation(motor(b));
        m = pga::mul({1,0,0,0,std::lerp(x.b1,y.b1,t),std::lerp(x.b2,y.b2,t),std::lerp(x.b3,y.b3,t),0},
                     {m.s,m.a1,m.a2,m.a3,0,0,0,0});
    }
    double out[8] = {-m.a1,-m.a2,-m.a3,m.s,-m.b1,-m.b2,-m.b3,-m.p};
    p->push_result_array_double(out, 8);
    AU2_ABI_END(p)
}

void mod_pga_sclerp(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    pga::Motor m0, m1;
    if (!pga::read_motor_param(p, 0, m0) || !pga::read_motor_param(p, 1, m1)) {
        p->set_error("aul2box_core: pga_sclerp requires two 8-element Motor arrays");
        return;
    }
    double t = safe_finite(param_dbl(p, 2, 0.5), 0.5);
    pga::Motor r = pga::sclerp(m0, m1, t);
    double out[8] = { r.s, r.a1, r.a2, r.a3, r.b1, r.b2, r.b3, r.p };
    p->push_result_array_double(out, 8);
    AU2_ABI_END(p)
}

void mod_pga_batch_transform(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    pga::Motor m;
    if (!pga::read_motor_param(p, 0, m)) {
        p->set_error("aul2box_core: pga_batch_transform requires 8-element Motor array");
        return;
    }
    m = pga::normalize_study(m);
    auto pts = param_array_doubles(p, 1, 3000000);
    int n = static_cast<int>(pts.size() / 3);
    if (n <= 0) { p->push_result_array_double(nullptr, 0); return; }

    float m8[8] = {
        static_cast<float>(m.s),  static_cast<float>(m.a1), static_cast<float>(m.a2), static_cast<float>(m.a3),
        static_cast<float>(m.b1), static_cast<float>(m.b2), static_cast<float>(m.b3), static_cast<float>(m.p)
    };
    std::vector<float> in_f(static_cast<size_t>(n) * 3), out_f(static_cast<size_t>(n) * 3);
    for (int i = 0; i < n * 3; ++i) in_f[static_cast<size_t>(i)] = static_cast<float>(pts[static_cast<size_t>(i)]);

    auto fn = active_simd().pga_batch_transform;
    if (fn) {
        fn(m8, in_f.data(), out_f.data(), n);
    } else {
        float s = m8[0], a1 = m8[1], a2 = m8[2], a3 = m8[3];
        float b1 = m8[4], b2 = m8[5], b3 = m8[6], pp = m8[7];
        float tx = 2.0f * (a2 * b3 - a3 * b2 - s * b1 - pp * a1);
        float ty = 2.0f * (a3 * b1 - a1 * b3 - s * b2 - pp * a2);
        float tz = 2.0f * (a1 * b2 - a2 * b1 - s * b3 - pp * a3);
        for (int i = 0; i < n; ++i) {
            float x = in_f[i * 3 + 0], y = in_f[i * 3 + 1], z = in_f[i * 3 + 2];
            float ux = a2 * z - a3 * y - s * x;
            float uy = a3 * x - a1 * z - s * y;
            float uz = a1 * y - a2 * x - s * z;
            out_f[i * 3 + 0] = x + 2.0f * (a2 * uz - a3 * uy) + tx;
            out_f[i * 3 + 1] = y + 2.0f * (a3 * ux - a1 * uz) + ty;
            out_f[i * 3 + 2] = z + 2.0f * (a1 * uy - a2 * ux) + tz;
        }
    }

    std::vector<double> out_d(static_cast<size_t>(n) * 3);
    for (int i = 0; i < n * 3; ++i) out_d[static_cast<size_t>(i)] = static_cast<double>(out_f[static_cast<size_t>(i)]);
    p->push_result_array_double(out_d.data(), n * 3);
    AU2_ABI_END(p)
}

void mod_orient2d(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    if (p->get_param_num() < 6) { p->set_error("aul2box_core: orient2d requires 6 coordinates"); return; }
    double ax = p->get_param_double(0), ay = p->get_param_double(1);
    double bx = p->get_param_double(2), by = p->get_param_double(3);
    double cx = p->get_param_double(4), cy = p->get_param_double(5);
    if (!std::isfinite(ax) || !std::isfinite(ay) || !std::isfinite(bx) ||
        !std::isfinite(by) || !std::isfinite(cx) || !std::isfinite(cy)) {
        p->push_result_double(0.0);
        return;
    }
    p->push_result_double(shewchuk::orient2d(ax, ay, bx, by, cx, cy));
    AU2_ABI_END(p)
}

void mod_incircle(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    if (p->get_param_num() < 8) { p->set_error("aul2box_core: incircle requires 8 coordinates"); return; }
    double ax = p->get_param_double(0), ay = p->get_param_double(1);
    double bx = p->get_param_double(2), by = p->get_param_double(3);
    double cx = p->get_param_double(4), cy = p->get_param_double(5);
    double dx = p->get_param_double(6), dy = p->get_param_double(7);
    if (!std::isfinite(ax) || !std::isfinite(ay) || !std::isfinite(bx) || !std::isfinite(by) ||
        !std::isfinite(cx) || !std::isfinite(cy) || !std::isfinite(dx) || !std::isfinite(dy)) {
        p->push_result_double(0.0);
        return;
    }
    p->push_result_double(shewchuk::incircle(ax, ay, bx, by, cx, cy, dx, dy));
    AU2_ABI_END(p)
}

// ============================================================================
// 3. Generalized Winding Numbers (2D Jacobson atan2 & 3D Van Oosterom-Strackee)
// ============================================================================
void mod_winding_2d(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    double px = param_dbl(p, 0, 0.0);
    double py = param_dbl(p, 1, 0.0);
    auto poly = param_array_doubles(p, 2, 2000000);
    bool closed = param_bool(p, 3, true);
    size_t n = poly.size() / 2;
    if (n < 2) { p->push_result_double(0.0); return; }

    double sum_ang = 0.0;
    size_t segs = closed ? n : (n - 1);
    for (size_t i = 0; i < segs; ++i) {
        size_t j = (i + 1) % n;
        double ux = poly[2 * i]     - px, uy = poly[2 * i + 1] - py;
        double vx = poly[2 * j]     - px, vy = poly[2 * j + 1] - py;
        double u2 = ux * ux + uy * uy;
        double v2 = vx * vx + vy * vy;
        if (u2 < 1e-24 || v2 < 1e-24) {
            p->push_result_double(0.5);
            return;
        }
        double cr = ux * vy - uy * vx;
        double dp = ux * vx + uy * vy;
        if (std::fabs(cr) < 1e-18 * std::sqrt(u2 * v2) && dp <= 0.0) {
            p->push_result_double(0.5);
            return;
        }
        sum_ang += std::atan2(cr, dp);
    }
    p->push_result_double(sum_ang / TAU_D);
    AU2_ABI_END(p)
}

void mod_winding_3d(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    double px = param_dbl(p, 0, 0.0);
    double py = param_dbl(p, 1, 0.0);
    double pz = param_dbl(p, 2, 0.0);
    auto verts = param_array_doubles(p, 3, 3000000);
    auto tris  = param_array_ints(p, 4, 3000000);
    size_t nv = verts.size() / 3;
    size_t nt = tris.size() / 3;
    if (nv < 3 || nt == 0) { p->push_result_double(0.0); return; }

    double omega = 0.0;
    for (size_t t = 0; t < nt; ++t) {
        int i0 = tris[3 * t + 0], i1 = tris[3 * t + 1], i2 = tris[3 * t + 2];
        if (i0 < 0 || i1 < 0 || i2 < 0 ||
            static_cast<size_t>(i0) >= nv || static_cast<size_t>(i1) >= nv || static_cast<size_t>(i2) >= nv) {
            continue;
        }
        double ax = verts[3 * i0 + 0] - px, ay = verts[3 * i0 + 1] - py, az = verts[3 * i0 + 2] - pz;
        double bx = verts[3 * i1 + 0] - px, by = verts[3 * i1 + 1] - py, bz = verts[3 * i1 + 2] - pz;
        double cx = verts[3 * i2 + 0] - px, cy = verts[3 * i2 + 1] - py, cz = verts[3 * i2 + 2] - pz;
        double la = std::sqrt(ax * ax + ay * ay + az * az);
        double lb = std::sqrt(bx * bx + by * by + bz * bz);
        double lc = std::sqrt(cx * cx + cy * cy + cz * cz);
        if (la < 1e-12 || lb < 1e-12 || lc < 1e-12) continue;

        double bcx = by * cz - bz * cy, bcy = bz * cx - bx * cz, bcz = bx * cy - by * cx;
        double num = ax * bcx + ay * bcy + az * bcz;
        double den = la * lb * lc
                   + (ax * bx + ay * by + az * bz) * lc
                   + (bx * cx + by * cy + bz * cz) * la
                   + (cx * ax + cy * ay + cz * az) * lb;
        if (num == 0.0 && den <= 0.0) continue;
        omega += 2.0 * std::atan2(num, den);
    }
    p->push_result_double(omega / (4.0 * PI_D));
    AU2_ABI_END(p)
}

// ============================================================================
// 4. 0D Persistent Homology (Superlevel-Set LSD Radix Sort + Elder-Rule DSU)
// ============================================================================
void mod_persistence_filter_2d(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* data = static_cast<PIXEL_RGBA*>(p->get_param_data(0));
    int w = param_int(p, 1, 0);
    int h = param_int(p, 2, 0);
    if (!validate_image_ptr_dims(data, w, h)) {
        p->set_error("aul2box_core: invalid buffer for persistence_filter_2d");
        return;
    }
    float min_pers = static_cast<float>(safe_clamp(param_dbl(p, 3, 0.1), 0.0, 255.0, 0.1));
    if (min_pers > 1.0f) min_pers /= 255.0f;

    const size_t N = static_cast<size_t>(w) * static_cast<size_t>(h);
    std::vector<float> field(N);
    std::vector<uint32_t> keys(N), order(N), tmp_order(N);

    for (size_t i = 0; i < N; ++i) {
        float lum = (0.2126f * data[i].r + 0.7152f * data[i].g + 0.0722f * data[i].b) * (1.0f / 255.0f);
        field[i] = lum;
        uint32_t u = 0;
        std::memcpy(&u, &lum, 4);
        // Descending IEEE-754 order-preserving key (invert bits for descending!)
        uint32_t asc = (u >> 31) ? ~u : (u ^ 0x80000000u);
        keys[i] = ~asc;
        order[i] = static_cast<uint32_t>(i);
    }

    // 4-pass 8-bit LSD Radix Sort in O(N)
    for (int shift = 0; shift < 32; shift += 8) {
        uint32_t cnt[256] = {};
        for (size_t i = 0; i < N; ++i) ++cnt[(keys[order[i]] >> shift) & 0xFFu];
        uint32_t off[256], sum = 0;
        for (int b = 0; b < 256; ++b) { off[b] = sum; sum += cnt[b]; }
        for (size_t i = 0; i < N; ++i) {
            uint32_t idx = order[i];
            tmp_order[off[(keys[idx] >> shift) & 0xFFu]++] = idx;
        }
        order.swap(tmp_order);
    }

    // Elder-Rule Union-Find Sweepline (iterative path halving)
    std::vector<int32_t> parent(N, -1);
    std::vector<float> birth(N, 0.0f);
    std::vector<float> clamp_cap(N, 1.0f);
    std::vector<uint8_t> pruned_root(N, 0);
    std::vector<int32_t> merge_parent(N, -1);
    std::vector<float> death_val(N, 0.0f);

    auto uf_find = [&](int32_t x) noexcept -> int32_t {
        while (parent[x] != x) {
            parent[x] = parent[parent[x]];
            x = parent[x];
        }
        return x;
    };

    int kept_peaks = 0, pruned_peaks = 0;
    static constexpr int dx4[4] = {-1, 1, 0, 0};
    static constexpr int dy4[4] = {0, 0, -1, 1};

    for (size_t oi = 0; oi < N; ++oi) {
        int32_t idx = static_cast<int32_t>(order[oi]);
        float val = field[static_cast<size_t>(idx)];
        parent[static_cast<size_t>(idx)] = idx;
        birth[static_cast<size_t>(idx)] = val;

        int px = idx % w;
        int py = idx / w;
        int32_t nbs[4];
        int ncnt = 0;
        for (int d = 0; d < 4; ++d) {
            int nx = px + dx4[d], ny = py + dy4[d];
            if (nx < 0 || nx >= w || ny < 0 || ny >= h) continue;
            int32_t ni = ny * w + nx;
            if (parent[static_cast<size_t>(ni)] < 0) continue;
            int32_t r = uf_find(ni);
            bool dup = false;
            for (int k = 0; k < ncnt; ++k) if (nbs[k] == r) { dup = true; break; }
            if (!dup) nbs[ncnt++] = r;
        }

        if (ncnt == 0) continue;
        // Eldest root: max (birth, -root_idx)
        int32_t elder = nbs[0];
        for (int k = 1; k < ncnt; ++k) {
            float b_k = birth[static_cast<size_t>(nbs[k])];
            float b_e = birth[static_cast<size_t>(elder)];
            if (b_k > b_e || (b_k == b_e && nbs[k] < elder)) elder = nbs[k];
        }

        for (int k = 0; k < ncnt; ++k) {
            int32_t r = nbs[k];
            if (r == elder) continue;
            float pers = birth[static_cast<size_t>(r)] - val;
            if (pers < min_pers) {
                pruned_root[static_cast<size_t>(r)] = 1;
                death_val[static_cast<size_t>(r)] = val;
                ++pruned_peaks;
            } else {
                ++kept_peaks;
            }
            merge_parent[static_cast<size_t>(r)] = elder;
            parent[static_cast<size_t>(r)] = elder;
        }
        parent[static_cast<size_t>(idx)] = elder;
        merge_parent[static_cast<size_t>(idx)] = elder;
    }
    ++kept_peaks; // Global maximum

    // Propagate topological saddle clamp to every pixel belonging to a pruned peak
    std::vector<float> out_lum = field;
    for (size_t oi = N; oi-- > 0;) {
        int32_t idx = static_cast<int32_t>(order[oi]);
        if (pruned_root[static_cast<size_t>(idx)]) {
            clamp_cap[static_cast<size_t>(idx)] = death_val[static_cast<size_t>(idx)];
        } else {
            int32_t mp = merge_parent[static_cast<size_t>(idx)];
            if (mp >= 0 && pruned_root[static_cast<size_t>(mp)]) {
                pruned_root[static_cast<size_t>(idx)] = 1;
                clamp_cap[static_cast<size_t>(idx)] = clamp_cap[static_cast<size_t>(mp)];
            }
        }
        if (pruned_root[static_cast<size_t>(idx)] && out_lum[static_cast<size_t>(idx)] > clamp_cap[static_cast<size_t>(idx)]) {
            out_lum[static_cast<size_t>(idx)] = clamp_cap[static_cast<size_t>(idx)];
        }
    }

    // Apply ratio-preserving luminance suppression in-place
    for (size_t i = 0; i < N; ++i) {
        if (out_lum[i] < field[i] - 1e-5f && field[i] > 1e-5f) {
            float scale = out_lum[i] / field[i];
            data[i].r = static_cast<uint8_t>(std::clamp(static_cast<int>(data[i].r * scale + 0.5f), 0, 255));
            data[i].g = static_cast<uint8_t>(std::clamp(static_cast<int>(data[i].g * scale + 0.5f), 0, 255));
            data[i].b = static_cast<uint8_t>(std::clamp(static_cast<int>(data[i].b * scale + 0.5f), 0, 255));
        }
    }

    LPCSTR tkeys[2] = { "kept_peaks", "pruned_peaks" };
    int tvals[2] = { kept_peaks, pruned_peaks };
    p->push_result_table_int(tkeys, tvals, 2);
    AU2_ABI_END(p)
}

// ============================================================================
// 5. Keenan Crane Heat Method for Geodesic Distance (Log-Scale + 4-Level MG)
// ============================================================================
namespace {

struct MgLevel {
    int w = 0, h = 0;
    double h2 = 1.0;
    std::vector<uint8_t> dom;
    std::vector<uint8_t> pin;
    std::vector<double> u;
    std::vector<double> rhs;
    std::vector<double> res;
};

static void mg_rbgs_smooth(MgLevel& lv, int iters) {
    const int w = lv.w, h = lv.h;
    const double h2 = lv.h2;
    for (int it = 0; it < iters; ++it) {
        for (int parity = 0; parity < 2; ++parity) {
            for (int y = 0; y < h; ++y) {
                const size_t row = static_cast<size_t>(y) * w;
                for (int x = (y + parity) & 1; x < w; x += 2) {
                    size_t idx = row + static_cast<size_t>(x);
                    if (!lv.dom[idx] || lv.pin[idx]) continue;
                    double sum = 0.0;
                    int deg = 0;
                    if (x > 0     && lv.dom[idx - 1]) { sum += lv.u[idx - 1]; ++deg; }
                    if (x + 1 < w && lv.dom[idx + 1]) { sum += lv.u[idx + 1]; ++deg; }
                    if (y > 0     && lv.dom[idx - w]) { sum += lv.u[idx - w]; ++deg; }
                    if (y + 1 < h && lv.dom[idx + w]) { sum += lv.u[idx + w]; ++deg; }
                    if (deg > 0) {
                        // Solving Delta_Omega u = rhs  =>  sum(u_nb) - deg*u = h2*rhs  =>  u = (sum - h2*rhs)/deg
                        lv.u[idx] = (sum - h2 * lv.rhs[idx]) / static_cast<double>(deg);
                    }
                }
            }
        }
    }
}

static void mg_vcycle(std::vector<MgLevel>& lvls, int l) {
    MgLevel& cur = lvls[static_cast<size_t>(l)];
    if (l + 1 >= static_cast<int>(lvls.size())) {
        mg_rbgs_smooth(cur, 40);
        return;
    }

    mg_rbgs_smooth(cur, 3);

    // Compute residual r = rhs - (Delta_Omega u) / h2
    const int w = cur.w, h = cur.h;
    const double inv_h2 = 1.0 / cur.h2;
    std::fill(cur.res.begin(), cur.res.end(), 0.0);
    for (int y = 0; y < h; ++y) {
        const size_t row = static_cast<size_t>(y) * w;
        for (int x = 0; x < w; ++x) {
            size_t idx = row + static_cast<size_t>(x);
            if (!cur.dom[idx] || cur.pin[idx]) continue;
            double sum = 0.0;
            int deg = 0;
            if (x > 0     && cur.dom[idx - 1]) { sum += cur.u[idx - 1]; ++deg; }
            if (x + 1 < w && cur.dom[idx + 1]) { sum += cur.u[idx + 1]; ++deg; }
            if (y > 0     && cur.dom[idx - w]) { sum += cur.u[idx - w]; ++deg; }
            if (y + 1 < h && cur.dom[idx + w]) { sum += cur.u[idx + w]; ++deg; }
            if (deg > 0) {
                double lap = (sum - static_cast<double>(deg) * cur.u[idx]) * inv_h2;
                cur.res[idx] = cur.rhs[idx] - lap;
            }
        }
    }

    // Mask-aware Restriction to coarse level l+1
    MgLevel& nxt = lvls[static_cast<size_t>(l + 1)];
    std::fill(nxt.u.begin(), nxt.u.end(), 0.0);
    std::fill(nxt.rhs.begin(), nxt.rhs.end(), 0.0);
    for (int cy = 0; cy < nxt.h; ++cy) {
        for (int cx = 0; cx < nxt.w; ++cx) {
            size_t cidx = static_cast<size_t>(cy) * nxt.w + static_cast<size_t>(cx);
            if (!nxt.dom[cidx] || nxt.pin[cidx]) continue;
            double rsum = 0.0;
            int cnt = 0;
            for (int dy = 0; dy < 2; ++dy) {
                int fy = std::min(h - 1, cy * 2 + dy);
                for (int dx = 0; dx < 2; ++dx) {
                    int fx = std::min(w - 1, cx * 2 + dx);
                    size_t fidx = static_cast<size_t>(fy) * w + static_cast<size_t>(fx);
                    if (cur.dom[fidx] && !cur.pin[fidx]) {
                        rsum += cur.res[fidx];
                        ++cnt;
                    }
                }
            }
            if (cnt > 0) nxt.rhs[cidx] = rsum / static_cast<double>(cnt);
        }
    }

    mg_vcycle(lvls, l + 1);

    // Mask-aware Prolongation back to level l
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            size_t fidx = static_cast<size_t>(y) * w + static_cast<size_t>(x);
            if (!cur.dom[fidx] || cur.pin[fidx]) continue;
            double fx = (static_cast<double>(x) + 0.5) * 0.5 - 0.5;
            double fy = (static_cast<double>(y) + 0.5) * 0.5 - 0.5;
            int x0 = std::clamp(static_cast<int>(std::floor(fx)), 0, nxt.w - 1);
            int y0 = std::clamp(static_cast<int>(std::floor(fy)), 0, nxt.h - 1);
            int x1 = std::min(nxt.w - 1, x0 + 1);
            int y1 = std::min(nxt.h - 1, y0 + 1);
            double tx = std::clamp(fx - x0, 0.0, 1.0);
            double ty = std::clamp(fy - y0, 0.0, 1.0);
            double ws[4] = { (1.0 - tx) * (1.0 - ty), tx * (1.0 - ty), (1.0 - tx) * ty, tx * ty };
            size_t ids[4] = {
                static_cast<size_t>(y0) * nxt.w + x0, static_cast<size_t>(y0) * nxt.w + x1,
                static_cast<size_t>(y1) * nxt.w + x0, static_cast<size_t>(y1) * nxt.w + x1
            };
            double corr = 0.0, wsum = 0.0;
            for (int k = 0; k < 4; ++k) {
                if (nxt.dom[ids[k]]) { corr += ws[k] * nxt.u[ids[k]]; wsum += ws[k]; }
            }
            if (wsum > 1e-9) cur.u[fidx] += corr / wsum;
        }
    }

    mg_rbgs_smooth(cur, 3);
}

}

void mod_geodesic_heat_2d(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* mask_ptr = static_cast<const PIXEL_RGBA*>(p->get_param_data(0));
    int sx = param_int(p, 1, 0);
    int sy = param_int(p, 2, 0);
    int w  = param_int(p, 3, 0);
    int h  = param_int(p, 4, 0);
    void* out_raw = p->get_param_data(5);
    bool out_raw_float = param_bool(p, 6, false);

    if (!validate_image_dims(w, h) || !out_raw) {
        p->set_error("aul2box_core: invalid args for geodesic_heat_2d");
        return;
    }
    const size_t N = static_cast<size_t>(w) * static_cast<size_t>(h);
    std::vector<uint8_t> dom(N, 1);
    if (mask_ptr) {
        size_t active = 0;
        for (size_t i = 0; i < N; ++i) {
            dom[i] = (mask_ptr[i].a > 16) ? 1 : 0;
            active += dom[i];
        }
        if (active == 0) std::fill(dom.begin(), dom.end(), 1);
    }

    sx = std::clamp(sx, 0, w - 1);
    sy = std::clamp(sy, 0, h - 1);
    size_t seed_idx = static_cast<size_t>(sy) * w + static_cast<size_t>(sx);
    if (!dom[seed_idx]) {
        int64_t best_d2 = INT64_MAX;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                size_t idx = static_cast<size_t>(y) * w + static_cast<size_t>(x);
                if (!dom[idx]) continue;
                int64_t d2 = int64_t(x - sx) * (x - sx) + int64_t(y - sy) * (y - sy);
                if (d2 < best_d2) { best_d2 = d2; seed_idx = idx; }
            }
        }
    }

    // Step 1: Implicit Backward-Euler Heat Flow (I - dt * Delta_Omega) u = u_prev in double
    const int max_dim = std::max(w, h);
    const double t_heat = std::max(4.0, 0.002 * static_cast<double>(max_dim) * static_cast<double>(max_dim));
    std::vector<double> heat(N, 0.0);
    heat[seed_idx] = 1.0;

    const int heat_steps = 4;
    const int heat_sweeps = std::clamp(max_dim / 2, 32, 64);
    const double dt_h = t_heat / static_cast<double>(heat_steps);
    std::vector<double> rhs_h(N, 0.0);
    for (int hs = 0; hs < heat_steps; ++hs) {
        rhs_h = heat;
        for (int it = 0; it < heat_sweeps; ++it) {
            for (int parity = 0; parity < 2; ++parity) {
                for (int y = 0; y < h; ++y) {
                    size_t row = static_cast<size_t>(y) * w;
                    for (int x = (y + parity) & 1; x < w; x += 2) {
                        size_t idx = row + static_cast<size_t>(x);
                        if (!dom[idx]) continue;
                        double sum = 0.0;
                        int deg = 0;
                        if (x > 0     && dom[idx - 1]) { sum += heat[idx - 1]; ++deg; }
                        if (x + 1 < w && dom[idx + 1]) { sum += heat[idx + 1]; ++deg; }
                        if (y > 0     && dom[idx - w]) { sum += heat[idx - w]; ++deg; }
                        if (y + 1 < h && dom[idx + w]) { sum += heat[idx + w]; ++deg; }
                        heat[idx] = (rhs_h[idx] + dt_h * sum) / (1.0 + dt_h * static_cast<double>(deg));
                    }
                }
            }
        }
    }

    // Step 2: Staggered MAC Face Log-Heat Gradient X = -grad(ln(u)) / ||grad(ln(u))||
    std::vector<uint8_t> reach(N, 0);
    std::vector<double> log_u(N, -700.0);
    for (size_t i = 0; i < N; ++i) {
        if (dom[i] && heat[i] > 1e-300) {
            reach[i] = 1;
            log_u[i] = std::log(heat[i]);
        }
    }

    // Cell-centered derivatives for perpendicular face interpolation
    std::vector<double> cgx(N, 0.0), cgy(N, 0.0);
    for (int y = 0; y < h; ++y) {
        size_t row = static_cast<size_t>(y) * w;
        for (int x = 0; x < w; ++x) {
            size_t idx = row + static_cast<size_t>(x);
            if (!reach[idx]) continue;
            bool l_ok = (x > 0     && reach[idx - 1]);
            bool r_ok = (x + 1 < w && reach[idx + 1]);
            bool u_ok = (y > 0     && reach[idx - w]);
            bool d_ok = (y + 1 < h && reach[idx + w]);
            if (l_ok && r_ok) cgx[idx] = 0.5 * (log_u[idx + 1] - log_u[idx - 1]);
            else if (r_ok)    cgx[idx] = log_u[idx + 1] - log_u[idx];
            else if (l_ok)    cgx[idx] = log_u[idx] - log_u[idx - 1];
            if (u_ok && d_ok) cgy[idx] = 0.5 * (log_u[idx + w] - log_u[idx - w]);
            else if (d_ok)    cgy[idx] = log_u[idx + w] - log_u[idx];
            else if (u_ok)    cgy[idx] = log_u[idx] - log_u[idx - w];
        }
    }

    // Exact conservative MAC face fluxes -> div_Omega(X)
    std::vector<double> div_x(N, 0.0);
    for (int y = 0; y < h; ++y) {
        size_t row = static_cast<size_t>(y) * w;
        for (int x = 0; x + 1 < w; ++x) {
            size_t i0 = row + static_cast<size_t>(x);
            size_t i1 = i0 + 1;
            if (!reach[i0] || !reach[i1]) continue;
            double gx = log_u[i1] - log_u[i0];
            double gy = 0.5 * (cgy[i0] + cgy[i1]);
            double norm = std::hypot(gx, gy);
            if (norm > 1e-15) {
                double fx = -gx / norm;
                div_x[i0] += fx;
                div_x[i1] -= fx;
            }
        }
    }
    for (int y = 0; y + 1 < h; ++y) {
        size_t row = static_cast<size_t>(y) * w;
        for (int x = 0; x < w; ++x) {
            size_t i0 = row + static_cast<size_t>(x);
            size_t i1 = i0 + static_cast<size_t>(w);
            if (!reach[i0] || !reach[i1]) continue;
            double gy = log_u[i1] - log_u[i0];
            double gx = 0.5 * (cgx[i0] + cgx[i1]);
            double norm = std::hypot(gx, gy);
            if (norm > 1e-15) {
                double fy = -gy / norm;
                div_x[i0] += fy;
                div_x[i1] -= fy;
            }
        }
    }

    // Step 3: Obstacle-Safe 4-Level Multigrid V-Cycle for Pure Neumann Delta_Omega phi = div_Omega(X)
    std::vector<MgLevel> lvls;
    MgLevel base;
    base.w = w; base.h = h; base.h2 = 1.0;
    base.dom = reach;
    base.pin.assign(N, 0);
    base.u.assign(N, 0.0);
    base.rhs = std::move(div_x);
    base.res.assign(N, 0.0);
    lvls.push_back(std::move(base));

    for (int l = 1; l < 4; ++l) {
        const MgLevel& prev = lvls.back();
        if (prev.w < 8 || prev.h < 8) break;
        MgLevel nxt;
        nxt.w = (prev.w + 1) / 2;
        nxt.h = (prev.h + 1) / 2;
        nxt.h2 = prev.h2 * 4.0;
        size_t cn = static_cast<size_t>(nxt.w) * static_cast<size_t>(nxt.h);
        nxt.dom.assign(cn, 0);
        nxt.pin.assign(cn, 0);
        nxt.u.assign(cn, 0.0);
        nxt.rhs.assign(cn, 0.0);
        nxt.res.assign(cn, 0.0);
        for (int cy = 0; cy < nxt.h; ++cy) {
            for (int cx = 0; cx < nxt.w; ++cx) {
                size_t cidx = static_cast<size_t>(cy) * nxt.w + static_cast<size_t>(cx);
                // Strict intersection: coarse cell active ONLY if ALL fine children are active (zero wall leakage!)
                bool all_in = true;
                for (int dy = 0; dy < 2; ++dy) {
                    int fy = std::min(prev.h - 1, cy * 2 + dy);
                    for (int dx = 0; dx < 2; ++dx) {
                        int fx = std::min(prev.w - 1, cx * 2 + dx);
                        if (!prev.dom[static_cast<size_t>(fy) * prev.w + static_cast<size_t>(fx)]) {
                            all_in = false;
                        }
                    }
                }
                nxt.dom[cidx] = all_in ? 1 : 0;
            }
        }
        lvls.push_back(std::move(nxt));
    }

    for (int vc = 0; vc < 12; ++vc) {
        mg_vcycle(lvls, 0);
        double shift = lvls[0].u[seed_idx];
        for (size_t i = 0; i < N; ++i) {
            if (reach[i]) lvls[0].u[i] -= shift;
        }
    }
    mg_rbgs_smooth(lvls[0], 16);
    {
        double shift = lvls[0].u[seed_idx];
        for (size_t i = 0; i < N; ++i) {
            if (reach[i]) lvls[0].u[i] -= shift;
        }
    }

    const auto& phi = lvls[0].u;
    double max_d = 0.0;
    for (size_t i = 0; i < N; ++i) {
        if (reach[i] && std::isfinite(phi[i]) && phi[i] > max_d) max_d = phi[i];
    }

    if (out_raw_float) {
        auto* out_f = static_cast<float*>(out_raw);
        for (size_t i = 0; i < N; ++i) {
            if (!reach[i]) out_f[i] = -1.0f;
            else out_f[i] = static_cast<float>(std::max(0.0, phi[i]));
        }
    } else {
        auto* out_rgba = static_cast<PIXEL_RGBA*>(out_raw);
        double inv_max = (max_d > 1e-9) ? (1.0 / max_d) : 0.0;
        for (size_t i = 0; i < N; ++i) {
            if (!reach[i]) {
                out_rgba[i] = {0, 0, 0, 0};
            } else {
                uint8_t v = float_to_u8(static_cast<float>(std::max(0.0, phi[i]) * inv_max));
                out_rgba[i] = {v, v, v, 255};
            }
        }
    }

    p->push_result_double(max_d);
    AU2_ABI_END(p)
}

// ============================================================================
// 6. Hodge-Helmholtz 2D Spectral Decomposition (Packed-Complex Single-FFT)
// ============================================================================
namespace {

struct HelmholtzHolder {
    std::vector<double> div_free_x, div_free_y, curl_free_x, curl_free_y;
};

static void helmholtz_gc(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    if (p && p->userdata) delete static_cast<HelmholtzHolder*>(p->userdata);
    AU2_ABI_END(p)
}

static void helmholtz_index(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* h = p ? static_cast<HelmholtzHolder*>(p->userdata) : nullptr;
    if (!h || p->get_param_num() < 2) return;
    const char* k = p->get_param_string ? p->get_param_string(1) : nullptr;
    if (!k) return;
    if (std::strcmp(k, "div_free_x") == 0)       p->push_result_array_double(h->div_free_x.data(), static_cast<int>(h->div_free_x.size()));
    else if (std::strcmp(k, "div_free_y") == 0)  p->push_result_array_double(h->div_free_y.data(), static_cast<int>(h->div_free_y.size()));
    else if (std::strcmp(k, "curl_free_x") == 0) p->push_result_array_double(h->curl_free_x.data(), static_cast<int>(h->curl_free_x.size()));
    else if (std::strcmp(k, "curl_free_y") == 0) p->push_result_array_double(h->curl_free_y.data(), static_cast<int>(h->curl_free_y.size()));
    AU2_ABI_END(p)
}

static META_METHOD_FUNCTION g_helmholtz_meta[] = {
    { "__index", helmholtz_index },
    { "__gc",    helmholtz_gc },
    { nullptr,   nullptr }
};

static void fft2d_inplace(std::vector<float>& re, std::vector<float>& im, int nw, int nh, bool inverse) {
    g_pool.parallel_for(nh, 8, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            fft_radix2_inplace(re.data() + static_cast<size_t>(y) * nw,
                               im.data() + static_cast<size_t>(y) * nw, nw, inverse);
        }
    });
    g_pool.parallel_for(nw, 8, [&](int x0, int x1) {
        std::vector<float> cr(static_cast<size_t>(nh)), ci(static_cast<size_t>(nh));
        for (int x = x0; x < x1; ++x) {
            for (int y = 0; y < nh; ++y) {
                cr[y] = re[static_cast<size_t>(y) * nw + x];
                ci[y] = im[static_cast<size_t>(y) * nw + x];
            }
            fft_radix2_inplace(cr.data(), ci.data(), nh, inverse);
            for (int y = 0; y < nh; ++y) {
                re[static_cast<size_t>(y) * nw + x] = cr[y];
                im[static_cast<size_t>(y) * nw + x] = ci[y];
            }
        }
    });
}

}

void mod_helmholtz_decompose_2d(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto vx = param_array_doubles(p, 0, 4194304);
    auto vy = param_array_doubles(p, 1, 4194304);
    int w = param_int(p, 2, 0);
    int h = param_int(p, 3, 0);
    if (w <= 0 || h <= 0 || w > 2048 || h > 2048 ||
        vx.size() < static_cast<size_t>(w) * h || vy.size() < static_cast<size_t>(w) * h) {
        p->set_error("aul2box_core: helmholtz_decompose_2d invalid dimensions or array lengths");
        return;
    }

    int nw = 1, nh = 1;
    while (nw < w) nw <<= 1;
    while (nh < h) nh <<= 1;
    const size_t N2 = static_cast<size_t>(nw) * static_cast<size_t>(nh);

    // Packed-complex single-FFT trick: Z = Fx + i * Fy
    std::vector<float> zr(N2, 0.0f), zi(N2, 0.0f);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            size_t si = static_cast<size_t>(y) * w + x;
            size_t di = static_cast<size_t>(y) * nw + x;
            zr[di] = static_cast<float>(vx[si]);
            zi[di] = static_cast<float>(vy[si]);
        }
    }

    fft2d_inplace(zr, zi, nw, nh, false);

    // Conjugate-symmetry unpack -> spectral projection onto centered discrete wavevector
    std::vector<float> cr(N2, 0.0f), ci(N2, 0.0f);
    std::vector<float> sin_x(nw), sin_y(nh);
    for (int mx = 0; mx < nw; ++mx) sin_x[mx] = static_cast<float>(std::sin(TAU_D * mx / nw));
    for (int my = 0; my < nh; ++my) sin_y[my] = static_cast<float>(std::sin(TAU_D * my / nh));

    for (int my = 0; my < nh; ++my) {
        int my_neg = (nh - my) & (nh - 1);
        float ky = sin_y[my];
        for (int mx = 0; mx < nw; ++mx) {
            int mx_neg = (nw - mx) & (nw - 1);
            size_t i_pos = static_cast<size_t>(my) * nw + mx;
            size_t i_neg = static_cast<size_t>(my_neg) * nw + mx_neg;

            // Unpack hat_Fx = 0.5*(Z(k) + conj(Z(-k))), hat_Fy = -0.5i*(Z(k) - conj(Z(-k)))
            float fx_r =  0.5f * (zr[i_pos] + zr[i_neg]);
            float fx_i =  0.5f * (zi[i_pos] - zi[i_neg]);
            float fy_r =  0.5f * (zi[i_pos] + zi[i_neg]);
            float fy_i = -0.5f * (zr[i_pos] - zr[i_neg]);

            float kx = sin_x[mx];
            float k2 = kx * kx + ky * ky;
            float dfx_r = fx_r, dfx_i = fx_i, dfy_r = fy_r, dfy_i = fy_i;
            if (k2 > 1e-12f) {
                float dot_r = (kx * fx_r + ky * fy_r) / k2;
                float dot_i = (kx * fx_i + ky * fy_i) / k2;
                dfx_r = fx_r - dot_r * kx;
                dfx_i = fx_i - dot_i * kx;
                dfy_r = fy_r - dot_r * ky;
                dfy_i = fy_i - dot_i * ky;
            }
            // Pack div_free back into Z_div = hat_dfx + i * hat_dfy
            cr[i_pos] = dfx_r - dfy_i;
            ci[i_pos] = dfx_i + dfy_r;
        }
    }

    fft2d_inplace(cr, ci, nw, nh, true);

    const size_t Nout = static_cast<size_t>(w) * static_cast<size_t>(h);
    auto holder = std::make_unique<HelmholtzHolder>();
    holder->div_free_x.resize(Nout);
    holder->div_free_y.resize(Nout);
    holder->curl_free_x.resize(Nout);
    holder->curl_free_y.resize(Nout);

    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            size_t si = static_cast<size_t>(y) * w + x;
            size_t di = static_cast<size_t>(y) * nw + x;
            double dfx = static_cast<double>(cr[di]);
            double dfy = static_cast<double>(ci[di]);
            holder->div_free_x[si]  = dfx;
            holder->div_free_y[si]  = dfy;
            holder->curl_free_x[si] = vx[si] - dfx;
            holder->curl_free_y[si] = vy[si] - dfy;
        }
    }

    if (host_has_meta_table(p)) {
        p->push_result_meta_table(g_helmholtz_meta, holder.release());
    } else {
        p->push_result_array_double(holder->div_free_x.data(),  static_cast<int>(Nout));
        p->push_result_array_double(holder->div_free_y.data(),  static_cast<int>(Nout));
        p->push_result_array_double(holder->curl_free_x.data(), static_cast<int>(Nout));
        p->push_result_array_double(holder->curl_free_y.data(), static_cast<int>(Nout));
    }
    AU2_ABI_END(p)
}

// ============================================================================
// 7. Screened Poisson Exact 2D DCT-II Seamless Cloning (Makhoul + Bluestein)
// ============================================================================
namespace {

// Bluestein arbitrary-length complex FFT in O(N log N) using our AVX2 fft_radix2_inplace!
struct BluesteinPlan {
    int n = 0;
    int m = 0;
    bool is_pow2 = false;
    std::vector<float> chirp_re, chirp_im;
    std::vector<float> b_re, b_im;

    void init(int len) {
        n = len;
        is_pow2 = (n > 0) && ((n & (n - 1)) == 0);
        if (is_pow2 || n <= 1) return;
        m = 1;
        while (m < 2 * n - 1) m <<= 1;
        chirp_re.resize(static_cast<size_t>(n));
        chirp_im.resize(static_cast<size_t>(n));
        b_re.assign(static_cast<size_t>(m), 0.0f);
        b_im.assign(static_cast<size_t>(m), 0.0f);
        for (int k = 0; k < n; ++k) {
            double ang = PI_D * static_cast<double>((static_cast<int64_t>(k) * k) % (2LL * n)) / static_cast<double>(n);
            float c = static_cast<float>(std::cos(ang));
            float s = static_cast<float>(std::sin(ang));
            chirp_re[k] = c;
            chirp_im[k] = -s;
            b_re[k] = c;
            b_im[k] = s;
            if (k > 0) {
                b_re[static_cast<size_t>(m - k)] = c;
                b_im[static_cast<size_t>(m - k)] = s;
            }
        }
        fft_radix2_inplace(b_re.data(), b_im.data(), m, false);
    }

    void execute(float* re, float* im, bool inverse,
                 std::vector<float>& ar, std::vector<float>& ai) const {
        if (n <= 1) return;
        if (is_pow2) {
            fft_radix2_inplace(re, im, n, inverse);
            return;
        }
        if (inverse) {
            for (int i = 0; i < n; ++i) im[i] = -im[i];
        }
        ar.assign(static_cast<size_t>(m), 0.0f);
        ai.assign(static_cast<size_t>(m), 0.0f);
        for (int k = 0; k < n; ++k) {
            ar[k] = re[k] * chirp_re[k] - im[k] * chirp_im[k];
            ai[k] = re[k] * chirp_im[k] + im[k] * chirp_re[k];
        }
        fft_radix2_inplace(ar.data(), ai.data(), m, false);
        for (int k = 0; k < m; ++k) {
            float rr = ar[k] * b_re[k] - ai[k] * b_im[k];
            float ii = ar[k] * b_im[k] + ai[k] * b_re[k];
            ar[k] = rr; ai[k] = ii;
        }
        fft_radix2_inplace(ar.data(), ai.data(), m, true);
        float scale = inverse ? (1.0f / static_cast<float>(n)) : 1.0f;
        for (int k = 0; k < n; ++k) {
            float rr = ar[k] * chirp_re[k] - ai[k] * chirp_im[k];
            float ii = ar[k] * chirp_im[k] + ai[k] * chirp_re[k];
            re[k] = rr * scale;
            im[k] = (inverse ? -ii : ii) * scale;
        }
    }
};

struct Dct2Plan {
    int n = 0;
    BluesteinPlan fft;
    std::vector<float> tw_re, tw_im;

    void init(int len) {
        n = len;
        fft.init(len);
        tw_re.resize(static_cast<size_t>(n));
        tw_im.resize(static_cast<size_t>(n));
        for (int k = 0; k < n; ++k) {
            double ang = -PI_D * static_cast<double>(k) / (2.0 * static_cast<double>(n));
            tw_re[k] = static_cast<float>(std::cos(ang));
            tw_im[k] = static_cast<float>(std::sin(ang));
        }
    }

    // Makhoul O(N log N) Type-II DCT: C[k] = sum_{i=0}^{N-1} x[i] cos(pi*k*(i+0.5)/N)
    void forward(float* x, std::vector<float>& re, std::vector<float>& im,
                 std::vector<float>& ar, std::vector<float>& ai) const {
        if (n <= 1) return;
        re.resize(static_cast<size_t>(n));
        im.assign(static_cast<size_t>(n), 0.0f);
        int half = (n + 1) / 2;
        for (int i = 0; i < half; ++i) re[i] = x[2 * i];
        for (int i = 0; i < n / 2; ++i) re[n - 1 - i] = x[2 * i + 1];
        fft.execute(re.data(), im.data(), false, ar, ai);
        for (int k = 0; k < n; ++k) {
            x[k] = re[k] * tw_re[k] - im[k] * tw_im[k];
        }
    }

    // Exact inverse of forward(): x[i] = (1/N)*(C[0] + 2*sum_{k=1}^{N-1} C[k] cos(pi*k*(i+0.5)/N))
    void inverse(float* c, std::vector<float>& re, std::vector<float>& im,
                 std::vector<float>& ar, std::vector<float>& ai) const {
        if (n <= 1) return;
        re.resize(static_cast<size_t>(n));
        im.resize(static_cast<size_t>(n));
        re[0] = c[0];
        im[0] = 0.0f;
        for (int k = 1; k < n; ++k) {
            // Multiply by 2 * exp(+i * pi * k / (2N)) = 2 * (tw_re - i * tw_im)
            re[k] =  2.0f * c[k] * tw_re[k];
            im[k] = -2.0f * c[k] * tw_im[k];
        }
        fft.execute(re.data(), im.data(), true, ar, ai);
        int half = (n + 1) / 2;
        for (int i = 0; i < half; ++i) c[2 * i] = re[i];
        for (int i = 0; i < n / 2; ++i) c[2 * i + 1] = re[n - 1 - i];
    }
};

static void dct2d_exec(std::vector<float>& grid, int w, int h,
                       const Dct2Plan& px, const Dct2Plan& py, bool inv) {
    g_pool.parallel_for(h, 8, [&](int y0, int y1) {
        std::vector<float> re, im, ar, ai;
        for (int y = y0; y < y1; ++y) {
            float* row = grid.data() + static_cast<size_t>(y) * w;
            if (inv) px.inverse(row, re, im, ar, ai);
            else     px.forward(row, re, im, ar, ai);
        }
    });
    g_pool.parallel_for(w, 8, [&](int x0, int x1) {
        std::vector<float> col(static_cast<size_t>(h)), re, im, ar, ai;
        for (int x = x0; x < x1; ++x) {
            for (int y = 0; y < h; ++y) col[y] = grid[static_cast<size_t>(y) * w + x];
            if (inv) py.inverse(col.data(), re, im, ar, ai);
            else     py.forward(col.data(), re, im, ar, ai);
            for (int y = 0; y < h; ++y) grid[static_cast<size_t>(y) * w + x] = col[y];
        }
    });
}

}

void fft2d_arbitrary_inplace(float* re, float* im, int w, int h, bool inverse) {
    if (!re || !im || w <= 0 || h <= 0) return;
    BluesteinPlan px, py;
    px.init(w);
    py.init(h);
    g_pool.parallel_for(h, 8, [&](int y0, int y1) {
        std::vector<float> ar, ai;
        for (int y = y0; y < y1; ++y) {
            px.execute(re + static_cast<size_t>(y) * w,
                       im + static_cast<size_t>(y) * w, inverse, ar, ai);
        }
    });
    g_pool.parallel_for(w, 8, [&](int x0, int x1) {
        std::vector<float> cr(static_cast<size_t>(h)), ci(static_cast<size_t>(h)), ar, ai;
        for (int x = x0; x < x1; ++x) {
            for (int y = 0; y < h; ++y) {
                cr[static_cast<size_t>(y)] = re[static_cast<size_t>(y) * w + x];
                ci[static_cast<size_t>(y)] = im[static_cast<size_t>(y) * w + x];
            }
            py.execute(cr.data(), ci.data(), inverse, ar, ai);
            for (int y = 0; y < h; ++y) {
                re[static_cast<size_t>(y) * w + x] = cr[static_cast<size_t>(y)];
                im[static_cast<size_t>(y) * w + x] = ci[static_cast<size_t>(y)];
            }
        }
    });
}

void mod_poisson_blend_2d(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* src = static_cast<const PIXEL_RGBA*>(p->get_param_data(0));
    auto* dst = static_cast<PIXEL_RGBA*>(p->get_param_data(1));
    auto* mask = static_cast<const PIXEL_RGBA*>(p->get_param_data(2));
    int w = param_int(p, 3, 0);
    int h = param_int(p, 4, 0);
    if (!validate_image_ptr_dims(src, w, h) || !validate_image_ptr_dims(dst, w, h)) {
        p->set_error("aul2box_core: invalid buffers for poisson_blend_2d");
        return;
    }
    double screen_alpha = safe_clamp(param_dbl(p, 5, 0.002), 1e-5, 100.0, 0.002);

    const size_t N = static_cast<size_t>(w) * static_cast<size_t>(h);
    std::vector<float> m_w(N, 0.0f);
    for (size_t i = 0; i < N; ++i) {
        if (mask) {
            float lum = (0.2126f * mask[i].r + 0.7152f * mask[i].g + 0.0722f * mask[i].b) * (1.0f / 255.0f);
            float ma  = mask[i].a * (1.0f / 255.0f);
            m_w[i] = std::clamp(lum * ma, 0.0f, 1.0f);
        } else {
            m_w[i] = src[i].a * (1.0f / 255.0f);
        }
    }

    Dct2Plan plan_x, plan_y;
    plan_x.init(w);
    plan_y.init(h);

    std::vector<float> eig_x(w), eig_y(h);
    for (int i = 0; i < w; ++i) {
        double s = std::sin(PI_D * static_cast<double>(i) / (2.0 * static_cast<double>(w)));
        eig_x[i] = static_cast<float>(4.0 * s * s);
    }
    for (int j = 0; j < h; ++j) {
        double s = std::sin(PI_D * static_cast<double>(j) / (2.0 * static_cast<double>(h)));
        eig_y[j] = static_cast<float>(4.0 * s * s);
    }

    const float lam = static_cast<float>(screen_alpha);
    std::vector<float> rhs(N), src_c(N), dst_c(N);

    for (int ch = 0; ch < 3; ++ch) {
        for (size_t i = 0; i < N; ++i) {
            src_c[i] = reinterpret_cast<const uint8_t*>(&src[i])[ch] * (1.0f / 255.0f);
            dst_c[i] = reinterpret_cast<const uint8_t*>(&dst[i])[ch] * (1.0f / 255.0f);
        }

        // Exact Neumann Screened Poisson RHS: f = lam * dst - div(g)
        // where edge gradient g = m_edge * grad(src) + (1 - m_edge) * grad(dst)
        std::fill(rhs.begin(), rhs.end(), 0.0f);
        for (int y = 0; y < h; ++y) {
            size_t row = static_cast<size_t>(y) * w;
            for (int x = 0; x < w; ++x) {
                size_t idx = row + static_cast<size_t>(x);
                float acc = lam * dst_c[idx];
                if (x + 1 < w) {
                    float me = 0.5f * (m_w[idx] + m_w[idx + 1]);
                    float gx = me * (src_c[idx + 1] - src_c[idx]) + (1.0f - me) * (dst_c[idx + 1] - dst_c[idx]);
                    acc -= gx;
                }
                if (x > 0) {
                    float me = 0.5f * (m_w[idx - 1] + m_w[idx]);
                    float gx = me * (src_c[idx] - src_c[idx - 1]) + (1.0f - me) * (dst_c[idx] - dst_c[idx - 1]);
                    acc += gx;
                }
                if (y + 1 < h) {
                    float me = 0.5f * (m_w[idx] + m_w[idx + w]);
                    float gy = me * (src_c[idx + w] - src_c[idx]) + (1.0f - me) * (dst_c[idx + w] - dst_c[idx]);
                    acc -= gy;
                }
                if (y > 0) {
                    float me = 0.5f * (m_w[idx - w] + m_w[idx]);
                    float gy = me * (src_c[idx] - src_c[idx - w]) + (1.0f - me) * (dst_c[idx] - dst_c[idx - w]);
                    acc += gy;
                }
                rhs[idx] = acc;
            }
        }

        dct2d_exec(rhs, w, h, plan_x, plan_y, false);

        for (int y = 0; y < h; ++y) {
            float ey = eig_y[y];
            size_t row = static_cast<size_t>(y) * w;
            for (int x = 0; x < w; ++x) {
                rhs[row + static_cast<size_t>(x)] /= (lam + eig_x[x] + ey);
            }
        }

        dct2d_exec(rhs, w, h, plan_x, plan_y, true);

        for (size_t i = 0; i < N; ++i) {
            float u = rhs[i];
            float blended = dst_c[i] + m_w[i] * (u - dst_c[i]);
            reinterpret_cast<uint8_t*>(&dst[i])[ch] = float_to_u8(blended);
        }
    }

    p->push_result_boolean(true);
    AU2_ABI_END(p)
}

}
