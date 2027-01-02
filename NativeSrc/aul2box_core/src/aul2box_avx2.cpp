// Isolated /arch:AVX2 translation unit — ZERO shared STL/template COMDATs to prevent VEX leakage into SSE2 TUs.
#include <immintrin.h>
#include <cmath>
#include <cstdint>
#include <cstddef>

#include "aul2box_common.hpp"

namespace sgfx {
namespace {

static inline float avx_clamp_f(float v, float lo, float hi) noexcept {
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline uint8_t avx_f2u8(float v) noexcept {
    if (!(v == v)) v = 0.0f;
    v = avx_clamp_f(v, 0.0f, 1.0f);
    return static_cast<uint8_t>(v * 255.0f + 0.5f);
}

static inline float avx_lin_to_srgb(float c) noexcept {
    if (!(c == c) || c <= 0.0f) return 0.0f;
    if (c >= 1.0f) return 1.0f;
    return (c <= 0.0031308f) ? (12.92f * c) : (1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f);
}

static inline float avx_srgb_to_lin(float c) noexcept {
    if (!(c == c) || c <= 0.0f) return 0.0f;
    return (c <= 0.04045f) ? (c / 12.92f) : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

static inline __m256i avx2_hash2(__m256i ix, __m256i iy, __m256i seed) noexcept {
    __m256i h = _mm256_xor_si256(seed, _mm256_mullo_epi32(ix, _mm256_set1_epi32(0x27D4EB2Du)));
    h = _mm256_xor_si256(h, _mm256_mullo_epi32(iy, _mm256_set1_epi32(0x165667B1u)));
    h = _mm256_xor_si256(h, _mm256_srli_epi32(h, 15));
    h = _mm256_mullo_epi32(h, _mm256_set1_epi32(0x85EBCA6Bu));
    h = _mm256_xor_si256(h, _mm256_srli_epi32(h, 13));
    h = _mm256_mullo_epi32(h, _mm256_set1_epi32(0xC2B2AE35u));
    h = _mm256_xor_si256(h, _mm256_srli_epi32(h, 16));
    return h;
}

static inline __m256i avx2_hash3(__m256i ix, __m256i iy, __m256i iz, __m256i seed) noexcept {
    __m256i h = _mm256_xor_si256(seed, _mm256_mullo_epi32(ix, _mm256_set1_epi32(0x27D4EB2Du)));
    h = _mm256_xor_si256(h, _mm256_mullo_epi32(iy, _mm256_set1_epi32(0x165667B1u)));
    h = _mm256_xor_si256(h, _mm256_mullo_epi32(iz, _mm256_set1_epi32(0x9E3779B9u)));
    h = _mm256_xor_si256(h, _mm256_srli_epi32(h, 15));
    h = _mm256_mullo_epi32(h, _mm256_set1_epi32(0x85EBCA6Bu));
    h = _mm256_xor_si256(h, _mm256_srli_epi32(h, 13));
    h = _mm256_mullo_epi32(h, _mm256_set1_epi32(0xC2B2AE35u));
    h = _mm256_xor_si256(h, _mm256_srli_epi32(h, 16));
    return h;
}

alignas(64) static constexpr float G2_X[16] = {
     1.00000000f,  0.92387953f,  0.70710678f,  0.38268343f,
     0.00000000f, -0.38268343f, -0.70710678f, -0.92387953f,
    -1.00000000f, -0.92387953f, -0.70710678f, -0.38268343f,
     0.00000000f,  0.38268343f,  0.70710678f,  0.92387953f
};
alignas(64) static constexpr float G2_Y[16] = {
     0.00000000f,  0.38268343f,  0.70710678f,  0.92387953f,
     1.00000000f,  0.92387953f,  0.70710678f,  0.38268343f,
     0.00000000f, -0.38268343f, -0.70710678f, -0.92387953f,
    -1.00000000f, -0.92387953f, -0.70710678f, -0.38268343f
};

alignas(64) static constexpr float G3_X[16] = {
     0.70710678f, -0.70710678f,  0.70710678f, -0.70710678f,
     0.70710678f, -0.70710678f,  0.70710678f, -0.70710678f,
     0.00000000f,  0.00000000f,  0.00000000f,  0.00000000f,
     0.57735027f, -0.57735027f,  0.57735027f, -0.57735027f
};
alignas(64) static constexpr float G3_Y[16] = {
     0.70710678f,  0.70710678f, -0.70710678f, -0.70710678f,
     0.00000000f,  0.00000000f,  0.00000000f,  0.00000000f,
     0.70710678f, -0.70710678f,  0.70710678f, -0.70710678f,
     0.57735027f,  0.57735027f, -0.57735027f, -0.57735027f
};
alignas(64) static constexpr float G3_Z[16] = {
     0.00000000f,  0.00000000f,  0.00000000f,  0.00000000f,
     0.70710678f,  0.70710678f, -0.70710678f, -0.70710678f,
     0.70710678f,  0.70710678f, -0.70710678f, -0.70710678f,
     0.57735027f, -0.57735027f, -0.57735027f,  0.57735027f
};

static inline void avx2_os2s_2d_vec(__m256 vx, __m256 vy, __m256i vseed,
                                    __m256& out_v, __m256& out_dx, __m256& out_dy) noexcept {
    const __m256 SKEW   = _mm256_set1_ps(0.366025403784439f);
    const __m256 UNSKEW = _mm256_set1_ps(0.211324865405187f);
    const __m256 R2     = _mm256_set1_ps(0.666666666666667f);
    const __m256 ZERO   = _mm256_setzero_ps();
    const __m256 ONE    = _mm256_set1_ps(1.0f);
    const __m256 EIGHT  = _mm256_set1_ps(8.0f);
    const __m256 NORM   = _mm256_set1_ps(18.24196194486065f);
    const __m256i MASK15 = _mm256_set1_epi32(15);

    __m256 s = _mm256_mul_ps(_mm256_add_ps(vx, vy), SKEW);
    __m256 xs = _mm256_add_ps(vx, s);
    __m256 ys = _mm256_add_ps(vy, s);

    __m256 xsb_f = _mm256_floor_ps(xs);
    __m256 ysb_f = _mm256_floor_ps(ys);
    __m256i xsb = _mm256_cvttps_epi32(xsb_f);
    __m256i ysb = _mm256_cvttps_epi32(ysb_f);

    __m256 xi = _mm256_sub_ps(xs, xsb_f);
    __m256 yi = _mm256_sub_ps(ys, ysb_f);

    __m256 t = _mm256_mul_ps(_mm256_add_ps(xi, yi), UNSKEW);
    __m256 dx0 = _mm256_sub_ps(xi, t);
    __m256 dy0 = _mm256_sub_ps(yi, t);

    __m256 val = ZERO, gdx = ZERO, gdy = ZERO;

    auto contrib = [&](__m256i ix, __m256i iy, __m256 dx, __m256 dy) noexcept {
        __m256 d2 = _mm256_fmadd_ps(dx, dx, _mm256_mul_ps(dy, dy));
        __m256 a = _mm256_max_ps(_mm256_sub_ps(R2, d2), ZERO);
        __m256 a2 = _mm256_mul_ps(a, a);
        __m256 a3 = _mm256_mul_ps(a2, a);
        __m256 a4 = _mm256_mul_ps(a2, a2);
        __m256i h = _mm256_and_si256(avx2_hash2(ix, iy, vseed), MASK15);
        __m256 gx = _mm256_i32gather_ps(G2_X, h, 4);
        __m256 gy = _mm256_i32gather_ps(G2_Y, h, 4);
        __m256 ext = _mm256_fmadd_ps(gx, dx, _mm256_mul_ps(gy, dy));
        val = _mm256_fmadd_ps(a4, ext, val);
        __m256 f = _mm256_mul_ps(EIGHT, ext);
        gdx = _mm256_fmadd_ps(a3, _mm256_fnmadd_ps(f, dx, _mm256_mul_ps(a, gx)), gdx);
        gdy = _mm256_fmadd_ps(a3, _mm256_fnmadd_ps(f, dy, _mm256_mul_ps(a, gy)), gdy);
    };

    const __m256i I1 = _mm256_set1_epi32(1);
    const __m256i IM1 = _mm256_set1_epi32(-1);
    const __m256 C_1MU = _mm256_set1_ps(1.0f - 0.211324865405187f);
    const __m256 C_2U  = _mm256_set1_ps(1.0f - 2.0f * 0.211324865405187f);

    contrib(xsb, ysb, dx0, dy0);
    contrib(_mm256_add_epi32(xsb, I1), ysb, _mm256_sub_ps(dx0, C_1MU), _mm256_add_ps(dy0, UNSKEW));
    contrib(xsb, _mm256_add_epi32(ysb, I1), _mm256_add_ps(dx0, UNSKEW), _mm256_sub_ps(dy0, C_1MU));
    contrib(_mm256_add_epi32(xsb, I1), _mm256_add_epi32(ysb, I1), _mm256_sub_ps(dx0, C_2U), _mm256_sub_ps(dy0, C_2U));

    __m256 sum_xy = _mm256_add_ps(xi, yi);
    __m256 gt1 = _mm256_cmp_ps(sum_xy, ONE, _CMP_GT_OQ);
    __m256 x_gt_y = _mm256_cmp_ps(xi, yi, _CMP_GT_OQ);
    __m256i I2 = _mm256_set1_epi32(2);
    __m256i I0 = _mm256_setzero_si256();
    __m256i ox_lo = _mm256_blendv_epi8(IM1, I0, _mm256_castps_si256(x_gt_y));
    __m256i oy_lo = _mm256_blendv_epi8(I0, IM1, _mm256_castps_si256(x_gt_y));
    __m256i ox_hi = _mm256_blendv_epi8(I1, I2, _mm256_castps_si256(x_gt_y));
    __m256i oy_hi = _mm256_blendv_epi8(I2, I1, _mm256_castps_si256(x_gt_y));
    __m256i ox = _mm256_blendv_epi8(ox_lo, ox_hi, _mm256_castps_si256(gt1));
    __m256i oy = _mm256_blendv_epi8(oy_lo, oy_hi, _mm256_castps_si256(gt1));
    __m256 fox = _mm256_cvtepi32_ps(ox);
    __m256 foy = _mm256_cvtepi32_ps(oy);
    __m256 o_unskew = _mm256_mul_ps(_mm256_add_ps(fox, foy), UNSKEW);
    contrib(_mm256_add_epi32(xsb, ox), _mm256_add_epi32(ysb, oy),
            _mm256_add_ps(_mm256_sub_ps(dx0, fox), o_unskew),
            _mm256_add_ps(_mm256_sub_ps(dy0, foy), o_unskew));

    out_v  = _mm256_mul_ps(val, NORM);
    out_dx = _mm256_mul_ps(gdx, NORM);
    out_dy = _mm256_mul_ps(gdy, NORM);
}

static void avx2_simplex2s_2d_batch(const float* x, const float* y, int n, uint32_t seed,
                                    float* out_v, float* out_dx, float* out_dy) noexcept {
    const __m256i vseed = _mm256_set1_epi32(static_cast<int>(seed));
    int i = 0;
    for (; i + 8 <= n; i += 8) {
        __m256 vv, vdx, vdy;
        avx2_os2s_2d_vec(_mm256_loadu_ps(x + i), _mm256_loadu_ps(y + i), vseed, vv, vdx, vdy);
        if (out_v)  _mm256_storeu_ps(out_v + i, vv);
        if (out_dx) _mm256_storeu_ps(out_dx + i, vdx);
        if (out_dy) _mm256_storeu_ps(out_dy + i, vdy);
    }
    for (; i < n; ++i) {
        float v, dx, dy;
        simplex2s_2d_eval(x[i], y[i], seed, v, dx, dy);
        if (out_v)  out_v[i]  = v;
        if (out_dx) out_dx[i] = dx;
        if (out_dy) out_dy[i] = dy;
    }
}

static inline void avx2_os2s_3d_vec(__m256 vx, __m256 vy, __m256 vz, __m256i vseed,
                                    __m256& out_v, __m256& out_dx, __m256& out_dy, __m256& out_dz) noexcept {
    const __m256 TWO_THIRDS = _mm256_set1_ps(0.6666666666666667f);
    __m256 r = _mm256_mul_ps(_mm256_add_ps(_mm256_add_ps(vx, vy), vz), TWO_THIRDS);
    __m256 xr = _mm256_sub_ps(r, vx);
    __m256 yr = _mm256_sub_ps(r, vy);
    __m256 zr = _mm256_sub_ps(r, vz);

    const __m256 R2    = _mm256_set1_ps(0.75f);
    const __m256 ZERO  = _mm256_setzero_ps();
    const __m256 HALF  = _mm256_set1_ps(0.5f);
    const __m256 ONE   = _mm256_set1_ps(1.0f);
    const __m256 EIGHT = _mm256_set1_ps(8.0f);
    const __m256i MASK15 = _mm256_set1_epi32(15);
    const __m256i I1     = _mm256_set1_epi32(1);
    const __m256i SEED_B = _mm256_xor_si256(vseed, _mm256_set1_epi32(0x517CC1B7u));

    __m256 val = ZERO, gx_acc = ZERO, gy_acc = ZERO, gz_acc = ZERO;

    auto eval_cubic = [&](__m256 px, __m256 py, __m256 pz, __m256i sub_seed) noexcept {
        __m256 bx_f = _mm256_floor_ps(px);
        __m256 by_f = _mm256_floor_ps(py);
        __m256 bz_f = _mm256_floor_ps(pz);
        __m256i bx = _mm256_cvttps_epi32(bx_f);
        __m256i by = _mm256_cvttps_epi32(by_f);
        __m256i bz = _mm256_cvttps_epi32(bz_f);
        __m256 fx0 = _mm256_sub_ps(px, bx_f), fy0 = _mm256_sub_ps(py, by_f), fz0 = _mm256_sub_ps(pz, bz_f);
        __m256 fx1 = _mm256_sub_ps(fx0, ONE), fy1 = _mm256_sub_ps(fy0, ONE), fz1 = _mm256_sub_ps(fz0, ONE);
        __m256i bx1 = _mm256_add_epi32(bx, I1), by1 = _mm256_add_epi32(by, I1), bz1 = _mm256_add_epi32(bz, I1);

        for (int c = 0; c < 8; ++c) {
            __m256i ix = (c & 1) ? bx1 : bx;
            __m256i iy = (c & 2) ? by1 : by;
            __m256i iz = (c & 4) ? bz1 : bz;
            __m256  dx = (c & 1) ? fx1 : fx0;
            __m256  dy = (c & 2) ? fy1 : fy0;
            __m256  dz = (c & 4) ? fz1 : fz0;

            __m256 d2 = _mm256_fmadd_ps(dx, dx, _mm256_fmadd_ps(dy, dy, _mm256_mul_ps(dz, dz)));
            __m256 a = _mm256_max_ps(ZERO, _mm256_sub_ps(R2, d2));
            __m256 a2 = _mm256_mul_ps(a, a);
            __m256 a3 = _mm256_mul_ps(a2, a);
            __m256 a4 = _mm256_mul_ps(a2, a2);
            __m256i h = _mm256_and_si256(avx2_hash3(ix, iy, iz, sub_seed), MASK15);
            __m256 gx = _mm256_i32gather_ps(G3_X, h, 4);
            __m256 gy = _mm256_i32gather_ps(G3_Y, h, 4);
            __m256 gz = _mm256_i32gather_ps(G3_Z, h, 4);
            __m256 ext = _mm256_fmadd_ps(gx, dx, _mm256_fmadd_ps(gy, dy, _mm256_mul_ps(gz, dz)));
            val = _mm256_fmadd_ps(a4, ext, val);
            __m256 f = _mm256_mul_ps(EIGHT, ext);
            gx_acc = _mm256_fmadd_ps(a3, _mm256_fnmadd_ps(f, dx, _mm256_mul_ps(a, gx)), gx_acc);
            gy_acc = _mm256_fmadd_ps(a3, _mm256_fnmadd_ps(f, dy, _mm256_mul_ps(a, gy)), gy_acc);
            gz_acc = _mm256_fmadd_ps(a3, _mm256_fnmadd_ps(f, dz, _mm256_mul_ps(a, gz)), gz_acc);
        }
    };

    eval_cubic(xr, yr, zr, vseed);
    eval_cubic(_mm256_add_ps(xr, HALF), _mm256_add_ps(yr, HALF), _mm256_add_ps(zr, HALF), SEED_B);

    __m256 gr = _mm256_mul_ps(_mm256_add_ps(_mm256_add_ps(gx_acc, gy_acc), gz_acc), TWO_THIRDS);
    out_v  = _mm256_mul_ps(val, EIGHT);
    out_dx = _mm256_mul_ps(_mm256_sub_ps(gr, gx_acc), EIGHT);
    out_dy = _mm256_mul_ps(_mm256_sub_ps(gr, gy_acc), EIGHT);
    out_dz = _mm256_mul_ps(_mm256_sub_ps(gr, gz_acc), EIGHT);
}

static void avx2_simplex2s_3d_batch(const float* x, const float* y, const float* z, int n, uint32_t seed,
                                    float* out_v, float* out_dx, float* out_dy, float* out_dz) noexcept {
    const __m256i vseed = _mm256_set1_epi32(static_cast<int>(seed));
    int i = 0;
    for (; i + 8 <= n; i += 8) {
        __m256 vv, vdx, vdy, vdz;
        avx2_os2s_3d_vec(_mm256_loadu_ps(x + i), _mm256_loadu_ps(y + i), _mm256_loadu_ps(z + i), vseed, vv, vdx, vdy, vdz);
        if (out_v)  _mm256_storeu_ps(out_v + i, vv);
        if (out_dx) _mm256_storeu_ps(out_dx + i, vdx);
        if (out_dy) _mm256_storeu_ps(out_dy + i, vdy);
        if (out_dz) _mm256_storeu_ps(out_dz + i, vdz);
    }
    for (; i < n; ++i) {
        float v, dx, dy, dz;
        simplex2s_3d_eval(x[i], y[i], z[i], seed, v, dx, dy, dz);
        if (out_v)  out_v[i]  = v;
        if (out_dx) out_dx[i] = dx;
        if (out_dy) out_dy[i] = dy;
        if (out_dz) out_dz[i] = dz;
    }
}

static void avx2_curl_noise_3d_batch(const float* x, const float* y, const float* z, int n, uint32_t seed,
                                     float freq, float amp, float* out_vx, float* out_vy, float* out_vz) noexcept {
    const __m256 vfreq = _mm256_set1_ps(freq);
    const __m256 vscale = _mm256_set1_ps(freq * amp);
    const __m256i s0 = _mm256_set1_epi32(static_cast<int>(seed));
    const __m256i s1 = _mm256_set1_epi32(static_cast<int>(seed ^ 0x9E3779B9u));
    const __m256i s2 = _mm256_set1_epi32(static_cast<int>(seed ^ 0x85EBCA6Bu));
    const __m256 off1 = _mm256_set1_ps(31.415927f);
    const __m256 off2 = _mm256_set1_ps(71.828183f);

    int i = 0;
    for (; i + 8 <= n; i += 8) {
        __m256 px = _mm256_mul_ps(_mm256_loadu_ps(x + i), vfreq);
        __m256 py = _mm256_mul_ps(_mm256_loadu_ps(y + i), vfreq);
        __m256 pz = _mm256_mul_ps(_mm256_loadu_ps(z + i), vfreq);

        __m256 v0, dx0, dy0, dz0, v1, dx1, dy1, dz1, v2, dx2, dy2, dz2;
        avx2_os2s_3d_vec(px, py, pz, s0, v0, dx0, dy0, dz0);
        avx2_os2s_3d_vec(_mm256_add_ps(px, off1), _mm256_sub_ps(py, off1), pz, s1, v1, dx1, dy1, dz1);
        avx2_os2s_3d_vec(px, _mm256_add_ps(py, off2), _mm256_sub_ps(pz, off2), s2, v2, dx2, dy2, dz2);

        _mm256_storeu_ps(out_vx + i, _mm256_mul_ps(_mm256_sub_ps(dy2, dz1), vscale));
        _mm256_storeu_ps(out_vy + i, _mm256_mul_ps(_mm256_sub_ps(dz0, dx2), vscale));
        _mm256_storeu_ps(out_vz + i, _mm256_mul_ps(_mm256_sub_ps(dx1, dy0), vscale));
    }
    for (; i < n; ++i) {
        float vx, vy, vz;
        curl_noise_3d_eval(x[i], y[i], z[i], seed, freq, vx, vy, vz);
        out_vx[i] = vx * amp;
        out_vy[i] = vy * amp;
        out_vz[i] = vz * amp;
    }
}

static void avx2_particle_step_soa(int n, float dt, float gx, float gy, float gz, float drag,
                                   float curl_freq, float curl_amp, uint32_t curl_seed,
                                   float* px, float* py, float* pz,
                                   float* vx, float* vy, float* vz,
                                   float* age, const float* inv_life) noexcept {
    const __m256 vdt   = _mm256_set1_ps(dt);
    const __m256 vgx   = _mm256_set1_ps(gx * dt);
    const __m256 vgy   = _mm256_set1_ps(gy * dt);
    const __m256 vgz   = _mm256_set1_ps(gz * dt);
    const float damp_s = std::exp(-(drag > 0.0f ? drag : 0.0f) * dt);
    const __m256 vdamp = _mm256_set1_ps(damp_s);
    const bool do_curl = (std::fabs(curl_amp) > 1e-6f && curl_freq > 1e-6f);
    const __m256 vfreq = _mm256_set1_ps(curl_freq);
    const __m256 vcamp = _mm256_set1_ps(curl_amp * curl_freq * dt);
    const __m256i s0   = _mm256_set1_epi32(static_cast<int>(curl_seed));
    const __m256i s1   = _mm256_set1_epi32(static_cast<int>(curl_seed ^ 0x9E3779B9u));
    const __m256i s2   = _mm256_set1_epi32(static_cast<int>(curl_seed ^ 0x85EBCA6Bu));
    const __m256 off1  = _mm256_set1_ps(31.415927f);
    const __m256 off2  = _mm256_set1_ps(71.828183f);

    int i = 0;
    for (; i + 8 <= n; i += 8) {
        __m256 x = _mm256_loadu_ps(px + i);
        __m256 y = _mm256_loadu_ps(py + i);
        __m256 z = _mm256_loadu_ps(pz + i);
        __m256 ux = _mm256_add_ps(_mm256_loadu_ps(vx + i), vgx);
        __m256 uy = _mm256_add_ps(_mm256_loadu_ps(vy + i), vgy);
        __m256 uz = _mm256_add_ps(_mm256_loadu_ps(vz + i), vgz);

        if (do_curl) {
            __m256 fx = _mm256_mul_ps(x, vfreq), fy = _mm256_mul_ps(y, vfreq), fz = _mm256_mul_ps(z, vfreq);
            __m256 v0, dx0, dy0, dz0, v1, dx1, dy1, dz1, v2, dx2, dy2, dz2;
            avx2_os2s_3d_vec(fx, fy, fz, s0, v0, dx0, dy0, dz0);
            avx2_os2s_3d_vec(_mm256_add_ps(fx, off1), _mm256_sub_ps(fy, off1), fz, s1, v1, dx1, dy1, dz1);
            avx2_os2s_3d_vec(fx, _mm256_add_ps(fy, off2), _mm256_sub_ps(fz, off2), s2, v2, dx2, dy2, dz2);
            ux = _mm256_fmadd_ps(_mm256_sub_ps(dy2, dz1), vcamp, ux);
            uy = _mm256_fmadd_ps(_mm256_sub_ps(dz0, dx2), vcamp, uy);
            uz = _mm256_fmadd_ps(_mm256_sub_ps(dx1, dy0), vcamp, uz);
        }

        ux = _mm256_mul_ps(ux, vdamp);
        uy = _mm256_mul_ps(uy, vdamp);
        uz = _mm256_mul_ps(uz, vdamp);
        _mm256_storeu_ps(px + i, _mm256_fmadd_ps(ux, vdt, x));
        _mm256_storeu_ps(py + i, _mm256_fmadd_ps(uy, vdt, y));
        _mm256_storeu_ps(pz + i, _mm256_fmadd_ps(uz, vdt, z));
        _mm256_storeu_ps(vx + i, ux);
        _mm256_storeu_ps(vy + i, uy);
        _mm256_storeu_ps(vz + i, uz);
        _mm256_storeu_ps(age + i, _mm256_fmadd_ps(vdt, _mm256_loadu_ps(inv_life + i), _mm256_loadu_ps(age + i)));
    }
    for (; i < n; ++i) {
        vx[i] += gx * dt; vy[i] += gy * dt; vz[i] += gz * dt;
        if (do_curl) {
            float cx, cy, cz;
            curl_noise_3d_eval(px[i], py[i], pz[i], curl_seed, curl_freq, cx, cy, cz);
            vx[i] += cx * curl_amp * dt; vy[i] += cy * curl_amp * dt; vz[i] += cz * curl_amp * dt;
        }
        vx[i] *= damp_s; vy[i] *= damp_s; vz[i] *= damp_s;
        px[i] += vx[i] * dt; py[i] += vy[i] * dt; pz[i] += vz[i] * dt;
        age[i] += dt * inv_life[i];
    }
}

static inline __m256 avx2_cbrt_pos(__m256 x) noexcept {
    __m256 pos_mask = _mm256_cmp_ps(x, _mm256_set1_ps(1e-30f), _CMP_GT_OQ);
    __m256 xs = _mm256_max_ps(x, _mm256_set1_ps(1e-30f));
    __m256i xi = _mm256_castps_si256(xs);
    __m256i q = _mm256_add_epi32(_mm256_srli_epi32(xi, 2), _mm256_srli_epi32(xi, 4));
    q = _mm256_add_epi32(q, _mm256_srli_epi32(q, 4));
    q = _mm256_add_epi32(q, _mm256_srli_epi32(q, 8));
    __m256 y = _mm256_castsi256_ps(_mm256_add_epi32(q, _mm256_set1_epi32(709921077)));
    const __m256 TWO = _mm256_set1_ps(2.0f);
    for (int it = 0; it < 2; ++it) {
        __m256 y3 = _mm256_mul_ps(_mm256_mul_ps(y, y), y);
        y = _mm256_mul_ps(y, _mm256_div_ps(_mm256_fmadd_ps(TWO, xs, y3), _mm256_fmadd_ps(TWO, y3, xs)));
    }
    return _mm256_and_ps(y, pos_mask);
}

static inline __m256 avx2_log2_pos(__m256 x) noexcept {
    __m256 xs = _mm256_max_ps(x, _mm256_set1_ps(1e-10f));
    __m256i xi = _mm256_castps_si256(xs);
    __m256 e = _mm256_cvtepi32_ps(_mm256_sub_epi32(_mm256_srli_epi32(xi, 23), _mm256_set1_epi32(127)));
    __m256 m = _mm256_castsi256_ps(_mm256_or_si256(_mm256_and_si256(xi, _mm256_set1_epi32(0x007FFFFF)),
                                                   _mm256_set1_epi32(0x3F800000)));
    __m256 gt = _mm256_cmp_ps(m, _mm256_set1_ps(1.41421356f), _CMP_GT_OQ);
    m = _mm256_blendv_ps(m, _mm256_mul_ps(m, _mm256_set1_ps(0.5f)), gt);
    e = _mm256_blendv_ps(e, _mm256_add_ps(e, _mm256_set1_ps(1.0f)), gt);
    __m256 ONE = _mm256_set1_ps(1.0f);
    __m256 u = _mm256_div_ps(_mm256_sub_ps(m, ONE), _mm256_add_ps(m, ONE));
    __m256 u2 = _mm256_mul_ps(u, u);
    __m256 p = _mm256_set1_ps(1.0f / 7.0f);
    p = _mm256_fmadd_ps(p, u2, _mm256_set1_ps(1.0f / 5.0f));
    p = _mm256_fmadd_ps(p, u2, _mm256_set1_ps(1.0f / 3.0f));
    p = _mm256_fmadd_ps(p, u2, ONE);
    p = _mm256_mul_ps(p, _mm256_mul_ps(u, _mm256_set1_ps(2.8853900817779268f)));
    return _mm256_add_ps(e, p);
}

static const float* avx_srgb_lut() noexcept {
    static float lut[256];
    static bool init = []() noexcept {
        for (int i = 0; i < 256; ++i) lut[i] = avx_srgb_to_lin(i / 255.0f);
        return true;
    }();
    (void)init;
    return lut;
}

static void avx2_rgba_to_oklab_batch(const PIXEL_RGBA* src, int n,
                                     float* out_L, float* out_a, float* out_b) noexcept {
    const float* lut = avx_srgb_lut();
    int i = 0;
    alignas(32) float rr[8], gg[8], bb[8];
    for (; i + 8 <= n; i += 8) {
        for (int k = 0; k < 8; ++k) {
            rr[k] = lut[src[i + k].r];
            gg[k] = lut[src[i + k].g];
            bb[k] = lut[src[i + k].b];
        }
        __m256 r = _mm256_load_ps(rr), g = _mm256_load_ps(gg), b = _mm256_load_ps(bb);
        __m256 l_ = avx2_cbrt_pos(_mm256_fmadd_ps(_mm256_set1_ps(0.4122214708f), r,
                    _mm256_fmadd_ps(_mm256_set1_ps(0.5363325363f), g, _mm256_mul_ps(_mm256_set1_ps(0.0514459929f), b))));
        __m256 m_ = avx2_cbrt_pos(_mm256_fmadd_ps(_mm256_set1_ps(0.2119034982f), r,
                    _mm256_fmadd_ps(_mm256_set1_ps(0.6806995451f), g, _mm256_mul_ps(_mm256_set1_ps(0.1073969566f), b))));
        __m256 s_ = avx2_cbrt_pos(_mm256_fmadd_ps(_mm256_set1_ps(0.0883024619f), r,
                    _mm256_fmadd_ps(_mm256_set1_ps(0.2817188376f), g, _mm256_mul_ps(_mm256_set1_ps(0.6299787005f), b))));
        _mm256_storeu_ps(out_L + i, _mm256_fmadd_ps(_mm256_set1_ps(0.2104542553f), l_,
                         _mm256_fmadd_ps(_mm256_set1_ps(0.7936177850f), m_, _mm256_mul_ps(_mm256_set1_ps(-0.0040720468f), s_))));
        _mm256_storeu_ps(out_a + i, _mm256_fmadd_ps(_mm256_set1_ps(1.9779984951f), l_,
                         _mm256_fmadd_ps(_mm256_set1_ps(-2.4285922050f), m_, _mm256_mul_ps(_mm256_set1_ps(0.4505937099f), s_))));
        _mm256_storeu_ps(out_b + i, _mm256_fmadd_ps(_mm256_set1_ps(0.0259040371f), l_,
                         _mm256_fmadd_ps(_mm256_set1_ps(0.7827717662f), m_, _mm256_mul_ps(_mm256_set1_ps(-0.8086757660f), s_))));
    }
    for (; i < n; ++i) {
        float r = lut[src[i].r], g = lut[src[i].g], b = lut[src[i].b];
        float l_ = std::cbrt(0.4122214708f * r + 0.5363325363f * g + 0.0514459929f * b);
        float m_ = std::cbrt(0.2119034982f * r + 0.6806995451f * g + 0.1073969566f * b);
        float s_ = std::cbrt(0.0883024619f * r + 0.2817188376f * g + 0.6299787005f * b);
        out_L[i] = 0.2104542553f * l_ + 0.7936177850f * m_ - 0.0040720468f * s_;
        out_a[i] = 1.9779984951f * l_ - 2.4285922050f * m_ + 0.4505937099f * s_;
        out_b[i] = 0.0259040371f * l_ + 0.7827717662f * m_ - 0.8086757660f * s_;
    }
}

static void avx2_oklab_to_rgba_batch(const float* in_L, const float* in_a, const float* in_b,
                                     const PIXEL_RGBA* orig_alpha, int n, PIXEL_RGBA* dst) noexcept {
    int i = 0;
    alignas(32) float rr[8], gg[8], bb[8];
    for (; i + 8 <= n; i += 8) {
        __m256 L = _mm256_loadu_ps(in_L + i), A = _mm256_loadu_ps(in_a + i), B = _mm256_loadu_ps(in_b + i);
        __m256 l_ = _mm256_fmadd_ps(_mm256_set1_ps(0.3963377774f), A, _mm256_fmadd_ps(_mm256_set1_ps(0.2158037573f), B, L));
        __m256 m_ = _mm256_fmadd_ps(_mm256_set1_ps(-0.1055613458f), A, _mm256_fmadd_ps(_mm256_set1_ps(-0.0638541728f), B, L));
        __m256 s_ = _mm256_fmadd_ps(_mm256_set1_ps(-0.0894841775f), A, _mm256_fmadd_ps(_mm256_set1_ps(-1.2914855480f), B, L));
        __m256 l = _mm256_mul_ps(_mm256_mul_ps(l_, l_), l_);
        __m256 m = _mm256_mul_ps(_mm256_mul_ps(m_, m_), m_);
        __m256 s = _mm256_mul_ps(_mm256_mul_ps(s_, s_), s_);
        _mm256_store_ps(rr, _mm256_fmadd_ps(_mm256_set1_ps( 4.0767416621f), l,
                            _mm256_fmadd_ps(_mm256_set1_ps(-3.3077115913f), m, _mm256_mul_ps(_mm256_set1_ps( 0.2309699292f), s))));
        _mm256_store_ps(gg, _mm256_fmadd_ps(_mm256_set1_ps(-1.2684380046f), l,
                            _mm256_fmadd_ps(_mm256_set1_ps( 2.6097574011f), m, _mm256_mul_ps(_mm256_set1_ps(-0.3413193965f), s))));
        _mm256_store_ps(bb, _mm256_fmadd_ps(_mm256_set1_ps(-0.0041960863f), l,
                            _mm256_fmadd_ps(_mm256_set1_ps(-0.7034186147f), m, _mm256_mul_ps(_mm256_set1_ps( 1.7076147010f), s))));
        for (int k = 0; k < 8; ++k) {
            dst[i + k].r = avx_f2u8(avx_lin_to_srgb(rr[k]));
            dst[i + k].g = avx_f2u8(avx_lin_to_srgb(gg[k]));
            dst[i + k].b = avx_f2u8(avx_lin_to_srgb(bb[k]));
            dst[i + k].a = orig_alpha ? orig_alpha[i + k].a : 255;
        }
    }
    for (; i < n; ++i) {
        float L = in_L[i], A = in_a[i], B = in_b[i];
        float l_ = L + 0.3963377774f * A + 0.2158037573f * B;
        float m_ = L - 0.1055613458f * A - 0.0638541728f * B;
        float s_ = L - 0.0894841775f * A - 1.2914855480f * B;
        float l = l_ * l_ * l_, m = m_ * m_ * m_, s = s_ * s_ * s_;
        dst[i].r = avx_f2u8(avx_lin_to_srgb( 4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * s));
        dst[i].g = avx_f2u8(avx_lin_to_srgb(-1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * s));
        dst[i].b = avx_f2u8(avx_lin_to_srgb(-0.0041960863f * l - 0.7034186147f * m + 1.7076147010f * s));
        dst[i].a = orig_alpha ? orig_alpha[i].a : 255;
    }
}

static inline __m256 avx2_agx_poly(__m256 v) noexcept {
    const __m256 lo = _mm256_set1_ps(-12.47393f);
    const __m256 hi = _mm256_set1_ps(4.026069f);
    const __m256 inv_span = _mm256_set1_ps(1.0f / (4.026069f - (-12.47393f)));
    __m256 x = _mm256_mul_ps(_mm256_sub_ps(_mm256_min_ps(hi, _mm256_max_ps(lo, avx2_log2_pos(v))), lo), inv_span);
    __m256 x2 = _mm256_mul_ps(x, x), x4 = _mm256_mul_ps(x2, x2);
    __m256 res = _mm256_fmadd_ps(_mm256_set1_ps(15.5f), _mm256_mul_ps(x4, x2), _mm256_set1_ps(-0.00232f));
    res = _mm256_fmadd_ps(_mm256_set1_ps(-40.14f), _mm256_mul_ps(x4, x), res);
    res = _mm256_fmadd_ps(_mm256_set1_ps(31.96f), x4, res);
    res = _mm256_fmadd_ps(_mm256_set1_ps(-6.868f), _mm256_mul_ps(x2, x), res);
    res = _mm256_fmadd_ps(_mm256_set1_ps(0.4298f), x2, res);
    res = _mm256_fmadd_ps(_mm256_set1_ps(0.1191f), x, res);
    return res;
}

static void avx2_agx_tonemap_rgba_batch(const float* lin_r, const float* lin_g, const float* lin_b,
                                        const float* alpha, int n, float exposure, float punchy,
                                        PIXEL_RGBA* dst) noexcept {
    float exp_c = (exposure == exposure) ? avx_clamp_f(exposure, -16.0f, 16.0f) : 0.0f;
    const float exp_mul = std::pow(2.0f, exp_c);
    const __m256 vexp = _mm256_set1_ps(exp_mul);
    const __m256 ZERO = _mm256_setzero_ps(), ONE = _mm256_set1_ps(1.0f);
    const __m256 MAX_HDR = _mm256_set1_ps(65000.0f);
    const __m256 C255 = _mm256_set1_ps(255.0f), HALF = _mm256_set1_ps(0.5f);
    int i = 0;
    alignas(32) float or_a[8], og_a[8], ob_a[8];
    if (punchy <= 1e-5f) {
        for (; i + 8 <= n; i += 8) {
            // Put ZERO second in max_ps so NaN sanitizes to 0, then clamp to 65000.0f matching HLSL.
            __m256 r = _mm256_min_ps(_mm256_max_ps(_mm256_mul_ps(_mm256_loadu_ps(lin_r + i), vexp), ZERO), MAX_HDR);
            __m256 g = _mm256_min_ps(_mm256_max_ps(_mm256_mul_ps(_mm256_loadu_ps(lin_g + i), vexp), ZERO), MAX_HDR);
            __m256 b = _mm256_min_ps(_mm256_max_ps(_mm256_mul_ps(_mm256_loadu_ps(lin_b + i), vexp), ZERO), MAX_HDR);
            __m256 ir = avx2_agx_poly(_mm256_fmadd_ps(_mm256_set1_ps(0.842479062253094f), r,
                        _mm256_fmadd_ps(_mm256_set1_ps(0.0784335999999992f), g, _mm256_mul_ps(_mm256_set1_ps(0.0792237451477643f), b))));
            __m256 ig = avx2_agx_poly(_mm256_fmadd_ps(_mm256_set1_ps(0.0423282422610123f), r,
                        _mm256_fmadd_ps(_mm256_set1_ps(0.878468636469772f), g, _mm256_mul_ps(_mm256_set1_ps(0.0791661274605434f), b))));
            __m256 ib = avx2_agx_poly(_mm256_fmadd_ps(_mm256_set1_ps(0.0423756549057051f), r,
                        _mm256_fmadd_ps(_mm256_set1_ps(0.0784336f), g, _mm256_mul_ps(_mm256_set1_ps(0.879142973793104f), b))));
            __m256 tr = _mm256_fmadd_ps(_mm256_set1_ps( 1.19687900512017f), ir,
                        _mm256_fmadd_ps(_mm256_set1_ps(-0.0980208811401368f), ig, _mm256_mul_ps(_mm256_set1_ps(-0.0990297440797205f), ib)));
            __m256 tg = _mm256_fmadd_ps(_mm256_set1_ps(-0.0528968517574562f), ir,
                        _mm256_fmadd_ps(_mm256_set1_ps( 1.15190312990417f), ig, _mm256_mul_ps(_mm256_set1_ps(-0.0989611768448433f), ib)));
            __m256 tb = _mm256_fmadd_ps(_mm256_set1_ps(-0.0529716355144438f), ir,
                        _mm256_fmadd_ps(_mm256_set1_ps(-0.0980434501171241f), ig, _mm256_mul_ps(_mm256_set1_ps( 1.15107367264116f), ib)));
            _mm256_store_ps(or_a, _mm256_fmadd_ps(_mm256_min_ps(ONE, _mm256_max_ps(tr, ZERO)), C255, HALF));
            _mm256_store_ps(og_a, _mm256_fmadd_ps(_mm256_min_ps(ONE, _mm256_max_ps(tg, ZERO)), C255, HALF));
            _mm256_store_ps(ob_a, _mm256_fmadd_ps(_mm256_min_ps(ONE, _mm256_max_ps(tb, ZERO)), C255, HALF));
            for (int k = 0; k < 8; ++k) {
                dst[i + k].r = static_cast<uint8_t>(or_a[k]);
                dst[i + k].g = static_cast<uint8_t>(og_a[k]);
                dst[i + k].b = static_cast<uint8_t>(ob_a[k]);
                dst[i + k].a = alpha ? avx_f2u8(alpha[i + k]) : 255;
            }
        }
    }
    for (; i < n; ++i) {
        float lr = lin_r[i] * exp_mul, lg = lin_g[i] * exp_mul, lb = lin_b[i] * exp_mul;
        lr = (lr == lr && lr > 0.0f) ? avx_clamp_f(lr, 0.0f, 65000.0f) : 0.0f;
        lg = (lg == lg && lg > 0.0f) ? avx_clamp_f(lg, 0.0f, 65000.0f) : 0.0f;
        lb = (lb == lb && lb > 0.0f) ? avx_clamp_f(lb, 0.0f, 65000.0f) : 0.0f;
        auto poly1 = [](float v) noexcept {
            constexpr float min_ev = -12.47393f;
            constexpr float max_ev =   4.026069f;
            float l = avx_clamp_f(std::log2(v > 1e-10f ? v : 1e-10f), min_ev, max_ev);
            float t = (l - min_ev) / (max_ev - min_ev);
            float t2 = t * t, t4 = t2 * t2;
            return 15.5f * t4 * t2 - 40.14f * t4 * t + 31.96f * t4 - 6.868f * t2 * t + 0.4298f * t2 + 0.1191f * t - 0.00232f;
        };
        float vr = poly1(0.842479062253094f  * lr + 0.0784335999999992f * lg + 0.0792237451477643f * lb);
        float vg = poly1(0.0423282422610123f * lr + 0.878468636469772f  * lg + 0.0791661274605434f * lb);
        float vb = poly1(0.0423756549057051f * lr + 0.0784336f          * lg + 0.879142973793104f  * lb);
        if (punchy > 0.0f) {
            float luma = 0.2126f * (vr > 0.0f ? vr : 0.0f) + 0.7152f * (vg > 0.0f ? vg : 0.0f) + 0.0722f * (vb > 0.0f ? vb : 0.0f);
            float ps = avx_clamp_f(punchy, 0.0f, 1.0f);
            auto pn = [&](float c) noexcept {
                float p = std::pow(c > 0.0f ? c : 0.0f, 1.35f);
                float q = luma + 1.35f * (p - luma);
                if (q < 0.0f) q = 0.0f;
                return c + (q - c) * ps;
            };
            vr = pn(vr); vg = pn(vg); vb = pn(vb);
        }
        dst[i].r = avx_f2u8( 1.19687900512017f   * vr - 0.0980208811401368f * vg - 0.0990297440797205f * vb);
        dst[i].g = avx_f2u8(-0.0528968517574562f * vr + 1.15190312990417f   * vg - 0.0989611768448433f * vb);
        dst[i].b = avx_f2u8(-0.0529716355144438f * vr - 0.0980434501171241f * vg + 1.15107367264116f   * vb);
        dst[i].a = alpha ? avx_f2u8(alpha[i]) : 255;
    }
}

static void avx2_fft_radix2_stage(float* re, float* im, int n, int half_len,
                                  const float* tw_re, const float* tw_im) noexcept {
    const int step = half_len << 1;
    if (half_len >= 8) {
        for (int base = 0; base < n; base += step) {
            float *r0 = re + base, *i0 = im + base;
            float *r1 = r0 + half_len, *i1 = i0 + half_len;
            int j = 0;
            for (; j + 8 <= half_len; j += 8) {
                __m256 wr = _mm256_loadu_ps(tw_re + j), wi = _mm256_loadu_ps(tw_im + j);
                __m256 ar = _mm256_loadu_ps(r0 + j), ai = _mm256_loadu_ps(i0 + j);
                __m256 br = _mm256_loadu_ps(r1 + j), bi = _mm256_loadu_ps(i1 + j);
                __m256 tr = _mm256_fmsub_ps(br, wr, _mm256_mul_ps(bi, wi));
                __m256 ti = _mm256_fmadd_ps(br, wi, _mm256_mul_ps(bi, wr));
                _mm256_storeu_ps(r0 + j, _mm256_add_ps(ar, tr));
                _mm256_storeu_ps(i0 + j, _mm256_add_ps(ai, ti));
                _mm256_storeu_ps(r1 + j, _mm256_sub_ps(ar, tr));
                _mm256_storeu_ps(i1 + j, _mm256_sub_ps(ai, ti));
            }
            for (; j < half_len; ++j) {
                float tr = r1[j] * tw_re[j] - i1[j] * tw_im[j];
                float ti = r1[j] * tw_im[j] + i1[j] * tw_re[j];
                r1[j] = r0[j] - tr; i1[j] = i0[j] - ti;
                r0[j] += tr; i0[j] += ti;
            }
        }
    } else {
        for (int base = 0; base < n; base += step) {
            for (int j = 0; j < half_len; ++j) {
                int a = base + j, b = a + half_len;
                float tr = re[b] * tw_re[j] - im[b] * tw_im[j];
                float ti = re[b] * tw_im[j] + im[b] * tw_re[j];
                re[b] = re[a] - tr; im[b] = im[a] - ti;
                re[a] += tr; im[a] += ti;
            }
        }
    }
}

static void avx2_raster_shade_span(int x_start, int count,
                                   float e0, float de0, float e1, float de1, float e2, float de2,
                                   float inv_area, float z0, float z1, float z2,
                                   float* tile_z, float* tile_r, float* tile_g, float* tile_b, float* tile_a,
                                   float cr, float cg, float cb, float ca) noexcept {
    const __m256 ramp = _mm256_setr_ps(0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f);
    const __m256 ZERO = _mm256_setzero_ps(), v_invA = _mm256_set1_ps(inv_area);
    const __m256 vz0 = _mm256_set1_ps(z0), vz1 = _mm256_set1_ps(z1), vz2 = _mm256_set1_ps(z2);
    const __m256 vcr = _mm256_set1_ps(cr), vcg = _mm256_set1_ps(cg), vcb = _mm256_set1_ps(cb), vca = _mm256_set1_ps(ca);

    int k = 0;
    for (; k + 8 <= count; k += 8) {
        __m256 off = _mm256_add_ps(_mm256_set1_ps(static_cast<float>(k)), ramp);
        __m256 ve0 = _mm256_fmadd_ps(_mm256_set1_ps(de0), off, _mm256_set1_ps(e0));
        __m256 ve1 = _mm256_fmadd_ps(_mm256_set1_ps(de1), off, _mm256_set1_ps(e1));
        __m256 ve2 = _mm256_fmadd_ps(_mm256_set1_ps(de2), off, _mm256_set1_ps(e2));
        __m256 inside = _mm256_and_ps(_mm256_cmp_ps(ve0, ZERO, _CMP_GE_OQ),
                        _mm256_and_ps(_mm256_cmp_ps(ve1, ZERO, _CMP_GE_OQ), _mm256_cmp_ps(ve2, ZERO, _CMP_GE_OQ)));
        if (_mm256_movemask_ps(inside) == 0) continue;
        __m256 w0 = _mm256_mul_ps(ve0, v_invA), w1 = _mm256_mul_ps(ve1, v_invA), w2 = _mm256_mul_ps(ve2, v_invA);
        __m256 z  = _mm256_fmadd_ps(w0, vz0, _mm256_fmadd_ps(w1, vz1, _mm256_mul_ps(w2, vz2)));
        int idx = x_start + k;
        __m256 cur_z = _mm256_loadu_ps(tile_z + idx);
        __m256 zpass = _mm256_and_ps(inside, _mm256_cmp_ps(z, cur_z, _CMP_LT_OQ));
        if (_mm256_movemask_ps(zpass) == 0) continue;
        _mm256_storeu_ps(tile_z + idx, _mm256_blendv_ps(cur_z, z, zpass));
        _mm256_storeu_ps(tile_r + idx, _mm256_blendv_ps(_mm256_loadu_ps(tile_r + idx), vcr, zpass));
        _mm256_storeu_ps(tile_g + idx, _mm256_blendv_ps(_mm256_loadu_ps(tile_g + idx), vcg, zpass));
        _mm256_storeu_ps(tile_b + idx, _mm256_blendv_ps(_mm256_loadu_ps(tile_b + idx), vcb, zpass));
        _mm256_storeu_ps(tile_a + idx, _mm256_blendv_ps(_mm256_loadu_ps(tile_a + idx), vca, zpass));
    }
    for (; k < count; ++k) {
        float fk = static_cast<float>(k);
        float c0 = e0 + de0 * fk, c1 = e1 + de1 * fk, c2 = e2 + de2 * fk;
        if (c0 >= 0.0f && c1 >= 0.0f && c2 >= 0.0f) {
            float z = (c0 * z0 + c1 * z1 + c2 * z2) * inv_area;
            int idx = x_start + k;
            if (z < tile_z[idx]) {
                tile_z[idx] = z; tile_r[idx] = cr; tile_g[idx] = cg; tile_b[idx] = cb; tile_a[idx] = ca;
            }
        }
    }
}

static void avx2_pixel_sort_luma_mask(const uint8_t* rgba_bytes, size_t n,
                                      float lo_lum, float hi_lum, bool write_luma_key,
                                      uint8_t* mask_out, uint16_t* key_out) noexcept {
    constexpr float kR = 0.2126f / 255.0f;
    constexpr float kG = 0.7152f / 255.0f;
    constexpr float kB = 0.0722f / 255.0f;
    const __m256 cR = _mm256_set1_ps(kR);
    const __m256 cG = _mm256_set1_ps(kG);
    const __m256 cB = _mm256_set1_ps(kB);
    const __m256 vLo = _mm256_set1_ps(lo_lum), vHi = _mm256_set1_ps(hi_lum);
    const __m256 vScale = _mm256_set1_ps(65535.0f);
    const __m256 vZero = _mm256_setzero_ps();
    const __m256 vHalf = _mm256_set1_ps(0.5f);
    const __m256i mask8 = _mm256_set1_epi32(0xFF), zero_i = _mm256_setzero_si256();
    alignas(32) int32_t mtmp[8], ktmp[8];
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        __m256i px = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(rgba_bytes + i * 4));
        __m256 r = _mm256_cvtepi32_ps(_mm256_and_si256(px, mask8));
        __m256 g = _mm256_cvtepi32_ps(_mm256_and_si256(_mm256_srli_epi32(px, 8), mask8));
        __m256 b = _mm256_cvtepi32_ps(_mm256_and_si256(_mm256_srli_epi32(px, 16), mask8));
        __m256i a = _mm256_srli_epi32(px, 24);
        // Exact non-FMA operation order matching SSE2 baseline and scalar tail: ((cR*r) + (cG*g)) + (cB*b)
        __m256 lum = _mm256_add_ps(_mm256_add_ps(_mm256_mul_ps(r, cR), _mm256_mul_ps(g, cG)), _mm256_mul_ps(b, cB));
        __m256i in_m = _mm256_and_si256(
            _mm256_castps_si256(_mm256_and_ps(_mm256_cmp_ps(lum, vLo, _CMP_GE_OQ), _mm256_cmp_ps(lum, vHi, _CMP_LE_OQ))),
            _mm256_cmpgt_epi32(a, zero_i));
        _mm256_store_si256(reinterpret_cast<__m256i*>(mtmp), in_m);
        for (int j = 0; j < 8; ++j) mask_out[i + j] = mtmp[j] ? 1 : 0;
        if (write_luma_key) {
            // Exact +0.5 truncation matching SSE2 baseline and scalar tail (not round-to-nearest-even)
            __m256 scaled = _mm256_min_ps(_mm256_max_ps(_mm256_mul_ps(lum, vScale), vZero), vScale);
            __m256i ki = _mm256_cvttps_epi32(_mm256_add_ps(scaled, vHalf));
            _mm256_store_si256(reinterpret_cast<__m256i*>(ktmp), ki);
            for (int j = 0; j < 8; ++j) key_out[i + j] = static_cast<uint16_t>(ktmp[j]);
        }
    }
    for (; i < n; ++i) {
        const uint8_t* p = rgba_bytes + i * 4;
        float lum = ((kR * static_cast<float>(p[0])) + (kG * static_cast<float>(p[1]))) + (kB * static_cast<float>(p[2]));
        mask_out[i] = (p[3] > 0 && lum >= lo_lum && lum <= hi_lum) ? 1 : 0;
        if (write_luma_key) {
            float scaled = avx_clamp_f(lum * 65535.0f, 0.0f, 65535.0f);
            key_out[i] = static_cast<uint16_t>(static_cast<int>(scaled + 0.5f));
        }
    }
}

static void avx2_pixel_sort_oklab_keys(const uint8_t* rgba_bytes, size_t n, const float* srgb_to_lin,
                                       bool is_lightness, uint16_t* key_out) noexcept {
    alignas(32) float lr[8], lg[8], lb[8], outv[8];
    for (size_t i = 0; i < n; i += 8) {
        size_t cnt = (n - i < 8) ? (n - i) : 8;
        for (size_t j = 0; j < cnt; ++j) {
            const uint8_t* p = rgba_bytes + (i + j) * 4;
            lr[j] = srgb_to_lin[p[0]]; lg[j] = srgb_to_lin[p[1]]; lb[j] = srgb_to_lin[p[2]];
        }
        for (size_t j = cnt; j < 8; ++j) lr[j] = lg[j] = lb[j] = 0.0f;
        __m256 r = _mm256_load_ps(lr), g = _mm256_load_ps(lg), b = _mm256_load_ps(lb);
        __m256 l_ = avx2_cbrt_pos(_mm256_fmadd_ps(_mm256_set1_ps(0.4122214708f), r,
                    _mm256_fmadd_ps(_mm256_set1_ps(0.5363325363f), g, _mm256_mul_ps(_mm256_set1_ps(0.0514459929f), b))));
        __m256 m_ = avx2_cbrt_pos(_mm256_fmadd_ps(_mm256_set1_ps(0.2119034982f), r,
                    _mm256_fmadd_ps(_mm256_set1_ps(0.6806995451f), g, _mm256_mul_ps(_mm256_set1_ps(0.1073969566f), b))));
        __m256 s_ = avx2_cbrt_pos(_mm256_fmadd_ps(_mm256_set1_ps(0.0883024619f), r,
                    _mm256_fmadd_ps(_mm256_set1_ps(0.2817188376f), g, _mm256_mul_ps(_mm256_set1_ps(0.6299787005f), b))));
        if (is_lightness) {
            __m256 L = _mm256_fmadd_ps(_mm256_set1_ps(0.2104542553f), l_,
                       _mm256_fmadd_ps(_mm256_set1_ps(0.7936177850f), m_, _mm256_mul_ps(_mm256_set1_ps(-0.0040720468f), s_)));
            _mm256_store_ps(outv, _mm256_mul_ps(L, _mm256_set1_ps(65535.0f)));
        } else {
            __m256 A = _mm256_fmadd_ps(_mm256_set1_ps(1.9779984951f), l_,
                       _mm256_fmadd_ps(_mm256_set1_ps(-2.4285922050f), m_, _mm256_mul_ps(_mm256_set1_ps(0.4505937099f), s_)));
            __m256 B = _mm256_fmadd_ps(_mm256_set1_ps(0.0259040371f), l_,
                       _mm256_fmadd_ps(_mm256_set1_ps(0.7827717662f), m_, _mm256_mul_ps(_mm256_set1_ps(-0.8086757660f), s_)));
            __m256 C = _mm256_sqrt_ps(_mm256_fmadd_ps(A, A, _mm256_mul_ps(B, B)));
            _mm256_store_ps(outv, _mm256_mul_ps(C, _mm256_set1_ps(65535.0f / 0.4f)));
        }
        for (size_t j = 0; j < cnt; ++j) {
            int iv = static_cast<int>(outv[j] + 0.5f);
            key_out[i + j] = static_cast<uint16_t>(iv < 0 ? 0 : (iv > 65535 ? 65535 : iv));
        }
    }
}

static void avx2_resize_vert_accum(float* dst_row, const float* src_row, int floats, float w) noexcept {
    __m256 vw = _mm256_set1_ps(w);
    int f = 0;
    for (; f + 8 <= floats; f += 8) {
        __m256 a = _mm256_loadu_ps(dst_row + f);
        __m256 b = _mm256_loadu_ps(src_row + f);
        _mm256_storeu_ps(dst_row + f, _mm256_fmadd_ps(b, vw, a));
    }
    for (; f < floats; ++f) dst_row[f] += src_row[f] * w;
}

// 8-Wide AVX2+FMA3 3D PGA Motor Batch Sandwich Product (18 FLOPs/point)
// x' = x + 2 * [a x (a x x - s*x + b) - s*b - p*a]
static void avx2_pga_batch_transform(const float m8[8], const float* in_xyz, float* out_xyz, int count) noexcept {
    const float s = m8[0], a1 = m8[1], a2 = m8[2], a3 = m8[3];
    const float b1 = m8[4], b2 = m8[5], b3 = m8[6], p  = m8[7];
    const float tx = 2.0f * (a2 * b3 - a3 * b2 - s * b1 - p * a1);
    const float ty = 2.0f * (a3 * b1 - a1 * b3 - s * b2 - p * a2);
    const float tz = 2.0f * (a1 * b2 - a2 * b1 - s * b3 - p * a3);

    const __m256 vs = _mm256_set1_ps(s);
    const __m256 va1 = _mm256_set1_ps(a1), va2 = _mm256_set1_ps(a2), va3 = _mm256_set1_ps(a3);
    const __m256 vtx = _mm256_set1_ps(tx), vty = _mm256_set1_ps(ty), vtz = _mm256_set1_ps(tz);
    const __m256 TWO = _mm256_set1_ps(2.0f);

    alignas(32) float px[8], py[8], pz[8], rx[8], ry[8], rz[8];
    int i = 0;
    for (; i + 8 <= count; i += 8) {
        for (int k = 0; k < 8; ++k) {
            px[k] = in_xyz[(i + k) * 3 + 0];
            py[k] = in_xyz[(i + k) * 3 + 1];
            pz[k] = in_xyz[(i + k) * 3 + 2];
        }
        __m256 x = _mm256_load_ps(px), y = _mm256_load_ps(py), z = _mm256_load_ps(pz);
        // u = a x x - s*x
        __m256 ux = _mm256_fnmadd_ps(vs, x, _mm256_fmsub_ps(va2, z, _mm256_mul_ps(va3, y)));
        __m256 uy = _mm256_fnmadd_ps(vs, y, _mm256_fmsub_ps(va3, x, _mm256_mul_ps(va1, z)));
        __m256 uz = _mm256_fnmadd_ps(vs, z, _mm256_fmsub_ps(va1, y, _mm256_mul_ps(va2, x)));
        // a x u
        __m256 cx = _mm256_fmsub_ps(va2, uz, _mm256_mul_ps(va3, uy));
        __m256 cy = _mm256_fmsub_ps(va3, ux, _mm256_mul_ps(va1, uz));
        __m256 cz = _mm256_fmsub_ps(va1, uy, _mm256_mul_ps(va2, ux));
        _mm256_store_ps(rx, _mm256_add_ps(_mm256_fmadd_ps(TWO, cx, x), vtx));
        _mm256_store_ps(ry, _mm256_add_ps(_mm256_fmadd_ps(TWO, cy, y), vty));
        _mm256_store_ps(rz, _mm256_add_ps(_mm256_fmadd_ps(TWO, cz, z), vtz));
        for (int k = 0; k < 8; ++k) {
            out_xyz[(i + k) * 3 + 0] = rx[k];
            out_xyz[(i + k) * 3 + 1] = ry[k];
            out_xyz[(i + k) * 3 + 2] = rz[k];
        }
    }
    for (; i < count; ++i) {
        float x = in_xyz[i * 3 + 0], y = in_xyz[i * 3 + 1], z = in_xyz[i * 3 + 2];
        float ux = a2 * z - a3 * y - s * x;
        float uy = a3 * x - a1 * z - s * y;
        float uz = a1 * y - a2 * x - s * z;
        out_xyz[i * 3 + 0] = x + 2.0f * (a2 * uz - a3 * uy) + tx;
        out_xyz[i * 3 + 1] = y + 2.0f * (a3 * ux - a1 * uz) + ty;
        out_xyz[i * 3 + 2] = z + 2.0f * (a1 * uy - a2 * ux) + tz;
    }
}

// 8-Wide AVX2+FMA3 Closed-Form 2x2 Polar Decomposition + Fixed-Corotated Kirchhoff Stress
static void avx2_mpm_polar_jelly_batch(const float* f00, const float* f01, const float* f10, const float* f11,
                                       int n, float mu0, float lam0, float stress_scale,
                                       float* s00, float* s01, float* s10, float* s11) noexcept {
    const __m256 v2mu = _mm256_set1_ps(2.0f * mu0);
    const __m256 vlam = _mm256_set1_ps(lam0);
    const __m256 vsc  = _mm256_set1_ps(stress_scale);
    const __m256 ONE  = _mm256_set1_ps(1.0f);
    const __m256 ZERO = _mm256_setzero_ps();
    const __m256 EPS  = _mm256_set1_ps(1e-20f);
    const __m256 HALF = _mm256_set1_ps(0.5f);
    const __m256 THREE = _mm256_set1_ps(3.0f);

    int i = 0;
    for (; i + 8 <= n; i += 8) {
        __m256 a = _mm256_loadu_ps(f00 + i);
        __m256 b = _mm256_loadu_ps(f01 + i);
        __m256 c = _mm256_loadu_ps(f10 + i);
        __m256 d = _mm256_loadu_ps(f11 + i);

        __m256 x = _mm256_add_ps(a, d);
        __m256 y = _mm256_sub_ps(c, b);
        __m256 d2 = _mm256_fmadd_ps(x, x, _mm256_mul_ps(y, y));
        __m256 valid = _mm256_cmp_ps(d2, EPS, _CMP_GT_OQ);
        __m256 safe_d2 = _mm256_max_ps(d2, EPS);
        // Fast rsqrt + 1 Newton-Raphson refinement -> full FP32 accuracy
        __m256 r = _mm256_rsqrt_ps(safe_d2);
        r = _mm256_mul_ps(_mm256_mul_ps(HALF, r), _mm256_fnmadd_ps(_mm256_mul_ps(safe_d2, r), r, THREE));
        __m256 cr = _mm256_blendv_ps(ONE, _mm256_mul_ps(x, r), valid);
        __m256 sr = _mm256_blendv_ps(ZERO, _mm256_mul_ps(y, r), valid);

        // R = [cr, -sr; sr, cr]; D = F - R
        __m256 d00 = _mm256_sub_ps(a, cr);
        __m256 d01 = _mm256_add_ps(b, sr);
        __m256 d10 = _mm256_sub_ps(c, sr);
        __m256 d11 = _mm256_sub_ps(d, cr);

        // J = a*d - b*c; p = lam0 * (J - 1) * J
        __m256 J = _mm256_fmsub_ps(a, d, _mm256_mul_ps(b, c));
        __m256 pres = _mm256_mul_ps(vlam, _mm256_mul_ps(_mm256_sub_ps(J, ONE), J));

        // tau = 2*mu0 * D * F^T + pres * I; S = stress_scale * tau
        __m256 t00 = _mm256_fmadd_ps(v2mu, _mm256_fmadd_ps(d00, a, _mm256_mul_ps(d01, b)), pres);
        __m256 t01 = _mm256_mul_ps(v2mu, _mm256_fmadd_ps(d00, c, _mm256_mul_ps(d01, d)));
        __m256 t10 = _mm256_mul_ps(v2mu, _mm256_fmadd_ps(d10, a, _mm256_mul_ps(d11, b)));
        __m256 t11 = _mm256_fmadd_ps(v2mu, _mm256_fmadd_ps(d10, c, _mm256_mul_ps(d11, d)), pres);

        _mm256_storeu_ps(s00 + i, _mm256_mul_ps(vsc, t00));
        _mm256_storeu_ps(s01 + i, _mm256_mul_ps(vsc, t01));
        _mm256_storeu_ps(s10 + i, _mm256_mul_ps(vsc, t10));
        _mm256_storeu_ps(s11 + i, _mm256_mul_ps(vsc, t11));
    }
    for (; i < n; ++i) {
        float a = f00[i], b = f01[i], c = f10[i], d = f11[i];
        float x = a + d, y = c - b, d2 = x * x + y * y;
        float cr = 1.0f, sr = 0.0f;
        if (d2 > 1e-20f) { float inv = 1.0f / std::sqrt(d2); cr = x * inv; sr = y * inv; }
        float d00 = a - cr, d01 = b + sr, d10 = c - sr, d11 = d - cr;
        float J = a * d - b * c;
        float pres = lam0 * (J - 1.0f) * J;
        s00[i] = stress_scale * (2.0f * mu0 * (d00 * a + d01 * b) + pres);
        s01[i] = stress_scale * (2.0f * mu0 * (d00 * c + d01 * d));
        s10[i] = stress_scale * (2.0f * mu0 * (d10 * a + d11 * b));
        s11[i] = stress_scale * (2.0f * mu0 * (d10 * c + d11 * d) + pres);
    }
}

}

void register_avx2_kernels(SimdKernels& k) noexcept {
    k.simplex2s_2d_batch     = avx2_simplex2s_2d_batch;
    k.simplex2s_3d_batch     = avx2_simplex2s_3d_batch;
    k.curl_noise_3d_batch    = avx2_curl_noise_3d_batch;
    k.particle_step_soa      = avx2_particle_step_soa;
    k.rgba_to_oklab_batch    = avx2_rgba_to_oklab_batch;
    k.oklab_to_rgba_batch    = avx2_oklab_to_rgba_batch;
    k.agx_tonemap_rgba_batch = avx2_agx_tonemap_rgba_batch;
    k.fft_radix2_stage       = avx2_fft_radix2_stage;
    k.raster_shade_span      = avx2_raster_shade_span;
    k.pixel_sort_luma_mask   = avx2_pixel_sort_luma_mask;
    k.pixel_sort_oklab_keys  = avx2_pixel_sort_oklab_keys;
    k.resize_vert_accum      = avx2_resize_vert_accum;
    k.pga_batch_transform    = avx2_pga_batch_transform;
    k.mpm_polar_jelly_batch  = avx2_mpm_polar_jelly_batch;
}

}
