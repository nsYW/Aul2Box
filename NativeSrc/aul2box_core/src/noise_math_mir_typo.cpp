#include "aul2box_common.hpp"
#include <string_view>
#include <d2d1.h>
#include <dwrite.h>
#include <atomic>
#include <numeric>

namespace sgfx {

namespace {

static inline uint32_t hash2_u32(int ix, int iy, uint32_t seed) noexcept {
    uint32_t h = seed ^ (static_cast<uint32_t>(ix) * 0x27D4EB2Du) ^ (static_cast<uint32_t>(iy) * 0x165667B1u);
    h ^= h >> 15; h *= 0x85EBCA6Bu;
    h ^= h >> 13; h *= 0xC2B2AE35u;
    h ^= h >> 16;
    return h;
}

static inline uint32_t hash3_u32(int ix, int iy, int iz, uint32_t seed) noexcept {
    uint32_t h = seed ^ (static_cast<uint32_t>(ix) * 0x27D4EB2Du)
                      ^ (static_cast<uint32_t>(iy) * 0x165667B1u)
                      ^ (static_cast<uint32_t>(iz) * 0x9E3779B9u);
    h ^= h >> 15; h *= 0x85EBCA6Bu;
    h ^= h >> 13; h *= 0xC2B2AE35u;
    h ^= h >> 16;
    return h;
}

static inline uint32_t hash4_u32(int ix, int iy, int iz, int iw, uint32_t seed) noexcept {
    uint32_t h = seed ^ (static_cast<uint32_t>(ix) * 0x27D4EB2Du)
                      ^ (static_cast<uint32_t>(iy) * 0x165667B1u)
                      ^ (static_cast<uint32_t>(iz) * 0x9E3779B9u)
                      ^ (static_cast<uint32_t>(iw) * 0x85EBCA6Bu);
    h ^= h >> 15; h *= 0x85EBCA6Bu;
    h ^= h >> 13; h *= 0xC2B2AE35u;
    h ^= h >> 16;
    return h;
}

static constexpr float SG2_X[16] = {
     1.00000000f,  0.92387953f,  0.70710678f,  0.38268343f,
     0.00000000f, -0.38268343f, -0.70710678f, -0.92387953f,
    -1.00000000f, -0.92387953f, -0.70710678f, -0.38268343f,
     0.00000000f,  0.38268343f,  0.70710678f,  0.92387953f
};
static constexpr float SG2_Y[16] = {
     0.00000000f,  0.38268343f,  0.70710678f,  0.92387953f,
     1.00000000f,  0.92387953f,  0.70710678f,  0.38268343f,
     0.00000000f, -0.38268343f, -0.70710678f, -0.92387953f,
    -1.00000000f, -0.92387953f, -0.70710678f, -0.38268343f
};

static constexpr float SG3_X[16] = {
     0.70710678f, -0.70710678f,  0.70710678f, -0.70710678f,
     0.70710678f, -0.70710678f,  0.70710678f, -0.70710678f,
     0.00000000f,  0.00000000f,  0.00000000f,  0.00000000f,
     0.57735027f, -0.57735027f,  0.57735027f, -0.57735027f
};
static constexpr float SG3_Y[16] = {
     0.70710678f,  0.70710678f, -0.70710678f, -0.70710678f,
     0.00000000f,  0.00000000f,  0.00000000f,  0.00000000f,
     0.70710678f, -0.70710678f,  0.70710678f, -0.70710678f,
     0.57735027f,  0.57735027f, -0.57735027f, -0.57735027f
};
static constexpr float SG3_Z[16] = {
     0.00000000f,  0.00000000f,  0.00000000f,  0.00000000f,
     0.70710678f,  0.70710678f, -0.70710678f, -0.70710678f,
     0.70710678f,  0.70710678f, -0.70710678f, -0.70710678f,
     0.57735027f, -0.57735027f, -0.57735027f,  0.57735027f
};

}

void simplex2s_2d_eval(float x, float y, uint32_t seed, float& out_v, float& out_dx, float& out_dy) noexcept {
    if (!std::isfinite(x) || !std::isfinite(y) || std::fabs(x) > 1e7f || std::fabs(y) > 1e7f) {
        out_v = 0.0f; out_dx = 0.0f; out_dy = 0.0f;
        return;
    }
    constexpr float SKEW   = 0.366025403784439f;
    constexpr float UNSKEW = 0.211324865405187f;
    constexpr float R2     = 0.666666666666667f;
    constexpr float NORM   = 18.24196194486065f;

    float s = (x + y) * SKEW;
    float xs = x + s, ys = y + s;
    int xsb = static_cast<int>(std::floor(xs));
    int ysb = static_cast<int>(std::floor(ys));
    float xi = xs - xsb, yi = ys - ysb;
    float t = (xi + yi) * UNSKEW;
    float dx0 = xi - t, dy0 = yi - t;

    float val = 0.0f, gdx = 0.0f, gdy = 0.0f;
    auto contrib = [&](int ix, int iy, float dx, float dy) noexcept {
        float a = R2 - (dx * dx + dy * dy);
        if (!(a > 0.0f)) return;
        float a2 = a * a, a3 = a2 * a, a4 = a2 * a2;
        uint32_t h = hash2_u32(ix, iy, seed) & 15u;
        float gx = SG2_X[h], gy = SG2_Y[h];
        float ext = gx * dx + gy * dy;
        val += a4 * ext;
        float f = 8.0f * ext;
        gdx += a3 * (a * gx - f * dx);
        gdy += a3 * (a * gy - f * dy);
    };

    contrib(xsb, ysb, dx0, dy0);
    contrib(xsb + 1, ysb, dx0 - (1.0f - UNSKEW), dy0 + UNSKEW);
    contrib(xsb, ysb + 1, dx0 + UNSKEW, dy0 - (1.0f - UNSKEW));
    contrib(xsb + 1, ysb + 1, dx0 - (1.0f - 2.0f * UNSKEW), dy0 - (1.0f - 2.0f * UNSKEW));

    int ox, oy;
    if (xi + yi > 1.0f) {
        if (xi > yi) { ox = 2; oy = 1; } else { ox = 1; oy = 2; }
    } else {
        if (xi > yi) { ox = 0; oy = -1; } else { ox = -1; oy = 0; }
    }
    float ou = (ox + oy) * UNSKEW;
    contrib(xsb + ox, ysb + oy, dx0 - ox + ou, dy0 - oy + ou);

    out_v  = val * NORM;
    out_dx = gdx * NORM;
    out_dy = gdy * NORM;
}

void simplex2s_3d_eval(float x, float y, float z, uint32_t seed,
                       float& out_v, float& out_dx, float& out_dy, float& out_dz) noexcept {
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) ||
        std::fabs(x) > 1e7f || std::fabs(y) > 1e7f || std::fabs(z) > 1e7f) {
        out_v = 0.0f; out_dx = 0.0f; out_dy = 0.0f; out_dz = 0.0f;
        return;
    }
    constexpr float TWO_THIRDS = 0.6666666666666667f;
    constexpr float R2 = 0.75f;
    constexpr float NORM = 8.0f;

    float r = (x + y + z) * TWO_THIRDS;
    float xr = r - x, yr = r - y, zr = r - z;
    float val = 0.0f, gx_acc = 0.0f, gy_acc = 0.0f, gz_acc = 0.0f;

    auto eval_cubic = [&](float px, float py, float pz, uint32_t sub_seed) noexcept {
        int bx = static_cast<int>(std::floor(px));
        int by = static_cast<int>(std::floor(py));
        int bz = static_cast<int>(std::floor(pz));
        float fx0 = px - bx, fy0 = py - by, fz0 = pz - bz;
        for (int c = 0; c < 8; ++c) {
            int ix = bx + (c & 1), iy = by + ((c >> 1) & 1), iz = bz + ((c >> 2) & 1);
            float dx = fx0 - (c & 1), dy = fy0 - ((c >> 1) & 1), dz = fz0 - ((c >> 2) & 1);
            float a = R2 - (dx * dx + dy * dy + dz * dz);
            if (!(a > 0.0f)) continue;
            float a2 = a * a, a3 = a2 * a, a4 = a2 * a2;
            uint32_t h = hash3_u32(ix, iy, iz, sub_seed) & 15u;
            float gx = SG3_X[h], gy = SG3_Y[h], gz = SG3_Z[h];
            float ext = gx * dx + gy * dy + gz * dz;
            val += a4 * ext;
            float f = 8.0f * ext;
            gx_acc += a3 * (a * gx - f * dx);
            gy_acc += a3 * (a * gy - f * dy);
            gz_acc += a3 * (a * gz - f * dz);
        }
    };
    eval_cubic(xr, yr, zr, seed);
    eval_cubic(xr + 0.5f, yr + 0.5f, zr + 0.5f, seed ^ 0x517CC1B7u);

    float gr = (gx_acc + gy_acc + gz_acc) * TWO_THIRDS;
    out_v  = val * NORM;
    out_dx = (gr - gx_acc) * NORM;
    out_dy = (gr - gy_acc) * NORM;
    out_dz = (gr - gz_acc) * NORM;
}

void simplex2s_4d_eval(float x, float y, float z, float w, uint32_t seed,
                       float& out_v, float& out_dx, float& out_dy, float& out_dz, float& out_dw) noexcept {
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) || !std::isfinite(w) ||
        std::fabs(x) > 1e7f || std::fabs(y) > 1e7f || std::fabs(z) > 1e7f || std::fabs(w) > 1e7f) {
        out_v = 0.0f; out_dx = 0.0f; out_dy = 0.0f; out_dz = 0.0f; out_dw = 0.0f;
        return;
    }
    constexpr float R2 = 0.85f;
    constexpr float NORM = 5.5f;
    // Orthogonal 4x4 Hadamard involution H = 0.5 * [[1,1,1,1],[1,-1,1,-1],[1,1,-1,-1],[1,-1,-1,1]] (H^T = H, H^2 = I)
    float xr = 0.5f * (x + y + z + w);
    float yr = 0.5f * (x - y + z - w);
    float zr = 0.5f * (x + y - z - w);
    float wr = 0.5f * (x - y - z + w);

    float val = 0, gx_a = 0, gy_a = 0, gz_a = 0, gw_a = 0;
    auto eval_hc = [&](float px, float py, float pz, float pw, uint32_t sd) noexcept {
        int bx = static_cast<int>(std::floor(px)), by = static_cast<int>(std::floor(py));
        int bz = static_cast<int>(std::floor(pz)), bw = static_cast<int>(std::floor(pw));
        float fx = px - bx, fy = py - by, fz = pz - bz, fw = pw - bw;
        for (int c = 0; c < 16; ++c) {
            int ix = bx + (c & 1), iy = by + ((c >> 1) & 1), iz = bz + ((c >> 2) & 1), iw = bw + ((c >> 3) & 1);
            float dx = fx - (c & 1), dy = fy - ((c >> 1) & 1), dz = fz - ((c >> 2) & 1), dw = fw - ((c >> 3) & 1);
            float a = R2 - (dx * dx + dy * dy + dz * dz + dw * dw);
            if (!(a > 0.0f)) continue;
            float a2 = a * a, a3 = a2 * a, a4 = a2 * a2;
            uint32_t h = hash4_u32(ix, iy, iz, iw, sd);
            float gx = (h & 1u) ? 0.5f : -0.5f;
            float gy = (h & 2u) ? 0.5f : -0.5f;
            float gz = (h & 4u) ? 0.5f : -0.5f;
            float gw = (h & 8u) ? 0.5f : -0.5f;
            float ext = gx * dx + gy * dy + gz * dz + gw * dw;
            val += a4 * ext;
            float f = 8.0f * ext;
            gx_a += a3 * (a * gx - f * dx);
            gy_a += a3 * (a * gy - f * dy);
            gz_a += a3 * (a * gz - f * dz);
            gw_a += a3 * (a * gw - f * dw);
        }
    };
    eval_hc(xr, yr, zr, wr, seed);
    eval_hc(xr + 0.5f, yr + 0.5f, zr + 0.5f, wr + 0.5f, seed ^ 0x517CC1B7u);

    out_v  = val * NORM;
    out_dx = 0.5f * (gx_a + gy_a + gz_a + gw_a) * NORM;
    out_dy = 0.5f * (gx_a - gy_a + gz_a - gw_a) * NORM;
    out_dz = 0.5f * (gx_a + gy_a - gz_a - gw_a) * NORM;
    out_dw = 0.5f * (gx_a - gy_a - gz_a + gw_a) * NORM;
}

void curl_noise_3d_eval(float x, float y, float z, uint32_t seed, float freq,
                        float& vx, float& vy, float& vz) noexcept {
    float px = x * freq, py = y * freq, pz = z * freq;
    float v0, dx0, dy0, dz0, v1, dx1, dy1, dz1, v2, dx2, dy2, dz2;
    simplex2s_3d_eval(px, py, pz, seed, v0, dx0, dy0, dz0);
    simplex2s_3d_eval(px + 31.415927f, py - 31.415927f, pz, seed ^ 0x9E3779B9u, v1, dx1, dy1, dz1);
    simplex2s_3d_eval(px, py + 71.828183f, pz - 71.828183f, seed ^ 0x85EBCA6Bu, v2, dx2, dy2, dz2);
    vx = (dy2 - dz1) * freq;
    vy = (dz0 - dx2) * freq;
    vz = (dx1 - dy0) * freq;
}

void eigen_sym_3x3(const double A_in[9], double evals[3], double evecs[9]) noexcept {
    double scale = 0;
    for (int i = 0; i < 9; ++i) scale = std::max(scale, std::abs(A_in[i]));
    double A[3][3] = {
        {A_in[0], A_in[1], A_in[2]},
        {A_in[3], A_in[4], A_in[5]},
        {A_in[6], A_in[7], A_in[8]}
    };
    if (scale > 0) for (auto& row : A) for (double& v : row) v /= scale;
    double V[3][3] = {{1,0,0}, {0,1,0}, {0,0,1}};
    for (int sweep = 0; sweep < 25; ++sweep) {
        double off = std::fabs(A[0][1]) + std::fabs(A[0][2]) + std::fabs(A[1][2]);
        if (off < 1e-14) break;
        const int pairs[3][2] = {{0,1}, {0,2}, {1,2}};
        for (int k = 0; k < 3; ++k) {
            int p = pairs[k][0], q = pairs[k][1];
            double apq = A[p][q];
            if (std::fabs(apq) < 1e-15) continue;
            double tau = (A[q][q] - A[p][p]) / (2.0 * apq);
            double t = (tau >= 0.0) ? (1.0 / (tau + std::sqrt(1.0 + tau * tau)))
                                    : (-1.0 / (-tau + std::sqrt(1.0 + tau * tau)));
            double c = 1.0 / std::sqrt(1.0 + t * t);
            double s = t * c;
            double app = A[p][p], aqq = A[q][q];
            A[p][p] = app - t * apq;
            A[q][q] = aqq + t * apq;
            A[p][q] = A[q][p] = 0.0;
            for (int r = 0; r < 3; ++r) {
                if (r != p && r != q) {
                    double arp = A[r][p], arq = A[r][q];
                    A[r][p] = A[p][r] = c * arp - s * arq;
                    A[r][q] = A[q][r] = s * arp + c * arq;
                }
                double vrp = V[r][p], vrq = V[r][q];
                V[r][p] = c * vrp - s * vrq;
                V[r][q] = s * vrp + c * vrq;
            }
        }
    }
    int ord[3] = {0, 1, 2};
    double d[3] = {A[0][0], A[1][1], A[2][2]};
    if (d[ord[0]] < d[ord[1]]) std::swap(ord[0], ord[1]);
    if (d[ord[1]] < d[ord[2]]) std::swap(ord[1], ord[2]);
    if (d[ord[0]] < d[ord[1]]) std::swap(ord[0], ord[1]);
    for (int j = 0; j < 3; ++j) {
        evals[j] = d[ord[j]] * scale;
        for (int i = 0; i < 3; ++i) evecs[i * 3 + j] = V[i][ord[j]];
    }
}

// One-sided Jacobi: avoid squaring the condition number in both SVD and DLT.
// Input is row-major and column-scaled only by a common normalization.
template<int N>
static void orthogonalize_columns(double* a, int rows, double* v, double* sigma) noexcept {
    std::fill_n(v, N*N, 0.0);
    for (int i = 0; i < N; ++i) v[i*N+i] = 1;
    constexpr double eps = std::numeric_limits<double>::epsilon();
    for (int sweep = 0; sweep < 48; ++sweep) {
        bool rotated = false;
        for (int p = 0; p < N; ++p) for (int q = p+1; q < N; ++q) {
            double pp = 0, qq = 0, pq = 0;
            for (int i = 0; i < rows; ++i) {
                const double x = a[i*N+p], y = a[i*N+q];
                pp += x*x; qq += y*y; pq += x*y;
            }
            if (std::abs(pq) <= 8*eps*std::sqrt(pp)*std::sqrt(qq) || pp == 0 || qq == 0) continue;
            const double delta = qq - pp;
            const double t = 2*pq / (delta + std::copysign(std::hypot(delta, 2*pq), delta));
            const double c = 1/std::hypot(1.0, t), s = t*c;
            const auto rotate = [&](double* m, int n) {
                for (int i = 0; i < n; ++i) {
                    double& x = m[i*N+p];
                    double& y = m[i*N+q];
                    const double nx = c*x - s*y;
                    y = s*x + c*y;
                    x = nx;
                }
            };
            rotate(a, rows);
            rotate(v, N);
            rotated = true;
        }
        if (!rotated) break;
    }
    for (int j = 0; j < N; ++j) {
        double n = 0;
        for (int i = 0; i < rows; ++i) n += a[i*N+j]*a[i*N+j];
        sigma[j] = std::sqrt(n);
    }
    for (int j = 0; j < N; ++j) {
        int k = j;
        for (int i = j+1; i < N; ++i) if (sigma[i] > sigma[k]) k = i;
        if (k == j) continue;
        std::swap(sigma[j],sigma[k]);
        // Signed swaps keep det(V) positive, as expected by Kabsch.
        const auto exchange = [&](double* m, int n) {
            for (int i = 0; i < n; ++i) {
                std::swap(m[i*N+j], m[i*N+k]);
                m[i*N+k] = -m[i*N+k];
            }
        };
        exchange(a, rows);
        exchange(v, N);
    }
}

void svd_3x3(const double A[9], double U[9], double S[3], double V[9]) noexcept {
    double scale = 0, B[9];
    for (int i = 0; i < 9; ++i) scale = std::max(scale, std::abs(A[i]));
    for (int i = 0; i < 9; ++i) B[i] = scale > 0 ? A[i]/scale : 0;
    orthogonalize_columns<3>(B, 3, V, S);
    auto col_norm = [&](int i) { return S[i]; };
    double n0 = col_norm(0);
    if (n0 > 0.0) {
        for (int i = 0; i < 3; ++i) U[i * 3 + 0] = B[i * 3 + 0] / n0;
    } else {
        U[0] = 1; U[3] = 0; U[6] = 0;
    }
    double dp = U[0] * B[1] + U[3] * B[4] + U[6] * B[7];
    double u1[3] = {B[1] - dp * U[0], B[4] - dp * U[3], B[7] - dp * U[6]};
    double n1 = std::sqrt(u1[0] * u1[0] + u1[1] * u1[1] + u1[2] * u1[2]);
    if (n1 > 8 * std::numeric_limits<double>::epsilon()) {
        U[1] = u1[0] / n1; U[4] = u1[1] / n1; U[7] = u1[2] / n1;
    } else {
        double t[3] = {std::fabs(U[0]) < 0.9 ? 1.0 : 0.0, std::fabs(U[0]) < 0.9 ? 0.0 : 1.0, 0.0};
        double d0 = t[0] * U[0] + t[1] * U[3] + t[2] * U[6];
        u1[0] = t[0] - d0 * U[0]; u1[1] = t[1] - d0 * U[3]; u1[2] = t[2] - d0 * U[6];
        double l = std::sqrt(u1[0] * u1[0] + u1[1] * u1[1] + u1[2] * u1[2]);
        U[1] = u1[0] / l; U[4] = u1[1] / l; U[7] = u1[2] / l;
    }
    double c2[3] = {
        U[3] * U[7] - U[6] * U[4],
        U[6] * U[1] - U[0] * U[7],
        U[0] * U[4] - U[3] * U[1]
    };
    double align = c2[0] * B[2] + c2[1] * B[5] + c2[2] * B[8];
    if (align < 0.0) {
        U[2] = -c2[0]; U[5] = -c2[1]; U[8] = -c2[2];
    } else {
        U[2] = c2[0];  U[5] = c2[1];  U[8] = c2[2];
    }
    for (int i = 0; i < 3; ++i) S[i] *= scale;
}

void compute_bishop_rmf(const std::vector<Vec3>& pts, const Vec3& init_up,
                        std::vector<Vec3>& out_t, std::vector<Vec3>& out_n, std::vector<Vec3>& out_b) {
    size_t n = pts.size();
    out_t.resize(n); out_n.resize(n); out_b.resize(n);
    if (n == 0) return;
    if (n == 1) { out_t[0] = {1, 0, 0}; out_n[0] = {0, 1, 0}; out_b[0] = {0, 0, 1}; return; }

    for (size_t i = 0; i < n; ++i) {
        if (i == 0) out_t[i] = normalize(pts[1] - pts[0]);
        else if (i + 1 == n) out_t[i] = normalize(pts[n - 1] - pts[n - 2]);
        else out_t[i] = normalize(pts[i + 1] - pts[i - 1]);
    }
    Vec3 up = normalize(init_up);
    if (std::fabs(dot(up, out_t[0])) > 0.99f) up = {1.0f, 0.0f, 0.0f};
    if (std::fabs(dot(up, out_t[0])) > 0.99f) up = {0.0f, 0.0f, 1.0f};
    out_n[0] = normalize(up - out_t[0] * dot(up, out_t[0]));
    out_b[0] = cross(out_t[0], out_n[0]);

    for (size_t i = 0; i + 1 < n; ++i) {
        Vec3 v1 = pts[i + 1] - pts[i];
        float c1 = dot(v1, v1);
        Vec3 rL = out_n[i], tL = out_t[i];
        if (c1 > 1e-10f) {
            rL = out_n[i] - v1 * (2.0f * dot(v1, out_n[i]) / c1);
            tL = out_t[i] - v1 * (2.0f * dot(v1, out_t[i]) / c1);
        }
        Vec3 v2 = out_t[i + 1] - tL;
        float c2 = dot(v2, v2);
        Vec3 r_next = (c2 > 1e-10f) ? (rL - v2 * (2.0f * dot(v2, rL) / c2)) : rL;
        out_n[i + 1] = normalize(r_next - out_t[i + 1] * dot(r_next, out_t[i + 1]));
        out_b[i + 1] = cross(out_t[i + 1], out_n[i + 1]);
    }
}

void fft_radix2_inplace(float* re, float* im, int n, bool inverse) {
    if (n <= 1 || (n & (n - 1)) != 0) return;
    for (int i = 1, j = 0; i < n; ++i) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) { std::swap(re[i], re[j]); std::swap(im[i], im[j]); }
    }
    std::vector<float> tw_re(static_cast<size_t>(n / 2)), tw_im(static_cast<size_t>(n / 2));
    double sign = inverse ? 1.0 : -1.0;
    for (int half = 1; half < n; half <<= 1) {
        double step_ang = sign * PI_D / half;
        for (int j = 0; j < half; ++j) {
            double ang = j * step_ang;
            tw_re[j] = static_cast<float>(std::cos(ang));
            tw_im[j] = static_cast<float>(std::sin(ang));
        }
        active_simd().fft_radix2_stage(re, im, n, half, tw_re.data(), tw_im.data());
    }
    if (inverse) {
        float inv_n = 1.0f / n;
        for (int i = 0; i < n; ++i) { re[i] *= inv_n; im[i] *= inv_n; }
    }
}

namespace {

struct SplineResource : IManagedResource {
    int kind = 0; // 0=Centripetal Catmull-Rom, 1=Kochanek-Bartels TCB
    float T = 0, C = 0, B = 0;
    std::vector<Vec3> pts;
    std::vector<double> cum_len;

    size_t approx_bytes() const noexcept override {
        return sizeof(*this) + pts.size() * sizeof(Vec3) + cum_len.size() * sizeof(double);
    }

    Vec3 eval_seg(int seg, float u, Vec3* out_deriv = nullptr) const noexcept {
        int n = static_cast<int>(pts.size());
        Vec3 p0 = pts[std::max(0, seg - 1)];
        Vec3 p1 = pts[seg];
        Vec3 p2 = pts[std::min(n - 1, seg + 1)];
        Vec3 p3 = pts[std::min(n - 1, seg + 2)];

        Vec3 m1, m2;
        if (kind == 1) {
            m1 = (p1 - p0) * (0.5f * (1 - T) * (1 + C) * (1 + B))
               + (p2 - p1) * (0.5f * (1 - T) * (1 - C) * (1 - B));
            m2 = (p2 - p1) * (0.5f * (1 - T) * (1 - C) * (1 + B))
               + (p3 - p2) * (0.5f * (1 - T) * (1 + C) * (1 - B));
        } else { // Centripetal Catmull-Rom (alpha = 0.5, exact non-uniform tangent!)
            auto knot = [](const Vec3& a, const Vec3& b) noexcept {
                return std::pow(std::max(length(b - a), 1e-4f), 0.5f);
            };
            float dt0 = knot(p0, p1), dt1 = knot(p1, p2), dt2 = knot(p2, p3);
            m1 = ((p1 - p0) * (1.0f / dt0) - (p2 - p0) * (1.0f / (dt0 + dt1)) + (p2 - p1) * (1.0f / dt1)) * dt1;
            m2 = ((p2 - p1) * (1.0f / dt1) - (p3 - p1) * (1.0f / (dt1 + dt2)) + (p3 - p2) * (1.0f / dt2)) * dt1;
        }
        float u2 = u * u, u3 = u2 * u;
        float h00 = 2 * u3 - 3 * u2 + 1;
        float h10 = u3 - 2 * u2 + u;
        float h01 = -2 * u3 + 3 * u2;
        float h11 = u3 - u2;
        if (out_deriv) {
            float dh00 = 6 * u2 - 6 * u;
            float dh10 = 3 * u2 - 4 * u + 1;
            float dh01 = -6 * u2 + 6 * u;
            float dh11 = 3 * u2 - 2 * u;
            *out_deriv = p1 * dh00 + m1 * dh10 + p2 * dh01 + m2 * dh11;
        }
        return p1 * h00 + m1 * h10 + p2 * h01 + m2 * h11;
    }

    double seg_arclen(int seg, double u_end) const noexcept {
        static constexpr double GL_X[7] = {
            -0.9491079123427585, -0.7415311855993945, -0.4058451513773972,
             0.0,
             0.4058451513773972,  0.7415311855993945,  0.9491079123427585
        };
        static constexpr double GL_W[7] = {
             0.1294849661688697,  0.2797053914892766,  0.3818300505051189,
             0.4179591836734694,
             0.3818300505051189,  0.2797053914892766,  0.1294849661688697
        };
        double half = 0.5 * u_end;
        double sum = 0.0;
        for (int i = 0; i < 7; ++i) {
            float t = static_cast<float>(half * (GL_X[i] + 1.0));
            Vec3 d;
            eval_seg(seg, t, &d);
            sum += GL_W[i] * static_cast<double>(length(d));
        }
        return sum * half;
    }

    void build_arclen_table() {
        int nseg = std::max(0, static_cast<int>(pts.size()) - 1);
        cum_len.assign(static_cast<size_t>(nseg + 1), 0.0);
        for (int s = 0; s < nseg; ++s) cum_len[s + 1] = cum_len[s] + seg_arclen(s, 1.0);
    }
};

struct SecondOrderResource : IManagedResource {
    double f = 2.0, z = 0.5, r = 0.0;
    double xp = 0.0, y = 0.0, yd = 0.0;
    size_t approx_bytes() const noexcept override { return sizeof(*this); }

    double step(double x, double dt) noexcept {
        dt = std::max(dt, 1e-6);
        double omega = TAU_D * std::max(f, 1e-4);
        double k3 = (r * z) / omega;
        double xd = (x - xp) / dt;
        xp = x;

        double t1 = std::exp(-z * omega * dt);
        double t0 = t1 * t1;
        double t2 = 0.0;
        if (z < 1.0) {
            t2 = 2.0 * t1 * std::cos(dt * omega * std::sqrt(1.0 - z * z));
        } else if (z > 1.0) {
            double sq = std::sqrt(z * z - 1.0);
            t2 = std::exp(-(z - sq) * omega * dt) + std::exp(-(z + sq) * omega * dt);
        } else {
            t2 = 2.0 * t1;
        }
        double denom = std::max(1.0 + t0 - t2, 1e-12);
        double k2_ex = (dt * dt) / denom;
        double k1_ex = (dt * (1.0 - t0)) / denom;

        y = y + dt * yd;
        yd = yd + dt * (x + k3 * xd - y - k1_ex * yd) / k2_ex;
        y = safe_finite(y, x);
        yd = safe_finite(yd, 0.0);
        return y;
    }
};

struct OneEuroResource : IManagedResource {
    double f_min = 1.0, beta = 0.05, d_cut = 1.0;
    double x_hat = 0.0, dx_hat = 0.0;
    bool initialized = false;
    size_t approx_bytes() const noexcept override { return sizeof(*this); }

    static inline double alpha(double fc, double dt) noexcept {
        fc = safe_finite(fc, 1.0);
        double tau = 1.0 / (TAU_D * std::max(fc, 1e-6));
        return 1.0 / (1.0 + tau / std::max(dt, 1e-6));
    }

    double step(double x, double dt) noexcept {
        x = safe_finite(x, x_hat);
        if (!initialized) { x_hat = x; dx_hat = 0.0; initialized = true; return x_hat; }
        dt = std::max(safe_finite(dt, 1.0 / 60.0), 1e-6);
        double dx = safe_finite((x - x_hat) / dt, 0.0);
        double ad = alpha(d_cut, dt);
        dx_hat = safe_finite(ad * dx + (1.0 - ad) * dx_hat, 0.0);
        double fc = safe_finite(f_min + beta * std::fabs(dx_hat), f_min);
        double ax = alpha(fc, dt);
        x_hat = safe_finite(ax * x + (1.0 - ax) * x_hat, x);
        return x_hat;
    }
};

struct KalmanResource : IManagedResource {
    double x = 0.0, v = 0.0;
    double P[4] = {1.0, 0.0, 0.0, 1.0};
    double q = 0.01, r = 0.1;
    bool initialized = false;
    size_t approx_bytes() const noexcept override { return sizeof(*this); }

    void update(double z, double dt) noexcept {
        z = safe_finite(z, x);
        if (!initialized) { x = z; v = 0.0; initialized = true; return; }
        dt = std::max(safe_finite(dt, 1.0 / 60.0), 1e-5);
        x = safe_finite(x + v * dt, z);
        double p00 = P[0] + dt * (P[1] + P[2]) + dt * dt * P[3] + q * dt * dt * dt / 3.0;
        double p01 = P[1] + dt * P[3] + q * dt * dt / 2.0;
        double p10 = P[2] + dt * P[3] + q * dt * dt / 2.0;
        double p11 = P[3] + q * dt;
        double S = p00 + r;
        double k0 = p00 / S, k1 = p10 / S;
        double innov = safe_finite(z - x, 0.0);
        x = safe_finite(x + k0 * innov, z);
        v = safe_finite(v + k1 * innov, 0.0);
        double a = 1.0 - k0;
        double b = -k1;
        double np00 = a * a * p00 + k0 * k0 * r;
        double np01 = a * (b * p00 + p01) + k0 * k1 * r;
        double np11 = b * (b * p00 + p01) + (b * p10 + p11) + k1 * k1 * r;
        P[0] = np00; P[1] = np01; P[2] = np01; P[3] = np11;
    }
};

struct AudioMIRResource : IManagedResource {
    static constexpr int CQT_BINS = 84;
    double sample_rate = 48000.0;
    double f_min = 32.70319566257483;
    double prev_log_mag[CQT_BINS] = {};
    std::vector<double> flux_hist;
    double env_fast = 0.0, env_slow = 0.0;
    double est_bpm = 120.0;
    double beat_phase = 0.0;

    size_t approx_bytes() const noexcept override { return sizeof(*this) + flux_hist.size() * sizeof(double); }

    void compute_cqt(const std::vector<double>& pcm, double sr, double out_bins[CQT_BINS], double out_chroma[12]) {
        sample_rate = std::clamp(sr, 8000.0, 192000.0);
        int N = static_cast<int>(pcm.size());
        std::memset(out_bins, 0, CQT_BINS * sizeof(double));
        std::memset(out_chroma, 0, 12 * sizeof(double));
        if (N < 32) return;

        std::vector<std::vector<float>> oct_sig(7);
        oct_sig[6].resize(N);
        for (int i = 0; i < N; ++i) oct_sig[6][i] = static_cast<float>(safe_clamp(pcm[i], -1e18, 1e18, 0.0));
        double oct_sr[7];
        oct_sr[6] = sample_rate;

        for (int o = 5; o >= 0; --o) {
            const auto& prev = oct_sig[o + 1];
            int pn = static_cast<int>(prev.size());
            if (pn < 32) {
                oct_sig[o] = prev;
                oct_sr[o] = oct_sr[o + 1];
                continue;
            }
            int nn = pn / 2;
            oct_sig[o].resize(nn);
            oct_sr[o] = oct_sr[o + 1] * 0.5;
            for (int i = 0; i < nn; ++i) {
                int c = 2 * i;
                auto at = [&](int idx) noexcept { return prev[std::clamp(idx, 0, pn - 1)]; };
                oct_sig[o][i] = 0.0625f * (at(c - 2) + at(c + 2))
                              + 0.25f   * (at(c - 1) + at(c + 1))
                              + 0.375f  * at(c);
            }
        }

        const double Q = 1.0 / (std::pow(2.0, 1.0 / 12.0) - 1.0);
        for (int k = 0; k < CQT_BINS; ++k) {
            int oct = k / 12;
            double fk = f_min * std::pow(2.0, k / 12.0);
            const auto& sig = oct_sig[oct];
            double cur_sr = oct_sr[oct];
            int sn = static_cast<int>(sig.size());
            if (fk >= cur_sr * 0.49 || sn < 8) continue;

            int Nk = std::min(sn, std::max(16, static_cast<int>(std::ceil(Q * cur_sr / fk))));
            int start = sn - Nk;
            double re = 0.0, im = 0.0, wsum = 0.0;
            double step = TAU_D * fk / cur_sr;
            double inv_nm1 = TAU_D / std::max(1, Nk - 1);
            double cr = 1.0, ci = 0.0;
            double dr = std::cos(step), di = -std::sin(step);
            for (int n = 0; n < Nk; ++n) {
                double win = 0.54 - 0.46 * std::cos(n * inv_nm1);
                double s = sig[start + n] * win;
                re += s * cr;
                im += s * ci;
                wsum += win;
                double ncr = cr * dr - ci * di;
                double nci = cr * di + ci * dr;
                cr = ncr; ci = nci;
            }
            double mag = (wsum > 1e-9) ? (2.0 * std::hypot(re, im) / wsum) : 0.0;
            out_bins[k] = mag;
            out_chroma[k % 12] += mag;
        }
    }
};

struct PolyContour {
    std::vector<Vec2> pts;
};

struct ColoredSeg {
    Vec2 a, b;
    int color = 7;
};

static std::atomic<HMODULE> g_dwrite_mod{nullptr};
static std::mutex g_dwrite_mtx;

class WangGeometrySink final : public IDWriteGeometrySink {
public:
    double tol = 0.35;
    bool oom = false;
    std::vector<PolyContour> contours;
    PolyContour cur;
    Vec2 last_pt{0, 0};

    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(ID2D1SimplifiedGeometrySink) || riid == __uuidof(IDWriteGeometrySink)) {
            *ppv = this; return S_OK;
        }
        *ppv = nullptr; return E_NOINTERFACE;
    }
    void STDMETHODCALLTYPE SetFillMode(D2D1_FILL_MODE) override {}
    void STDMETHODCALLTYPE SetSegmentFlags(D2D1_PATH_SEGMENT) override {}

    void STDMETHODCALLTYPE BeginFigure(D2D1_POINT_2F start, D2D1_FIGURE_BEGIN) override {
        if (oom) return;
        try {
            cur.pts.clear();
            last_pt = {start.x, start.y};
            cur.pts.push_back(last_pt);
        } catch (...) {
            oom = true;
        }
    }
    void STDMETHODCALLTYPE AddLines(const D2D1_POINT_2F* points, UINT32 count) override {
        if (oom) return;
        try {
            for (UINT32 i = 0; i < count; ++i) {
                Vec2 p{points[i].x, points[i].y};
                if (dot(p - last_pt, p - last_pt) > 1e-6f) {
                    cur.pts.push_back(p);
                    last_pt = p;
                }
            }
        } catch (...) {
            oom = true;
        }
    }
    void STDMETHODCALLTYPE AddBeziers(const D2D1_BEZIER_SEGMENT* beziers, UINT32 count) override {
        if (oom) return;
        try {
            for (UINT32 i = 0; i < count; ++i) {
                Vec2 p0 = last_pt;
                Vec2 p1{beziers[i].point1.x, beziers[i].point1.y};
                Vec2 p2{beziers[i].point2.x, beziers[i].point2.y};
                Vec2 p3{beziers[i].point3.x, beziers[i].point3.y};
                // Wang's Formula Exact Closed-Form Adaptive Subdivision Count
                Vec2 d1 = p0 - p1 * 2.0f + p2;
                Vec2 d2 = p1 - p2 * 2.0f + p3;
                double m = std::max(std::hypot(d1.x, d1.y), std::hypot(d2.x, d2.y));
                int steps = std::clamp(static_cast<int>(std::ceil(std::sqrt(0.75 * m / std::max(tol, 0.05)))), 1, 32);
                for (int s = 1; s <= steps; ++s) {
                    float t = static_cast<float>(s) / steps;
                    float u = 1.0f - t;
                    Vec2 pt = p0 * (u * u * u) + p1 * (3.0f * u * u * t) + p2 * (3.0f * u * t * t) + p3 * (t * t * t);
                    cur.pts.push_back(pt);
                }
                last_pt = p3;
            }
        } catch (...) {
            oom = true;
        }
    }
    void STDMETHODCALLTYPE EndFigure(D2D1_FIGURE_END) override {
        if (oom) return;
        try {
            if (cur.pts.size() >= 3) {
                if (dot(cur.pts.front() - cur.pts.back(), cur.pts.front() - cur.pts.back()) < 1e-5f) {
                    cur.pts.pop_back();
                }
                if (cur.pts.size() >= 3) contours.push_back(cur);
            }
            cur.pts.clear();
        } catch (...) {
            oom = true;
        }
    }
    HRESULT STDMETHODCALLTYPE Close() override { return oom ? E_OUTOFMEMORY : S_OK; }
};

static bool extract_glyph_contours_dwrite(const std::wstring& font_name, uint32_t codepoint,
                                          float em_size, double tol, std::vector<PolyContour>& out,
                                          bool coverage_only = false, bool bold = false) {
    using PFN_DWriteCreateFactory = HRESULT(WINAPI*)(DWRITE_FACTORY_TYPE, REFIID, IUnknown**);
    HMODULE hmod = g_dwrite_mod.load(std::memory_order_acquire);
    if (!hmod) {
        std::lock_guard lk(g_dwrite_mtx);
        hmod = g_dwrite_mod.load(std::memory_order_relaxed);
        if (!hmod) {
            hmod = LoadLibraryExW(L"dwrite.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
            g_dwrite_mod.store(hmod, std::memory_order_release);
        }
    }
    if (!hmod) return false;
    auto fn = reinterpret_cast<PFN_DWriteCreateFactory>(GetProcAddress(hmod, "DWriteCreateFactory"));
    if (!fn) return false;

    IDWriteFactory* factory = nullptr;
    if (FAILED(fn(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(&factory))) || !factory)
        return false;

    bool ok = false;
    IDWriteFontCollection* col = nullptr;
    if (SUCCEEDED(factory->GetSystemFontCollection(&col, FALSE)) && col) {
        UINT32 idx = 0; BOOL exists = FALSE;
        col->FindFamilyName(font_name.c_str(), &idx, &exists);
        if (!exists) { idx = 0; }
        IDWriteFontFamily* fam = nullptr;
        if ((!coverage_only || exists) && SUCCEEDED(col->GetFontFamily(idx, &fam)) && fam) {
            IDWriteFont* font = nullptr;
            if (SUCCEEDED(fam->GetFirstMatchingFont(bold ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_REGULAR, DWRITE_FONT_STRETCH_NORMAL,
                                                    DWRITE_FONT_STYLE_NORMAL, &font)) && font) {
                IDWriteFontFace* face = nullptr;
                if (SUCCEEDED(font->CreateFontFace(&face)) && face) {
                    UINT16 glyph = 0;
                    if (SUCCEEDED(face->GetGlyphIndices(&codepoint, 1, &glyph)) && glyph != 0) {
                        if (coverage_only) {
                            ok = true;
                        } else {
                            WangGeometrySink sink;
                            sink.tol = tol;
                            if (SUCCEEDED(face->GetGlyphRunOutline(em_size, &glyph, nullptr, nullptr, 1, FALSE, FALSE, &sink)) && !sink.oom) {
                                out = std::move(sink.contours);
                                ok = !out.empty();
                            }
                        }
                    }
                    face->Release();
                }
                font->Release();
            }
            fam->Release();
        }
        col->Release();
    }
    factory->Release();
    return ok;
}

static bool extract_glyph_contours_gdi(const std::wstring& font_name, uint32_t codepoint,
                                       float em_size, std::vector<PolyContour>& out) {
    if (codepoint > 0xFFFFu || (codepoint >= 0xD800u && codepoint <= 0xDFFFu)) return false;
    em_size = safe_clamp_f(em_size, 1.0f, 4096.0f, 64.0f);
    struct GdiDcGuard {
        HDC dc = nullptr;
        HFONT font = nullptr;
        HGDIOBJ old = nullptr;
        ~GdiDcGuard() noexcept {
            if (dc && old && old != HGDI_ERROR) SelectObject(dc, old);
            if (font) DeleteObject(font);
            if (dc) DeleteDC(dc);
        }
    } gdi;
    gdi.dc = CreateCompatibleDC(nullptr);
    if (!gdi.dc) return false;
    gdi.font = CreateFontW(-static_cast<int>(em_size), 0, 0, 0, FW_REGULAR, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_OUTLINE_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, DEFAULT_PITCH, font_name.c_str());
    if (!gdi.font) return false;
    gdi.old = SelectObject(gdi.dc, gdi.font);
    MAT2 mat = {{0,1},{0,0},{0,0},{0,1}};
    GLYPHMETRICS gm{};
    DWORD sz = GetGlyphOutlineW(gdi.dc, codepoint, GGO_NATIVE, &gm, 0, nullptr, &mat);
    bool ok = false;
    if (sz > 0 && sz != GDI_ERROR) {
        std::vector<uint8_t> buf(sz);
        if (GetGlyphOutlineW(gdi.dc, codepoint, GGO_NATIVE, &gm, sz, buf.data(), &mat) != GDI_ERROR) {
            auto fx2f = [](FIXED f) noexcept { return float(f.value) + float(f.fract) / 65536.0f; };
            size_t pos = 0;
            while (pos + sizeof(TTPOLYGONHEADER) <= sz) {
                auto* hdr = reinterpret_cast<const TTPOLYGONHEADER*>(buf.data() + pos);
                if (hdr->cb < sizeof(TTPOLYGONHEADER) || hdr->cb > sz - pos) break;
                size_t end = pos + hdr->cb;
                PolyContour pc;
                Vec2 cur{fx2f(hdr->pfxStart.x), -fx2f(hdr->pfxStart.y)};
                pc.pts.push_back(cur);
                size_t cpos = pos + sizeof(TTPOLYGONHEADER);
                while (cpos + offsetof(TTPOLYCURVE, apfx) <= end) {
                    auto* cv = reinterpret_cast<const TTPOLYCURVE*>(buf.data() + cpos);
                    if (cv->cpfx < 1) break;
                    size_t step = sizeof(TTPOLYCURVE) + static_cast<size_t>(cv->cpfx - 1) * sizeof(POINTFX);
                    if (step > end - cpos) break;
                    if (cv->wType == TT_PRIM_LINE) {
                        for (WORD i = 0; i < cv->cpfx; ++i) {
                            cur = {fx2f(cv->apfx[i].x), -fx2f(cv->apfx[i].y)};
                            pc.pts.push_back(cur);
                        }
                    } else if (cv->wType == TT_PRIM_QSPLINE) {
                        for (WORD i = 0; i + 1 < cv->cpfx; ++i) {
                            Vec2 p1{fx2f(cv->apfx[i].x), -fx2f(cv->apfx[i].y)};
                            Vec2 p2{fx2f(cv->apfx[i + 1].x), -fx2f(cv->apfx[i + 1].y)};
                            if (i + 1 < cv->cpfx - 1) p2 = (p1 + p2) * 0.5f;
                            for (int s = 1; s <= 4; ++s) {
                                float t = s * 0.25f, u = 1.0f - t;
                                pc.pts.push_back(cur * (u * u) + p1 * (2.0f * u * t) + p2 * (t * t));
                            }
                            cur = p2;
                        }
                    } else if (cv->wType == TT_PRIM_CSPLINE) {
                        for (WORD i = 0; i + 2 < cv->cpfx; i += 3) {
                            Vec2 p1{fx2f(cv->apfx[i].x), -fx2f(cv->apfx[i].y)};
                            Vec2 p2{fx2f(cv->apfx[i + 1].x), -fx2f(cv->apfx[i + 1].y)};
                            Vec2 p3{fx2f(cv->apfx[i + 2].x), -fx2f(cv->apfx[i + 2].y)};
                            for (int s = 1; s <= 6; ++s) {
                                float t = static_cast<float>(s) / 6.0f, u = 1.0f - t;
                                pc.pts.push_back(cur * (u * u * u) + p1 * (3.0f * u * u * t) +
                                                 p2 * (3.0f * u * t * t) + p3 * (t * t * t));
                            }
                            cur = p3;
                        }
                    }
                    cpos += step;
                }
                while (pc.pts.size() > 1 && dot(pc.pts.front() - pc.pts.back(), pc.pts.front() - pc.pts.back()) < 1e-5f) {
                    pc.pts.pop_back();
                }
                if (pc.pts.size() >= 3) out.push_back(std::move(pc));
                pos = end;
            }
            ok = !out.empty();
        }
    }
    return ok;
}

static void generate_msdf_from_contours(const std::vector<PolyContour>& contours,
                                        PIXEL_RGBA* dst, int w, int h, float px_range) {
    float x0 = 1e20f, y0 = 1e20f, x1 = -1e20f, y1 = -1e20f;
    for (const auto& c : contours) {
        for (const auto& pt : c.pts) {
            x0 = std::min(x0, pt.x); y0 = std::min(y0, pt.y);
            x1 = std::max(x1, pt.x); y1 = std::max(y1, pt.y);
        }
    }
    float bw = std::max(x1 - x0, 1.0f), bh = std::max(y1 - y0, 1.0f);
    float pad = std::max(bw, bh) * 0.15f;
    x0 -= pad; y0 -= pad; x1 += pad; y1 += pad;
    bw = x1 - x0; bh = y1 - y0;
    float scale = std::min(std::max(1.0f, w - 2.0f) / bw, std::max(1.0f, h - 2.0f) / bh);
    float ox = (w - bw * scale) * 0.5f - x0 * scale;
    float oy = (h - bh * scale) * 0.5f - y0 * scale;

    std::vector<ColoredSeg> segs;
    const int palette[3] = {3, 6, 5};
    for (const auto& c : contours) {
        size_t n = c.pts.size();
        if (n < 3) continue;
        size_t seg_start = segs.size();
        int col_idx = 0;
        int corner_count = 0;
        for (size_t i = 0; i < n; ++i) {
            Vec2 a = {c.pts[i].x * scale + ox, c.pts[i].y * scale + oy};
            Vec2 b = {c.pts[(i + 1) % n].x * scale + ox, c.pts[(i + 1) % n].y * scale + oy};
            Vec2 p = {c.pts[(i + n - 1) % n].x * scale + ox, c.pts[(i + n - 1) % n].y * scale + oy};
            Vec2 d_prev = a - p, d_cur = b - a;
            float lp = std::hypot(d_prev.x, d_prev.y), lc = std::hypot(d_cur.x, d_cur.y);
            if (lc < 1e-4f) continue;
            if (lp > 1e-4f) {
                float cross_sin = std::fabs((d_prev.x * d_cur.y - d_prev.y * d_cur.x) / (lp * lc));
                float dp = (d_prev.x * d_cur.x + d_prev.y * d_cur.y) / (lp * lc);
                if (cross_sin > 0.35f || dp < 0.0f) {
                    col_idx = (col_idx + 1) % 3;
                    ++corner_count;
                }
            }
            segs.push_back({a, b, palette[col_idx]});
        }
        // Smooth contours with no detected sharp corners must populate all 3 channels (RGB=7)
        if (corner_count == 0) {
            for (size_t s = seg_start; s < segs.size(); ++s) segs[s].color = 7;
        }
    }

    auto point_seg_signed = [](const Vec2& p, const Vec2& a, const Vec2& b, float& ortho) noexcept -> float {
        Vec2 ab = b - a, ap = p - a;
        float ab2 = dot(ab, ab);
        float t = (ab2 > 1e-8f) ? std::clamp(dot(ap, ab) / ab2, 0.0f, 1.0f) : 0.0f;
        Vec2 closest = a + ab * t;
        Vec2 diff = p - closest;
        float dist = std::hypot(diff.x, diff.y);
        float cr = ab.x * ap.y - ab.y * ap.x;
        float sign = (cr >= 0.0f) ? 1.0f : -1.0f;
        float len_ab = std::sqrt(std::max(ab2, 1e-8f));
        ortho = (dist > 1e-6f) ? std::fabs(cr) / (len_ab * dist) : 0.0f;
        return sign * dist;
    };

    g_pool.parallel_for(h, 4, [&](int ry0, int ry1) {
        for (int y = ry0; y < ry1; ++y) {
            for (int x = 0; x < w; ++x) {
                Vec2 p{x + 0.5f, y + 0.5f};
                float best_d[3] = {1e9f, 1e9f, 1e9f};
                float best_o[3] = {-1.0f, -1.0f, -1.0f};
                int winding = 0;
                for (const auto& sg : segs) {
                    if ((sg.a.y <= p.y && sg.b.y > p.y) || (sg.b.y <= p.y && sg.a.y > p.y)) {
                        float xint = sg.a.x + (p.y - sg.a.y) * (sg.b.x - sg.a.x) / (sg.b.y - sg.a.y);
                        if (xint > p.x) winding += (sg.b.y > sg.a.y) ? 1 : -1;
                    }
                    float ortho = 0.0f;
                    float sd = point_seg_signed(p, sg.a, sg.b, ortho);
                    float ad = std::fabs(sd);
                    for (int ch = 0; ch < 3; ++ch) {
                        if (!(sg.color & (1 << ch))) continue;
                        float cur_ad = std::fabs(best_d[ch]);
                        if (ad < cur_ad - 1e-4f || (std::fabs(ad - cur_ad) <= 1e-4f && ortho > best_o[ch])) {
                            best_d[ch] = sd;
                            best_o[ch] = ortho;
                        }
                    }
                }
                float gsign = (winding != 0) ? 1.0f : -1.0f;
                float ch_v[3];
                for (int ch = 0; ch < 3; ++ch) {
                    float d = gsign * std::fabs(best_d[ch]);
                    ch_v[ch] = std::clamp(d / std::max(px_range, 1.0f) + 0.5f, 0.0f, 1.0f);
                }
                dst[static_cast<size_t>(y) * w + x] = {
                    float_to_u8(ch_v[0]), float_to_u8(ch_v[1]), float_to_u8(ch_v[2]), 255
                };
            }
        }
    });
}

// 9x9 Symmetric Jacobi Eigensolver (for exact Hartley DLT Homography smallest singular vector)
static void sse2_simplex2s_2d_batch(const float* x, const float* y, int n, uint32_t seed,
                                    float* out_v, float* out_dx, float* out_dy) noexcept {
    for (int i = 0; i < n; ++i) {
        float v, dx, dy;
        simplex2s_2d_eval(x[i], y[i], seed, v, dx, dy);
        if (out_v)  out_v[i]  = v;
        if (out_dx) out_dx[i] = dx;
        if (out_dy) out_dy[i] = dy;
    }
}

static void sse2_simplex2s_3d_batch(const float* x, const float* y, const float* z, int n, uint32_t seed,
                                    float* out_v, float* out_dx, float* out_dy, float* out_dz) noexcept {
    for (int i = 0; i < n; ++i) {
        float v, dx, dy, dz;
        simplex2s_3d_eval(x[i], y[i], z[i], seed, v, dx, dy, dz);
        if (out_v)  out_v[i]  = v;
        if (out_dx) out_dx[i] = dx;
        if (out_dy) out_dy[i] = dy;
        if (out_dz) out_dz[i] = dz;
    }
}

static void sse2_curl_noise_3d_batch(const float* x, const float* y, const float* z, int n, uint32_t seed,
                                     float freq, float amp, float* out_vx, float* out_vy, float* out_vz) noexcept {
    for (int i = 0; i < n; ++i) {
        float vx, vy, vz;
        curl_noise_3d_eval(x[i], y[i], z[i], seed, freq, vx, vy, vz);
        out_vx[i] = vx * amp;
        out_vy[i] = vy * amp;
        out_vz[i] = vz * amp;
    }
}

static void sse2_particle_step_soa(int n, float dt, float gx, float gy, float gz, float drag,
                                   float curl_freq, float curl_amp, uint32_t curl_seed,
                                   float* px, float* py, float* pz,
                                   float* vx, float* vy, float* vz,
                                   float* age, const float* inv_life) noexcept {
    const float damp = std::exp(-std::max(0.0f, drag) * dt);
    const bool do_curl = (std::fabs(curl_amp) > 1e-6f && curl_freq > 1e-6f);
    for (int i = 0; i < n; ++i) {
        vx[i] += gx * dt; vy[i] += gy * dt; vz[i] += gz * dt;
        if (do_curl) {
            float cx, cy, cz;
            curl_noise_3d_eval(px[i], py[i], pz[i], curl_seed, curl_freq, cx, cy, cz);
            vx[i] += cx * curl_amp * dt;
            vy[i] += cy * curl_amp * dt;
            vz[i] += cz * curl_amp * dt;
        }
        vx[i] *= damp; vy[i] *= damp; vz[i] *= damp;
        px[i] += vx[i] * dt; py[i] += vy[i] * dt; pz[i] += vz[i] * dt;
        age[i] += dt * inv_life[i];
    }
}

static void sse2_rgba_to_oklab_batch(const PIXEL_RGBA* src, int n,
                                     float* out_L, float* out_a, float* out_b) noexcept {
    for (int i = 0; i < n; ++i) {
        float r = srgb_to_linear_f(src[i].r / 255.0f);
        float g = srgb_to_linear_f(src[i].g / 255.0f);
        float b = srgb_to_linear_f(src[i].b / 255.0f);
        float l_ = std::cbrt(0.4122214708f * r + 0.5363325363f * g + 0.0514459929f * b);
        float m_ = std::cbrt(0.2119034982f * r + 0.6806995451f * g + 0.1073969566f * b);
        float s_ = std::cbrt(0.0883024619f * r + 0.2817188376f * g + 0.6299787005f * b);
        out_L[i] = 0.2104542553f * l_ + 0.7936177850f * m_ - 0.0040720468f * s_;
        out_a[i] = 1.9779984951f * l_ - 2.4285922050f * m_ + 0.4505937099f * s_;
        out_b[i] = 0.0259040371f * l_ + 0.7827717662f * m_ - 0.8086757660f * s_;
    }
}

static void sse2_oklab_to_rgba_batch(const float* in_L, const float* in_a, const float* in_b,
                                     const PIXEL_RGBA* orig_alpha, int n, PIXEL_RGBA* dst) noexcept {
    for (int i = 0; i < n; ++i) {
        float L = in_L[i], A = in_a[i], B = in_b[i];
        float l_ = L + 0.3963377774f * A + 0.2158037573f * B;
        float m_ = L - 0.1055613458f * A - 0.0638541728f * B;
        float s_ = L - 0.0894841775f * A - 1.2914855480f * B;
        float l = l_ * l_ * l_, m = m_ * m_ * m_, s = s_ * s_ * s_;
        dst[i].r = float_to_u8(linear_to_srgb_f( 4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * s));
        dst[i].g = float_to_u8(linear_to_srgb_f(-1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * s));
        dst[i].b = float_to_u8(linear_to_srgb_f(-0.0041960863f * l - 0.7034186147f * m + 1.7076147010f * s));
        dst[i].a = orig_alpha ? orig_alpha[i].a : 255;
    }
}

static void sse2_agx_tonemap_rgba_batch(const float* lin_r, const float* lin_g, const float* lin_b,
                                        const float* alpha, int n, float exposure, float punchy,
                                        PIXEL_RGBA* dst) noexcept {
    float exp_mul = std::pow(2.0f, safe_clamp_f(exposure, -16.0f, 16.0f, 0.0f));
    for (int i = 0; i < n; ++i) {
        Vec3 c = agx_tonemap_vec3({lin_r[i] * exp_mul, lin_g[i] * exp_mul, lin_b[i] * exp_mul}, punchy, false);
        dst[i].r = float_to_u8(c.x);
        dst[i].g = float_to_u8(c.y);
        dst[i].b = float_to_u8(c.z);
        dst[i].a = alpha ? float_to_u8(alpha[i]) : 255;
    }
}

static void sse2_fft_radix2_stage(float* re, float* im, int n, int half_len,
                                  const float* tw_re, const float* tw_im) noexcept {
    const int step = half_len << 1;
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

static void sse2_raster_shade_span(int x_start, int count,
                                   float e0, float de0, float e1, float de1, float e2, float de2,
                                   float inv_area, float z0, float z1, float z2,
                                   float* tile_z, float* tile_r, float* tile_g, float* tile_b, float* tile_a,
                                   float cr, float cg, float cb, float ca) noexcept {
    for (int k = 0; k < count; ++k) {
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

}

void register_sse2_kernels(SimdKernels& k) noexcept {
    k.simplex2s_2d_batch     = sse2_simplex2s_2d_batch;
    k.simplex2s_3d_batch     = sse2_simplex2s_3d_batch;
    k.curl_noise_3d_batch    = sse2_curl_noise_3d_batch;
    k.particle_step_soa      = sse2_particle_step_soa;
    k.rgba_to_oklab_batch    = sse2_rgba_to_oklab_batch;
    k.oklab_to_rgba_batch    = sse2_oklab_to_rgba_batch;
    k.agx_tonemap_rgba_batch = sse2_agx_tonemap_rgba_batch;
    k.fft_radix2_stage       = sse2_fft_radix2_stage;
    k.raster_shade_span      = sse2_raster_shade_span;
}

void shutdown_typo_subsystem() noexcept {
    std::lock_guard lk(g_dwrite_mtx);
    HMODULE h = g_dwrite_mod.exchange(nullptr, std::memory_order_acq_rel);
    if (h) FreeLibrary(h);
}

void mod_simplex2s_2d(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    float v, dx, dy;
    simplex2s_2d_eval(static_cast<float>(param_dbl(p, 0)), static_cast<float>(param_dbl(p, 1)),
                      static_cast<uint32_t>(param_int(p, 2, 0)), v, dx, dy);
    p->push_result_double(v); p->push_result_double(dx); p->push_result_double(dy);
    AU2_ABI_END(p)
}

void mod_simplex2s_3d(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    float v, dx, dy, dz;
    simplex2s_3d_eval(static_cast<float>(param_dbl(p, 0)), static_cast<float>(param_dbl(p, 1)),
                      static_cast<float>(param_dbl(p, 2)), static_cast<uint32_t>(param_int(p, 3, 0)),
                      v, dx, dy, dz);
    p->push_result_double(v); p->push_result_double(dx); p->push_result_double(dy); p->push_result_double(dz);
    AU2_ABI_END(p)
}

void mod_simplex2s_4d(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    float v, dx, dy, dz, dw;
    simplex2s_4d_eval(static_cast<float>(param_dbl(p, 0)), static_cast<float>(param_dbl(p, 1)),
                      static_cast<float>(param_dbl(p, 2)), static_cast<float>(param_dbl(p, 3)),
                      static_cast<uint32_t>(param_int(p, 4, 0)), v, dx, dy, dz, dw);
    p->push_result_double(v); p->push_result_double(dx); p->push_result_double(dy);
    p->push_result_double(dz); p->push_result_double(dw);
    AU2_ABI_END(p)
}

void mod_simplex2s_2d_batch(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto xs = param_array_doubles(p, 0, 200000);
    auto ys = param_array_doubles(p, 1, 200000);
    uint32_t seed = static_cast<uint32_t>(param_int(p, 2, 0));
    int n = static_cast<int>(std::min(xs.size(), ys.size()));
    std::vector<float> fx(n), fy(n), fv(n), fdx(n), fdy(n);
    for (int i = 0; i < n; ++i) { fx[i] = static_cast<float>(xs[i]); fy[i] = static_cast<float>(ys[i]); }
    active_simd().simplex2s_2d_batch(fx.data(), fy.data(), n, seed, fv.data(), fdx.data(), fdy.data());
    std::vector<double> dv(fv.begin(), fv.end()), ddx(fdx.begin(), fdx.end()), ddy(fdy.begin(), fdy.end());
    p->push_result_array_double(dv.data(), n);
    p->push_result_array_double(ddx.data(), n);
    p->push_result_array_double(ddy.data(), n);
    AU2_ABI_END(p)
}

void mod_simplex2s_3d_batch(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto xs = param_array_doubles(p, 0, 200000);
    auto ys = param_array_doubles(p, 1, 200000);
    auto zs = param_array_doubles(p, 2, 200000);
    uint32_t seed = static_cast<uint32_t>(param_int(p, 3, 0));
    int n = static_cast<int>(std::min({xs.size(), ys.size(), zs.size()}));
    std::vector<float> fx(n), fy(n), fz(n), fv(n), fdx(n), fdy(n), fdz(n);
    for (int i = 0; i < n; ++i) {
        fx[i] = static_cast<float>(xs[i]); fy[i] = static_cast<float>(ys[i]); fz[i] = static_cast<float>(zs[i]);
    }
    active_simd().simplex2s_3d_batch(fx.data(), fy.data(), fz.data(), n, seed, fv.data(), fdx.data(), fdy.data(), fdz.data());
    std::vector<double> dv(fv.begin(), fv.end()), ddx(fdx.begin(), fdx.end()), ddy(fdy.begin(), fdy.end()), ddz(fdz.begin(), fdz.end());
    p->push_result_array_double(dv.data(), n);
    p->push_result_array_double(ddx.data(), n);
    p->push_result_array_double(ddy.data(), n);
    p->push_result_array_double(ddz.data(), n);
    AU2_ABI_END(p)
}

void mod_curl_noise_2d(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    float x = static_cast<float>(param_dbl(p, 0));
    float y = static_cast<float>(param_dbl(p, 1));
    uint32_t seed = static_cast<uint32_t>(param_int(p, 2, 0));
    float v, dx, dy;
    simplex2s_2d_eval(x, y, seed, v, dx, dy);
    float vx = dy, vy = -dx;
    // Optional Bridson SDF obstacle boundary ramp
    if (p->get_param_num() >= 4) {
        auto sdf = g_handles.get<EDTFieldResource>(param_dbl(p, 3, -1.0), HandleKind::EDTField);
        if (sdf) {
            std::lock_guard<std::mutex> lk(sdf->mtx);
            float d0 = static_cast<float>(safe_clamp(param_dbl(p, 4, 20.0), 1.0, 1000.0, 20.0));
            float d, nx, ny;
            sdf->sample(x, y, d, nx, ny);
            float r = std::clamp(d / d0, -1.0f, 1.0f);
            float alpha = (15.0f / 8.0f) * r - (10.0f / 8.0f) * r * r * r + (3.0f / 8.0f) * r * r * r * r * r;
            float vn = vx * nx + vy * ny;
            vx -= (1.0f - std::fabs(alpha)) * vn * nx;
            vy -= (1.0f - std::fabs(alpha)) * vn * ny;
        }
    }
    p->push_result_double(vx); p->push_result_double(vy);
    AU2_ABI_END(p)
}

void mod_curl_noise_3d(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    float vx, vy, vz;
    curl_noise_3d_eval(static_cast<float>(param_dbl(p, 0)), static_cast<float>(param_dbl(p, 1)),
                       static_cast<float>(param_dbl(p, 2)), static_cast<uint32_t>(param_int(p, 3, 0)),
                       static_cast<float>(safe_clamp(param_dbl(p, 4, 1.0), 1e-5, 1e4, 1.0)), vx, vy, vz);
    p->push_result_double(vx); p->push_result_double(vy); p->push_result_double(vz);
    AU2_ABI_END(p)
}

void mod_curl_noise_3d_batch(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto xs = param_array_doubles(p, 0, 200000);
    auto ys = param_array_doubles(p, 1, 200000);
    auto zs = param_array_doubles(p, 2, 200000);
    uint32_t seed = static_cast<uint32_t>(param_int(p, 3, 0));
    float freq = static_cast<float>(safe_clamp(param_dbl(p, 4, 1.0), 1e-5, 1e4, 1.0));
    float amp  = static_cast<float>(param_dbl(p, 5, 1.0));
    int n = static_cast<int>(std::min({xs.size(), ys.size(), zs.size()}));
    std::vector<float> fx(n), fy(n), fz(n), vx(n), vy(n), vz(n);
    for (int i = 0; i < n; ++i) { fx[i] = float(xs[i]); fy[i] = float(ys[i]); fz[i] = float(zs[i]); }
    active_simd().curl_noise_3d_batch(fx.data(), fy.data(), fz.data(), n, seed, freq, amp, vx.data(), vy.data(), vz.data());
    std::vector<double> ox(vx.begin(), vx.end()), oy(vy.begin(), vy.end()), oz(vz.begin(), vz.end());
    p->push_result_array_double(ox.data(), n);
    p->push_result_array_double(oy.data(), n);
    p->push_result_array_double(oz.data(), n);
    AU2_ABI_END(p)
}

void mod_worley_smin(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    float x = static_cast<float>(safe_clamp(param_dbl(p, 0), -1e7, 1e7, 0.0));
    float y = static_cast<float>(safe_clamp(param_dbl(p, 1), -1e7, 1e7, 0.0));
    float k = static_cast<float>(safe_clamp(param_dbl(p, 2, 0.1), 0.0, 2.0, 0.1));
    uint32_t seed = static_cast<uint32_t>(param_int(p, 3, 0));

    int ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y));
    float fx = x - ix, fy = y - iy;
    float f1 = 1e9f, smin_f1 = 1e9f;
    Vec2 mr{0, 0};
    int mgx = 0, mgy = 0;
    uint32_t best_id = 0;

    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            uint32_t h = hash2_u32(ix + dx, iy + dy, seed);
            float ox = (h & 0xFFFFu) * (1.0f / 65535.0f);
            float oy = (h >> 16) * (1.0f / 65535.0f);
            Vec2 r{dx + ox - fx, dy + oy - fy};
            float d = std::hypot(r.x, r.y);
            if (d < f1) { f1 = d; mr = r; mgx = dx; mgy = dy; best_id = h; }
            if (k > 1e-5f) {
                float hh = std::max(k - std::fabs(smin_f1 - d), 0.0f) / k;
                smin_f1 = std::min(smin_f1, d) - (k / 6.0f) * hh * hh * hh;
            } else {
                smin_f1 = f1;
            }
        }
    }
    float edge_d = 1e9f;
    for (int dy = mgy - 1; dy <= mgy + 1; ++dy) {
        for (int dx = mgx - 1; dx <= mgx + 1; ++dx) {
            if (dx == mgx && dy == mgy) continue;
            uint32_t h = hash2_u32(ix + dx, iy + dy, seed);
            float ox = (h & 0xFFFFu) * (1.0f / 65535.0f);
            float oy = (h >> 16) * (1.0f / 65535.0f);
            Vec2 r{dx + ox - fx, dy + oy - fy};
            Vec2 diff = r - mr;
            float l = std::hypot(diff.x, diff.y);
            if (l > 1e-6f) {
                Vec2 mid = (mr + r) * 0.5f;
                edge_d = std::min(edge_d, dot(mid, diff * (1.0f / l)));
            }
        }
    }
    p->push_result_double(smin_f1);
    p->push_result_double(edge_d);
    p->push_result_double(static_cast<double>(best_id));
    AU2_ABI_END(p)
}

void mod_perlin_worley(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    float x = static_cast<float>(safe_clamp(param_dbl(p, 0), -1e7, 1e7, 0.0));
    float y = static_cast<float>(safe_clamp(param_dbl(p, 1), -1e7, 1e7, 0.0));
    uint32_t seed = static_cast<uint32_t>(param_int(p, 2, 0));
    float fbm = 0.0f, amp = 0.5f, freq = 1.0f;
    for (int o = 0; o < 4; ++o) {
        float v, dx, dy;
        simplex2s_2d_eval(x * freq, y * freq, seed + o * 17u, v, dx, dy);
        fbm += v * amp; freq *= 2.0f; amp *= 0.5f;
    }
    int ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y));
    float f1 = 1e9f;
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx) {
            uint32_t h = hash2_u32(ix + dx, iy + dy, seed ^ 0x55AA55AAu);
            float ox = (h & 0xFFFFu) / 65535.0f, oy = (h >> 16) / 65535.0f;
            f1 = std::min(f1, std::hypot(ix + dx + ox - x, iy + dy + oy - y));
        }
    float w = 1.0f - std::clamp(f1, 0.0f, 1.0f);
    float lo = -(1.0f - w);
    float pw = std::clamp((fbm * 0.5f + 0.5f - lo) / std::max(1.0f - lo, 1e-4f), 0.0f, 1.0f);
    p->push_result_double(pw);
    AU2_ABI_END(p)
}

void mod_gabor_noise(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    float x = static_cast<float>(safe_clamp(param_dbl(p, 0), -1e7, 1e7, 0.0));
    float y = static_cast<float>(safe_clamp(param_dbl(p, 1), -1e7, 1e7, 0.0));
    float freq = static_cast<float>(safe_clamp(param_dbl(p, 2, 2.0), 0.05, 64.0, 2.0));
    float ang  = static_cast<float>(safe_clamp(param_dbl(p, 3, 0.0), -1e6, 1e6, 0.0));
    float bw   = static_cast<float>(safe_clamp(param_dbl(p, 4, 1.0), 0.1, 16.0, 1.0));
    uint32_t seed = static_cast<uint32_t>(param_int(p, 5, 0));

    float ox = std::cos(ang) * freq, oy = std::sin(ang) * freq;
    int ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y));
    float sum = 0.0f;
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            uint64_t rng = splitmix64(hash2_u32(ix + dx, iy + dy, seed) + 1ULL);
            for (int k = 0; k < 4; ++k) {
                float px = ix + dx + (pcg32_next(rng) >> 8) / 16777216.0f;
                float py = iy + dy + (pcg32_next(rng) >> 8) / 16777216.0f;
                float w  = ((pcg32_next(rng) >> 8) / 8388608.0f) - 1.0f;
                float ph = ((pcg32_next(rng) >> 8) / 16777216.0f) * TAU_F;
                float rx = x - px, ry = y - py;
                float g = std::exp(-PI_F * bw * bw * (rx * rx + ry * ry));
                sum += w * g * std::cos(TAU_F * (ox * rx + oy * ry) + ph);
            }
        }
    }
    p->push_result_double(sum);
    AU2_ABI_END(p)
}

void mod_phasor_noise(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    float x = static_cast<float>(safe_clamp(param_dbl(p, 0), -1e7, 1e7, 0.0));
    float y = static_cast<float>(safe_clamp(param_dbl(p, 1), -1e7, 1e7, 0.0));
    float freq = static_cast<float>(safe_clamp(param_dbl(p, 2, 2.0), 0.05, 64.0, 2.0));
    float ang  = static_cast<float>(safe_clamp(param_dbl(p, 3, 0.0), -1e6, 1e6, 0.0));
    float bw   = static_cast<float>(safe_clamp(param_dbl(p, 4, 1.0), 0.1, 16.0, 1.0));
    uint32_t seed = static_cast<uint32_t>(param_int(p, 5, 0));

    float ox = std::cos(ang) * freq, oy = std::sin(ang) * freq;
    int ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y));
    float re = 0.0f, im = 0.0f;
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            uint64_t rng = splitmix64(hash2_u32(ix + dx, iy + dy, seed) + 7ULL);
            for (int k = 0; k < 4; ++k) {
                float px = ix + dx + (pcg32_next(rng) >> 8) / 16777216.0f;
                float py = iy + dy + (pcg32_next(rng) >> 8) / 16777216.0f;
                float ph = ((pcg32_next(rng) >> 8) / 16777216.0f) * TAU_F;
                float rx = x - px, ry = y - py;
                float g = std::exp(-PI_F * bw * bw * (rx * rx + ry * ry));
                float th = TAU_F * (ox * rx + oy * ry) + ph;
                re += g * std::cos(th);
                im += g * std::sin(th);
            }
        }
    }
    float phase = std::atan2(im, re);
    p->push_result_double(std::sin(phase));
    p->push_result_double(phase);
    AU2_ABI_END(p)
}

void mod_turb_swiss(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    float x = static_cast<float>(param_dbl(p, 0));
    float y = static_cast<float>(param_dbl(p, 1));
    int oct = std::clamp(param_int(p, 2, 5), 1, 12);
    float lac  = static_cast<float>(safe_clamp(param_dbl(p, 3, 2.0), 1.1, 4.0, 2.0));
    float gain = static_cast<float>(safe_clamp(param_dbl(p, 4, 0.5), 0.1, 0.95, 0.5));
    float warp = static_cast<float>(safe_clamp(param_dbl(p, 5, 0.15), 0.0, 2.0, 0.15));
    uint32_t seed = static_cast<uint32_t>(param_int(p, 6, 0));

    float sum = 0.0f, freq = 1.0f, amp = 1.0f, dsum_x = 0.0f, dsum_y = 0.0f;
    for (int i = 0; i < oct; ++i) {
        float v, dx, dy;
        simplex2s_2d_eval((x + warp * dsum_x) * freq, (y + warp * dsum_y) * freq, seed + i * 31u, v, dx, dy);
        sum += amp * (1.0f - std::fabs(v));
        dsum_x += amp * dx * -v;
        dsum_y += amp * dy * -v;
        freq *= lac;
        amp *= gain * std::clamp(sum, 0.2f, 1.0f) / (1.0f + dsum_x * dsum_x + dsum_y * dsum_y);
    }
    p->push_result_double(sum); p->push_result_double(dsum_x); p->push_result_double(dsum_y);
    AU2_ABI_END(p)
}

void mod_turb_jordan(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    float x = static_cast<float>(param_dbl(p, 0));
    float y = static_cast<float>(param_dbl(p, 1));
    int oct = std::clamp(param_int(p, 2, 5), 1, 12);
    float lac  = static_cast<float>(safe_clamp(param_dbl(p, 3, 2.0), 1.1, 4.0, 2.0));
    float gain = static_cast<float>(safe_clamp(param_dbl(p, 4, 0.5), 0.1, 0.95, 0.5));
    float damp = static_cast<float>(safe_clamp(param_dbl(p, 5, 0.4), 0.0, 2.0, 0.4));
    uint32_t seed = static_cast<uint32_t>(param_int(p, 6, 0));

    float sum = 0.0f, freq = 1.0f, amp = 1.0f, dsum_x = 0.0f, dsum_y = 0.0f;
    for (int i = 0; i < oct; ++i) {
        float v, dx, dy;
        simplex2s_2d_eval(x * freq, y * freq, seed + i * 47u, v, dx, dy);
        float n = 1.0f - std::fabs(v);
        sum += amp * n * n;
        dsum_x += amp * dx; dsum_y += amp * dy;
        freq *= lac;
        float gmag = std::hypot(dsum_x, dsum_y);
        amp *= gain * (1.0f - std::clamp(gmag * damp, 0.0f, 0.9f));
    }
    p->push_result_double(sum); p->push_result_double(dsum_x); p->push_result_double(dsum_y);
    AU2_ABI_END(p)
}

void mod_vortex_biot_savart(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    Vec3 x{float(param_dbl(p, 0)), float(param_dbl(p, 1)), float(param_dbl(p, 2))};
    auto fil = param_array_doubles(p, 3, 8192);
    Vec3 vel{0, 0, 0};
    for (size_t i = 0; i + 7 < fil.size(); i += 8) {
        Vec3 a{float(fil[i]), float(fil[i + 1]), float(fil[i + 2])};
        Vec3 b{float(fil[i + 3]), float(fil[i + 4]), float(fil[i + 5])};
        float gamma = float(fil[i + 6]), core = std::max(float(fil[i + 7]), 1e-4f);
        Vec3 c = (a + b) * 0.5f;
        Vec3 r = x - c;
        Vec3 dl = b - a;
        float d2 = dot(r, r) + core * core;
        float fac = gamma / (4.0f * PI_F * d2 * std::sqrt(d2));
        vel += cross(r, dl) * fac;
    }
    p->push_result_double(vel.x); p->push_result_double(vel.y); p->push_result_double(vel.z);
    AU2_ABI_END(p)
}

void mod_prng_philox(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    uint32_t out[4];
    philox4x32_10(static_cast<uint32_t>(param_int(p, 0, 0)), static_cast<uint32_t>(param_int(p, 1, 0)),
                  static_cast<uint32_t>(param_int(p, 2, 0)), static_cast<uint32_t>(param_int(p, 3, 0)),
                  static_cast<uint32_t>(param_int(p, 4, 1)), static_cast<uint32_t>(param_int(p, 5, 2)), out);
    double r[4] = {out[0] / 4294967296.0, out[1] / 4294967296.0, out[2] / 4294967296.0, out[3] / 4294967296.0};
    p->push_result_array_double(r, 4);
    AU2_ABI_END(p)
}

void mod_prng_pcg32(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    uint64_t st = splitmix64(static_cast<uint64_t>(param_int(p, 0, 1)));
    uint32_t v = pcg32_next(st);
    p->push_result_double(v / 4294967296.0);
    AU2_ABI_END(p)
}

void mod_ign(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    double x = param_dbl(p, 0), y = param_dbl(p, 1);
    double f = 0.06711056 * x + 0.00583715 * y;
    f -= std::floor(f);
    double g = 52.9829189 * f;
    p->push_result_double(g - std::floor(g));
    AU2_ABI_END(p)
}

void mod_r2_seq(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    double n = param_dbl(p, 0, 1.0);
    constexpr double a1 = 0.7548776662466927;
    constexpr double a2 = 0.5698402909980532;
    double u = 0.5 + n * a1; u -= std::floor(u);
    double v = 0.5 + n * a2; v -= std::floor(v);
    p->push_result_double(u); p->push_result_double(v);
    AU2_ABI_END(p)
}

void mod_cubic_bezier(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    double t  = safe_clamp(param_dbl(p, 0, 0.5), 0.0, 1.0, 0.5);
    double x1 = safe_clamp(param_dbl(p, 1, 0.25), 0.0, 1.0, 0.25);
    double y1 = param_dbl(p, 2, 0.1);
    double x2 = safe_clamp(param_dbl(p, 3, 0.25), 0.0, 1.0, 0.25);
    double y2 = param_dbl(p, 4, 1.0);

    double cx = 3.0 * x1, bx = 3.0 * (x2 - x1) - cx, ax = 1.0 - cx - bx;
    double cy = 3.0 * y1, by = 3.0 * (y2 - y1) - cy, ay = 1.0 - cy - by;
    auto sx  = [&](double u) noexcept { return ((ax * u + bx) * u + cx) * u; };
    auto dsx = [&](double u) noexcept { return (3.0 * ax * u + 2.0 * bx) * u + cx; };
    auto sy  = [&](double u) noexcept { return ((ay * u + by) * u + cy) * u; };
    auto dsy = [&](double u) noexcept { return (3.0 * ay * u + 2.0 * by) * u + cy; };

    double lo = 0.0, hi = 1.0, u = t;
    for (int it = 0; it < 12; ++it) {
        double err = sx(u) - t;
        if (std::fabs(err) < 1e-9) break;
        if (err < 0.0) lo = u; else hi = u;
        double d = dsx(u);
        double un = (std::fabs(d) > 1e-7) ? (u - err / d) : (0.5 * (lo + hi));
        if (un <= lo || un >= hi) un = 0.5 * (lo + hi);
        u = un;
    }
    double y = sy(u);
    double dxu = dsx(u);
    double dydt = (std::fabs(dxu) > 1e-7) ? (dsy(u) / dxu) : 0.0;
    p->push_result_double(y);
    p->push_result_double(dydt);
    AU2_ABI_END(p)
}

void mod_spline_create(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto arr = param_array_doubles(p, 0, 300000);
    if (arr.size() < 6 || arr.size() % 3 != 0) { p->set_error("gfxlib: spline requires >=2 3D points"); return; }
    auto sp = std::make_shared<SplineResource>();
    sp->kind = std::clamp(param_int(p, 1, 0), 0, 1);
    sp->T = static_cast<float>(param_dbl(p, 2, 0.0));
    sp->C = static_cast<float>(param_dbl(p, 3, 0.0));
    sp->B = static_cast<float>(param_dbl(p, 4, 0.0));
    sp->pts.resize(arr.size() / 3);
    for (size_t i = 0; i < sp->pts.size(); ++i) {
        sp->pts[i] = {float(arr[3 * i]), float(arr[3 * i + 1]), float(arr[3 * i + 2])};
    }
    sp->build_arclen_table();
    auto hnd = g_handles.insert(HandleKind::Spline, sp);
    p->push_result_double(hnd.to_double());
    p->push_result_double(sp->cum_len.back());
    AU2_ABI_END(p)
}

void mod_spline_eval_arclen(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto sp = g_handles.get<SplineResource>(param_dbl(p, 0, -1.0), HandleKind::Spline);
    if (!sp) { p->set_error("gfxlib: invalid Spline handle"); return; }
    std::lock_guard<std::mutex> lk(sp->mtx);
    double s_norm = safe_clamp(param_dbl(p, 1, 0.0), 0.0, 1.0, 0.0);
    double total = sp->cum_len.back();
    double target = s_norm * total;
    int nseg = static_cast<int>(sp->pts.size()) - 1;
    int seg = 0;
    for (int i = 0; i < nseg; ++i) {
        if (target <= sp->cum_len[i + 1] || i == nseg - 1) { seg = i; break; }
    }
    double local_target = target - sp->cum_len[seg];
    double seg_len = std::max(sp->cum_len[seg + 1] - sp->cum_len[seg], 1e-9);
    double u = std::clamp(local_target / seg_len, 0.0, 1.0);
    // Newton-Raphson inversion of 7-pt Gauss-Legendre arc length
    for (int it = 0; it < 6; ++it) {
        double cur = sp->seg_arclen(seg, u);
        Vec3 d; sp->eval_seg(seg, static_cast<float>(u), &d);
        double spd = std::max<double>(length(d), 1e-7);
        double du = (cur - local_target) / spd;
        u = std::clamp(u - du, 0.0, 1.0);
        if (std::fabs(du) < 1e-7) break;
    }
    Vec3 deriv;
    Vec3 pos = sp->eval_seg(seg, static_cast<float>(u), &deriv);
    Vec3 tang = normalize(deriv);
    p->push_result_double(pos.x); p->push_result_double(pos.y); p->push_result_double(pos.z);
    p->push_result_double(tang.x); p->push_result_double(tang.y); p->push_result_double(tang.z);
    AU2_ABI_END(p)
}

void mod_rmf_bishop_frames(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto arr = param_array_doubles(p, 0, 300000);
    if (arr.size() < 6 || arr.size() % 3 != 0) { p->set_error("gfxlib: RMF requires >=2 3D points"); return; }
    Vec3 up{float(param_dbl(p, 1, 0.0)), float(param_dbl(p, 2, 1.0)), float(param_dbl(p, 3, 0.0))};
    std::vector<Vec3> pts(arr.size() / 3);
    for (size_t i = 0; i < pts.size(); ++i) pts[i] = {float(arr[3 * i]), float(arr[3 * i + 1]), float(arr[3 * i + 2])};
    std::vector<Vec3> T, N, B;
    compute_bishop_rmf(pts, up, T, N, B);
    std::vector<double> out(pts.size() * 9);
    for (size_t i = 0; i < pts.size(); ++i) {
        out[9 * i + 0] = T[i].x; out[9 * i + 1] = T[i].y; out[9 * i + 2] = T[i].z;
        out[9 * i + 3] = N[i].x; out[9 * i + 4] = N[i].y; out[9 * i + 5] = N[i].z;
        out[9 * i + 6] = B[i].x; out[9 * i + 7] = B[i].y; out[9 * i + 8] = B[i].z;
    }
    p->push_result_array_double(out.data(), static_cast<int>(out.size()));
    AU2_ABI_END(p)
}

void mod_dynamics2_create(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto d = std::make_shared<SecondOrderResource>();
    d->f  = safe_clamp(param_dbl(p, 0, 2.0), 1e-3, 1000.0, 2.0);
    d->z  = safe_clamp(param_dbl(p, 1, 0.5), 0.0, 100.0, 0.5);
    d->r  = safe_clamp(param_dbl(p, 2, 0.0), -10.0, 10.0, 0.0);
    d->y  = d->xp = param_dbl(p, 3, 0.0);
    d->yd = 0.0;
    auto hnd = g_handles.insert(HandleKind::SecondOrder, d);
    p->push_result_double(hnd.to_double());
    AU2_ABI_END(p)
}

void mod_dynamics2_step(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto d = g_handles.get<SecondOrderResource>(param_dbl(p, 0, -1.0), HandleKind::SecondOrder);
    if (!d) { p->set_error("gfxlib: invalid SecondOrder handle"); return; }
    std::lock_guard<std::mutex> lk(d->mtx);
    double x  = param_dbl(p, 1, 0.0);
    double dt = safe_clamp(param_dbl(p, 2, 1.0 / 60.0), 1e-6, 10.0, 1.0 / 60.0);
    double y  = d->step(x, dt);
    p->push_result_double(y);
    p->push_result_double(d->yd);
    AU2_ABI_END(p)
}

void mod_one_euro_create(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto oe = std::make_shared<OneEuroResource>();
    oe->f_min = safe_clamp(param_dbl(p, 0, 1.0), 1e-3, 1000.0, 1.0);
    oe->beta  = safe_clamp(param_dbl(p, 1, 0.05), 0.0, 100.0, 0.05);
    oe->d_cut = safe_clamp(param_dbl(p, 2, 1.0), 1e-3, 1000.0, 1.0);
    auto hnd = g_handles.insert(HandleKind::OneEuro, oe);
    p->push_result_double(hnd.to_double());
    AU2_ABI_END(p)
}

void mod_one_euro_step(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto oe = g_handles.get<OneEuroResource>(param_dbl(p, 0, -1.0), HandleKind::OneEuro);
    if (!oe) { p->set_error("gfxlib: invalid OneEuro handle"); return; }
    std::lock_guard<std::mutex> lk(oe->mtx);
    double y = oe->step(param_dbl(p, 1, 0.0), safe_clamp(param_dbl(p, 2, 1.0 / 60.0), 1e-6, 10.0, 1.0 / 60.0));
    p->push_result_double(y);
    AU2_ABI_END(p)
}

void mod_fabrik_solve(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto j_arr = param_array_doubles(p, 0, 3000);
    if (j_arr.size() < 6 || j_arr.size() % 3 != 0) { p->set_error("gfxlib: FABRIK requires >=2 3D joints"); return; }
    Vec3 target{float(param_dbl(p, 1)), float(param_dbl(p, 2)), float(param_dbl(p, 3))};
    int iters = std::clamp(param_int(p, 4, 12), 1, 64);
    double tol = safe_clamp(param_dbl(p, 5, 1e-5), 1e-8, 1.0, 1e-5);

    size_t n = j_arr.size() / 3;
    std::vector<Vec3> joints(n);
    for (size_t i = 0; i < n; ++i) joints[i] = {float(j_arr[3 * i]), float(j_arr[3 * i + 1]), float(j_arr[3 * i + 2])};
    std::vector<float> lens(n - 1);
    float total_len = 0.0f;
    for (size_t i = 0; i + 1 < n; ++i) {
        lens[i] = std::max(length(joints[i + 1] - joints[i]), 1e-5f);
        total_len += lens[i];
    }
    Vec3 root = joints[0];
    if (length(target - root) >= total_len) {
        Vec3 dir = normalize(target - root);
        for (size_t i = 0; i + 1 < n; ++i) joints[i + 1] = joints[i] + dir * lens[i];
    } else {
        for (int it = 0; it < iters; ++it) {
            if (length(joints.back() - target) < tol) break;
            joints.back() = target;
            for (int i = static_cast<int>(n) - 2; i >= 0; --i) {
                Vec3 dir = normalize(joints[i] - joints[i + 1]);
                joints[i] = joints[i + 1] + dir * lens[i];
            }
            joints[0] = root;
            for (size_t i = 0; i + 1 < n; ++i) {
                Vec3 dir = normalize(joints[i + 1] - joints[i]);
                joints[i + 1] = joints[i] + dir * lens[i];
            }
        }
    }
    std::vector<double> out(n * 3);
    for (size_t i = 0; i < n; ++i) { out[3 * i] = joints[i].x; out[3 * i + 1] = joints[i].y; out[3 * i + 2] = joints[i].z; }
    p->push_result_array_double(out.data(), static_cast<int>(out.size()));
    AU2_ABI_END(p)
}

void mod_ot_sinkhorn(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto pa = param_array_doubles(p, 0, 1536);
    auto pb = param_array_doubles(p, 1, 1536);
    double eps = safe_clamp(param_dbl(p, 2, 0.05), 1e-4, 100.0, 0.05);
    int iters  = std::clamp(param_int(p, 3, 60), 1, 500);
    if (pa.size() < 2 || pb.size() < 2 || pa.size() % 2 != 0 || pb.size() % 2 != 0) {
        p->set_error("gfxlib: Sinkhorn requires 2D point arrays"); return;
    }
    int na = static_cast<int>(pa.size() / 2);
    int nb = static_cast<int>(pb.size() / 2);
    if (na > 256 || nb > 256) { p->set_error("gfxlib: Sinkhorn max 256 points (use morph_hilbert_match for large N)"); return; }

    std::vector<double> C(static_cast<size_t>(na) * nb);
    // Remove common offsets that could mask variation in the other axis.
    // Only translate where subtraction is safe (same sign or moderate origin).
    for (int axis=0;axis<2;++axis) {
        const double origin=pa[axis];
        double bound=(std::numeric_limits<double>::max)()/2;
        bool safe=true;
        for (auto* points : {&pa,&pb}) for (size_t j=axis;j<points->size();j+=2) {
            const double v=(*points)[j];
            if (std::signbit(v)!=std::signbit(origin) && (std::abs(v)>bound || std::abs(origin)>bound)) safe=false;
        }
        if (safe) for (auto* points : {&pa,&pb}) for (size_t j=axis;j<points->size();j+=2)
            (*points)[j]-=origin;
    }
    // Scale by an exact power of two before subtracting or squaring.
    double peak = 0;
    for (double x : pa) peak = std::max(peak, std::abs(x));
    for (double x : pb) peak = std::max(peak, std::abs(x));
    const int exponent = peak ? std::ilogb(peak) : 0;
    for (double& x : pa) x = std::scalbn(x, -exponent);
    for (double& x : pb) x = std::scalbn(x, -exponent);
    double cmax = 0;
    for (int i = 0; i < na; ++i) {
        for (int j = 0; j < nb; ++j) {
            double dx = pa[2 * i] - pb[2 * j], dy = pa[2 * i + 1] - pb[2 * j + 1];
            double c = dx * dx + dy * dy;
            C[static_cast<size_t>(i) * nb + j] = c;
            if (c > cmax) cmax = c;
        }
    }
    if (cmax > 0) for (double& c : C) c /= cmax;

    // On normalized costs, eps >= .01 bounds exp(-cost/eps) below by
    // exp(-100). Compute it once and use contiguous matrix-vector products.
    // Small regularizers retain the log-sum-exp solver below.
    if (eps >= 0.01) {
        for (double& x : C) x = std::exp(-x/eps);
        std::vector<double> u(na), v(nb,1.0);
        for (int step=0;step<iters;++step) {
            for (int i=0;i<na;++i) {
                const auto row=C.data()+i*nb;
                double sum=0;
                for(int j=0;j<nb;++j) sum+=row[j]*v[j];
                u[i]=(1.0/na)/sum;
            }
            std::fill(v.begin(),v.end(),0.0);
            for (int i=0;i<na;++i) {
                const auto row=C.data()+i*nb;
                for(int j=0;j<nb;++j) v[j]+=row[j]*u[i];
            }
            for (double& x:v) x=(1.0/nb)/x;
        }
        for (int i=0;i<na;++i)
            for(int j=0;j<nb;++j) C[i*nb+j]*=u[i]*v[j];
        p->push_result_array_double(C.data(),na*nb);
        return;
    }

    std::vector<double> f(na, 0.0), g(nb, 0.0);
    double log_a = std::log(1.0 / na), log_b = std::log(1.0 / nb);
    for (int it = 0; it < iters; ++it) {
        for (int i = 0; i < na; ++i) {
            double m = -1e300;
            for (int j = 0; j < nb; ++j) m = std::max(m, (g[j] - C[static_cast<size_t>(i) * nb + j]) / eps);
            double s = 0.0;
            for (int j = 0; j < nb; ++j) s += std::exp((g[j] - C[static_cast<size_t>(i) * nb + j]) / eps - m);
            f[i] = eps * (log_a - (m + std::log(std::max(s, 1e-300))));
        }
        for (int j = 0; j < nb; ++j) {
            double m = -1e300;
            for (int i = 0; i < na; ++i) m = std::max(m, (f[i] - C[static_cast<size_t>(i) * nb + j]) / eps);
            double s = 0.0;
            for (int i = 0; i < na; ++i) s += std::exp((f[i] - C[static_cast<size_t>(i) * nb + j]) / eps - m);
            g[j] = eps * (log_b - (m + std::log(std::max(s, 1e-300))));
        }
    }
    std::vector<double> P(static_cast<size_t>(na) * nb);
    for (int i = 0; i < na; ++i)
        for (int j = 0; j < nb; ++j)
            P[static_cast<size_t>(i) * nb + j] = std::exp((f[i] + g[j] - C[static_cast<size_t>(i) * nb + j]) / eps);
    p->push_result_array_double(P.data(), static_cast<int>(P.size()));
    AU2_ABI_END(p)
}

void mod_morph_hilbert_match(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto pa = param_array_doubles(p, 0, 600000);
    auto pb = param_array_doubles(p, 1, 600000);
    if (pa.size() < 3 || pa.size() != pb.size() || pa.size() % 3 != 0) {
        p->set_error("gfxlib: Hilbert match requires equal-size 3D point clouds"); return;
    }
    int n = static_cast<int>(pa.size() / 3);
    auto sort_cloud = [&](const std::vector<double>& pts) {
        double mn[3] = {pts[0], pts[1], pts[2]}, mx[3] = {pts[0], pts[1], pts[2]};
        for (int i = 1; i < n; ++i)
            for (int c = 0; c < 3; ++c) {
                mn[c] = std::min(mn[c], pts[3 * i + c]);
                mx[c] = std::max(mx[c], pts[3 * i + c]);
            }
        std::vector<std::pair<uint32_t, int>> keyed(n);
        for (int i = 0; i < n; ++i) {
            uint32_t q[3];
            for (int c = 0; c < 3; ++c) {
                double half_span = std::max(mx[c] * 0.5 - mn[c] * 0.5, 1e-9);
                double u = (pts[3 * i + c] * 0.5 - mn[c] * 0.5) / half_span;
                q[c] = static_cast<uint32_t>(safe_clamp(u * 1023.0, 0.0, 1023.0, 0.0));
            }
            keyed[i] = {hilbert3d_encode(q[0], q[1], q[2]), i};
        }
        std::sort(keyed.begin(), keyed.end());
        return keyed;
    };
    auto sa = sort_cloud(pa), sb = sort_cloud(pb);
    std::vector<int> perm(n);
    for (int r = 0; r < n; ++r) perm[sa[r].second] = sb[r].second;
    p->push_result_array_int(perm.data(), n);
    AU2_ABI_END(p)
}

void mod_morton3d_encode(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    uint32_t x = static_cast<uint32_t>(std::clamp(param_int(p, 0, 0), 0, 1023));
    uint32_t y = static_cast<uint32_t>(std::clamp(param_int(p, 1, 0), 0, 1023));
    uint32_t z = static_cast<uint32_t>(std::clamp(param_int(p, 2, 0), 0, 1023));
    p->push_result_double(static_cast<double>(morton3d_encode(x, y, z)));
    AU2_ABI_END(p)
}

void mod_hilbert3d_encode(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    uint32_t x = static_cast<uint32_t>(std::clamp(param_int(p, 0, 0), 0, 1023));
    uint32_t y = static_cast<uint32_t>(std::clamp(param_int(p, 1, 0), 0, 1023));
    uint32_t z = static_cast<uint32_t>(std::clamp(param_int(p, 2, 0), 0, 1023));
    p->push_result_double(static_cast<double>(hilbert3d_encode(x, y, z)));
    AU2_ABI_END(p)
}

static Quat quat_slerp_impl(Quat a, Quat b, float t) noexcept {
    a = a.normalized(); b = b.normalized();
    float dp = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    if (dp < 0.0f) { b.x = -b.x; b.y = -b.y; b.z = -b.z; b.w = -b.w; dp = -dp; }
    if (dp > 0.9995f) {
        return Quat{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t,
                    a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t}.normalized();
    }
    float th = std::acos(std::clamp(dp, -1.0f, 1.0f));
    float inv_s = 1.0f / std::sin(th);
    float w0 = std::sin((1.0f - t) * th) * inv_s;
    float w1 = std::sin(t * th) * inv_s;
    return {a.x * w0 + b.x * w1, a.y * w0 + b.y * w1, a.z * w0 + b.z * w1, a.w * w0 + b.w * w1};
}

void mod_quat_slerp(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    Quat a{float(param_dbl(p, 0)), float(param_dbl(p, 1)), float(param_dbl(p, 2)), float(param_dbl(p, 3, 1.0))};
    Quat b{float(param_dbl(p, 4)), float(param_dbl(p, 5)), float(param_dbl(p, 6)), float(param_dbl(p, 7, 1.0))};
    float t = static_cast<float>(safe_clamp(param_dbl(p, 8, 0.5), 0.0, 1.0, 0.5));
    Quat q = quat_slerp_impl(a, b, t);
    p->push_result_double(q.x); p->push_result_double(q.y); p->push_result_double(q.z); p->push_result_double(q.w);
    AU2_ABI_END(p)
}

void mod_quat_squad(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto arr = param_array_doubles(p, 0, 16);
    float t = static_cast<float>(safe_clamp(param_dbl(p, 1, 0.5), 0.0, 1.0, 0.5));
    if (arr.size() < 16) { p->set_error("gfxlib: quat_squad requires 4 quaternions (16 doubles)"); return; }
    Quat q0{float(arr[0]), float(arr[1]), float(arr[2]), float(arr[3])};
    Quat q1{float(arr[4]), float(arr[5]), float(arr[6]), float(arr[7])};
    Quat s0{float(arr[8]), float(arr[9]), float(arr[10]), float(arr[11])};
    Quat s1{float(arr[12]), float(arr[13]), float(arr[14]), float(arr[15])};
    Quat res = quat_slerp_impl(quat_slerp_impl(q0, q1, t), quat_slerp_impl(s0, s1, t), 2.0f * t * (1.0f - t));
    p->push_result_double(res.x); p->push_result_double(res.y); p->push_result_double(res.z); p->push_result_double(res.w);
    AU2_ABI_END(p)
}

void mod_dual_num_eval(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    std::string op = param_str(p, 0, "sin");
    double a = param_dbl(p, 1, 0.0), da = param_dbl(p, 2, 1.0);
    double b = param_dbl(p, 3, 0.0), db = param_dbl(p, 4, 0.0);
    double v = 0.0, dv = 0.0;
    if (op == "add") { v = a + b; dv = da + db; }
    else if (op == "sub") { v = a - b; dv = da - db; }
    else if (op == "mul") { v = a * b; dv = da * b + a * db; }
    else if (op == "div") { double d = (std::fabs(b) > 1e-12) ? b : 1e-12; v = a / d; dv = (da * d - a * db) / (d * d); }
    else if (op == "sin") { v = std::sin(a); dv = da * std::cos(a); }
    else if (op == "cos") { v = std::cos(a); dv = -da * std::sin(a); }
    else if (op == "exp") { v = std::exp(safe_clamp(a, -50.0, 50.0)); dv = da * v; }
    else if (op == "log") { double s = std::max(a, 1e-12); v = std::log(s); dv = da / s; }
    else if (op == "sqrt") { double s = std::max(a, 1e-12); v = std::sqrt(s); dv = da / (2.0 * v); }
    else if (op == "pow") { double s = std::max(a, 1e-12); v = std::pow(s, b); dv = v * (b * da / s + db * std::log(s)); }
    p->push_result_double(safe_finite(v));
    p->push_result_double(safe_finite(dv));
    AU2_ABI_END(p)
}

void mod_svd3x3(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto m = param_array_doubles(p, 0, 9);
    if (m.size() < 9) { p->set_error("gfxlib: svd3x3 requires 9 doubles"); return; }
    double U[9], S[3], V[9];
    svd_3x3(m.data(), U, S, V);
    p->push_result_array_double(U, 9);
    p->push_result_array_double(S, 3);
    p->push_result_array_double(V, 9);
    AU2_ABI_END(p)
}

void mod_eigen_sym3x3(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto m = param_array_doubles(p, 0, 9);
    if (m.size() < 9) { p->set_error("gfxlib: eigen_sym3x3 requires 9 doubles"); return; }
    double vals[3], vecs[9];
    eigen_sym_3x3(m.data(), vals, vecs);
    p->push_result_array_double(vals, 3);
    p->push_result_array_double(vecs, 9);
    AU2_ABI_END(p)
}

void mod_homography_dlt(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto src = param_array_doubles(p, 0, 4096);
    auto dst = param_array_doubles(p, 1, 4096);
    if (src.size() < 8 || src.size() != dst.size() || src.size() % 2 != 0) {
        p->set_error("gfxlib: homography_dlt requires >=4 matching 2D point pairs"); return;
    }
    int n = static_cast<int>(src.size() / 2);
    auto normalize_pts = [&](const std::vector<double>& pts, std::vector<double>& out, double T[9]) {
        double cx = 0, cy = 0;
        for (int i = 0; i < n; ++i) { cx += pts[2 * i]; cy += pts[2 * i + 1]; }
        cx /= n; cy /= n;
        double mean_d = 0;
        for (int i = 0; i < n; ++i) mean_d += std::hypot(pts[2 * i] - cx, pts[2 * i + 1] - cy);
        mean_d /= n;
        double s = (mean_d > 0.0) ? (std::sqrt(2.0) / mean_d) : 1.0;
        out.resize(pts.size());
        for (int i = 0; i < n; ++i) {
            out[2 * i]     = (pts[2 * i]     - cx) * s;
            out[2 * i + 1] = (pts[2 * i + 1] - cy) * s;
        }
        T[0] = s; T[1] = 0; T[2] = -s * cx;
        T[3] = 0; T[4] = s; T[5] = -s * cy;
        T[6] = 0; T[7] = 0; T[8] = 1.0;
    };

    std::vector<double> ns, nd;
    double Ts[9], Td[9];
    normalize_pts(src, ns, Ts);
    normalize_pts(dst, nd, Td);

    std::vector<double> design(static_cast<size_t>(n) * 18);
    for (int i = 0; i < n; ++i) {
        double x = ns[2 * i], y = ns[2 * i + 1];
        double u = nd[2 * i], v = nd[2 * i + 1];
        double r0[9] = {-x, -y, -1,  0,  0,  0, u * x, u * y, u};
        double r1[9] = { 0,  0,  0, -x, -y, -1, v * x, v * y, v};
        std::copy_n(r0, 9, design.data()+18*i);
        std::copy_n(r1, 9, design.data()+18*i+9);
    }
    double h[9], V[81], sig[9];
    orthogonalize_columns<9>(design.data(), 2*n, V, sig);
    if (!(sig[7] - sig[8] > sig[0] * 1e-12)) {
        p->set_error("homography_dlt: no unique projective solution");
        return;
    }
    for (int i = 0; i < 9; ++i) h[i] = V[9*i+8];
    const double det = h[0]*(h[4]*h[8]-h[5]*h[7]) - h[1]*(h[3]*h[8]-h[5]*h[6]) + h[2]*(h[3]*h[7]-h[4]*h[6]);
    if (!(std::abs(det) > 1e-14)) { p->set_error("homography_dlt: singular transform"); return; }
    for (int i = 0; i < n; ++i) {
        const double x = ns[2*i], y = ns[2*i+1], u = nd[2*i], v = nd[2*i+1];
        const double w = h[6]*x+h[7]*y+h[8];
        const double iw = (h[3]*h[7]-h[4]*h[6])*u + (h[1]*h[6]-h[0]*h[7])*v + h[0]*h[4]-h[1]*h[3];
        if (!(std::abs(w) > 1e-13 && std::abs(iw) > 1e-13)) {
            p->set_error("homography_dlt: point at infinity");
            return;
        }
    }

    double Td_inv[9] = {
        1.0 / Td[0], 0.0, -Td[2] / Td[0],
        0.0, 1.0 / Td[4], -Td[5] / Td[4],
        0.0, 0.0, 1.0
    };
    auto mul3 = [](const double A[9], const double B[9], double C[9]) noexcept {
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                C[i * 3 + j] = A[i * 3 + 0] * B[0 * 3 + j] + A[i * 3 + 1] * B[1 * 3 + j] + A[i * 3 + 2] * B[2 * 3 + j];
    };
    double tmp[9], H[9];
    mul3(Td_inv, h, tmp);
    mul3(tmp, Ts, H);
    if (std::fabs(H[8]) > 1e-12) {
        double inv = 1.0 / H[8];
        for (double& v : H) v *= inv;
    }
    for (double v : H) if (!std::isfinite(v)) { p->set_error("homography_dlt: invalid scale"); return; }
    p->push_result_array_double(H, 9);
    AU2_ABI_END(p)
}

void mod_kabsch_align(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto pa = param_array_doubles(p, 0, 300000);
    auto pb = param_array_doubles(p, 1, 300000);
    bool allow_scale = param_bool(p, 2, false);
    if (pa.size() < 9 || pa.size() != pb.size() || pa.size() % 3 != 0) {
        p->set_error("gfxlib: kabsch_align requires >=3 matching 3D points"); return;
    }
    int n = static_cast<int>(pa.size() / 3);
    // Center relative to the first point to preserve a small cloud far from the origin.
    auto center = [n](std::vector<double>& points, double mean[3]) {
        double max_coord = 0;
        for (double x : points) max_coord = std::max(max_coord, std::abs(x));
        int e = max_coord ? std::ilogb(max_coord) : 0;
        for (double& x : points) x = std::scalbn(x, -e);
        for (int c = 0; c < 3; ++c) {
            const double origin = points[c];
            double sum = 0, err = 0;
            for (int i = 0; i < n; ++i) {
                double& v = points[3*i+c];
                v -= origin;
                const double term = v - err, next = sum + term;
                err = (next - sum) - term;
                sum = next;
            }
            mean[c] = origin + sum / n;
            for (int i = 0; i < n; ++i) points[3*i+c] -= sum / n;
        }
        return e;
    };
    double ca[3], cb[3];
    const int ea = center(pa, ca), eb = center(pb, cb);

    double H[9] = {};
    double var_a = 0.0;
    for (int i = 0; i < n; ++i) {
        const double* ax = &pa[3*i];
        const double* bx = &pb[3*i];
        var_a += ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2];
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c)
                H[r * 3 + c] += ax[r] * bx[c];
    }
    double U[9], S[3], V[9];
    svd_3x3(H, U, S, V);
    double Ut[9];
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) Ut[i * 3 + j] = U[j * 3 + i];
    auto mul3 = [](const double A[9], const double B[9], double C[9]) noexcept {
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                C[i * 3 + j] = A[i * 3 + 0] * B[0 * 3 + j] + A[i * 3 + 1] * B[1 * 3 + j] + A[i * 3 + 2] * B[2 * 3 + j];
    };
    double R[9];
    mul3(V, Ut, R);
    double detR = R[0] * (R[4] * R[8] - R[5] * R[7]) - R[1] * (R[3] * R[8] - R[5] * R[6]) + R[2] * (R[3] * R[7] - R[4] * R[6]);
    double sgn = (detR < 0.0) ? -1.0 : 1.0;
    if (sgn < 0.0) {
        V[2] = -V[2]; V[5] = -V[5]; V[8] = -V[8];
        mul3(V, Ut, R);
    }
    double scale = 1.0;
    const bool fit = allow_scale && var_a > 0;
    const double ratio = fit ? (S[0] + S[1] + sgn * S[2]) / var_a : 1;
    if (fit) scale = std::scalbn(ratio, eb - ea);
    double t[3];
    for (int i = 0; i < 3; ++i) {
        double rca = R[i*3]*ca[0] + R[i*3+1]*ca[1] + R[i*3+2]*ca[2];
        t[i] = fit ? std::scalbn(cb[i] - ratio * rca, eb)
                   : std::scalbn(cb[i], eb) - std::scalbn(rca, ea);
        if (!std::isfinite(t[i]) || !std::isfinite(scale)) {
            p->set_error("kabsch_align: transform outside numeric range"); return;
        }
    }
    p->push_result_array_double(R, 9);
    p->push_result_array_double(t, 3);
    p->push_result_double(scale);
    AU2_ABI_END(p)
}

void mod_kalman_create(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto k = std::make_shared<KalmanResource>();
    k->q = safe_clamp(param_dbl(p, 0, 0.01), 1e-9, 1e6, 0.01);
    k->r = safe_clamp(param_dbl(p, 1, 0.1),  1e-9, 1e6, 0.1);
    auto hnd = g_handles.insert(HandleKind::Kalman, k);
    p->push_result_double(hnd.to_double());
    AU2_ABI_END(p)
}

void mod_kalman_update(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto k = g_handles.get<KalmanResource>(param_dbl(p, 0, -1.0), HandleKind::Kalman);
    if (!k) { p->set_error("gfxlib: invalid Kalman handle"); return; }
    std::lock_guard<std::mutex> lk(k->mtx);
    k->update(param_dbl(p, 1, 0.0), safe_clamp(param_dbl(p, 2, 1.0 / 60.0), 1e-5, 10.0, 1.0 / 60.0));
    p->push_result_double(k->x);
    p->push_result_double(k->v);
    AU2_ABI_END(p)
}

void mod_savgol_filter(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto arr = param_array_doubles(p, 0, 500000);
    int win = std::clamp(param_int(p, 1, 7), 3, 51);
    if ((win & 1) == 0) ++win;
    int deg = std::clamp(param_int(p, 2, 2), 1, std::min(6, win - 1));
    int deriv = std::clamp(param_int(p, 3, 0), 0, deg);
    if (arr.empty()) { p->push_result_array_double(nullptr, 0); return; }

    int m = win / 2;
    // Project onto discrete monic orthogonal polynomials on [-1,1].
    // Symmetry removes the diagonal term in the three-term recurrence.
    double basis[7][51] = {}, norms[7] = {}, derivatives[7][7] = {}, w[51] = {};
    derivatives[0][0] = 1;
    for (int k = 0; k <= deg; ++k) {
        const double beta = k < 2 ? 0 : norms[k-1]/norms[k-2];
        for (int j = 0; j < win; ++j) {
            const double x = double(j-m)/m;
            double v = k ? x * basis[k-1][j] : 1;
            if (k >= 2) v -= beta * basis[k-2][j];
            basis[k][j] = v;
            norms[k] += v*v;
        }
        if (k) for (int j = 0; j <= k; ++j) {
            // Derivatives in sample units, evaluated at the center.
            if (j) derivatives[k][j] = (double(j)/m) * derivatives[k-1][j-1];
            if (k >= 2) derivatives[k][j] -= beta * derivatives[k-2][j];
        }
        const double factor = derivatives[k][deriv]/norms[k];
        for (int j = 0; j < win; ++j) w[j] += factor*basis[k][j];
    }
    int n = static_cast<int>(arr.size());
    std::vector<double> out(n);
    for (int i = 0; i < n; ++i) {
        // Pair symmetric samples. Subtract DC before differentiation.
        double s = deriv ? 0 : arr[i];
        for (int j = 1; j <= m; ++j) {
            double lo = arr[std::max(i-j,0)], hi = arr[std::min(i+j,n-1)];
            s += w[m+j] * ((deriv & 1) ? hi-lo : (lo-arr[i])+(hi-arr[i]));
        }
        out[i] = s;
    }
    p->push_result_array_double(out.data(), n);
    AU2_ABI_END(p)
}

void mod_audio_fft(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto pcm = param_array_doubles(p, 0, 65536);
    int win_kind = std::clamp(param_int(p, 1, 0), 0, 2);
    int n = 1;
    while (n < static_cast<int>(pcm.size()) && n < 16384) n <<= 1;
    if (n < 16) n = 16;
    std::vector<float> re(n, 0.0f), im(n, 0.0f);
    int copy_n = std::min(n, static_cast<int>(pcm.size()));
    const bool amplitude = param_bool(p, 2, false);
    double window_sum = 0;
    for (int i = 0; i < copy_n; ++i) {
        double w = 1.0;
        double th = TAU_D * i / std::max(1, copy_n - 1);
        if (win_kind == 0) w = 0.5 * (1.0 - std::cos(th));
        else if (win_kind == 1) w = 0.35875 - 0.48829 * std::cos(th) + 0.14128 * std::cos(2 * th) - 0.01168 * std::cos(3 * th);
        if (amplitude && copy_n < 3) w = 1;
        window_sum += w;
        re[i] = static_cast<float>(safe_clamp(pcm[i] * w, -1e18, 1e18, 0.0));
    }
    fft_radix2_inplace(re.data(), im.data(), n, false);
    int half = n / 2 + 1;
    std::vector<double> mag(half), phase(half);
    double inv_n = 2.0 / n;
    for (int i = 0; i < half; ++i) {
        // DC and Nyquist have no conjugate partner in a one-sided spectrum.
        const double gain = amplitude && window_sum > 0
            ? (i == 0 || i == n/2 ? 1.0 : 2.0) / window_sum : inv_n;
        mag[i]   = std::hypot(re[i], im[i]) * gain;
        phase[i] = std::atan2(im[i], re[i]);
    }
    p->push_result_array_double(mag.data(), half);
    p->push_result_array_double(phase.data(), half);
    AU2_ABI_END(p)
}

void mod_audio_mir_create(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto mir = std::make_shared<AudioMIRResource>();
    mir->sample_rate = safe_clamp(param_dbl(p, 0, 48000.0), 8000.0, 192000.0, 48000.0);
    auto hnd = g_handles.insert(HandleKind::AudioMIR, mir);
    p->push_result_double(hnd.to_double());
    AU2_ABI_END(p)
}

void mod_audio_cqt(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto mir = g_handles.get<AudioMIRResource>(param_dbl(p, 0, -1.0), HandleKind::AudioMIR);
    if (!mir) { p->set_error("gfxlib: invalid AudioMIR handle"); return; }
    std::lock_guard<std::mutex> lk(mir->mtx);
    auto pcm = param_array_doubles(p, 1, 65536);
    double sr = safe_clamp(param_dbl(p, 2, mir->sample_rate), 8000.0, 192000.0, mir->sample_rate);
    double bins[AudioMIRResource::CQT_BINS];
    double chroma[12];
    mir->compute_cqt(pcm, sr, bins, chroma);
    p->push_result_array_double(bins, AudioMIRResource::CQT_BINS);
    p->push_result_array_double(chroma, 12);
    AU2_ABI_END(p)
}

void mod_audio_analyze(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto mir = g_handles.get<AudioMIRResource>(param_dbl(p, 0, -1.0), HandleKind::AudioMIR);
    if (!mir) { p->set_error("gfxlib: invalid AudioMIR handle"); return; }
    std::lock_guard<std::mutex> lk(mir->mtx);
    auto pcm = param_array_doubles(p, 1, 65536);
    double sr = safe_clamp(param_dbl(p, 2, mir->sample_rate), 8000.0, 192000.0, mir->sample_rate);
    double dt = safe_clamp(param_dbl(p, 3, 1.0 / 60.0), 1e-4, 1.0, 1.0 / 60.0);

    double bins[AudioMIRResource::CQT_BINS];
    double chroma[12];
    mir->compute_cqt(pcm, sr, bins, chroma);

    double flux = 0.0;
    for (int k = 0; k < AudioMIRResource::CQT_BINS; ++k) {
        double lm = std::log1p(20.0 * bins[k]);
        double d = lm - mir->prev_log_mag[k];
        if (d > 0.0) flux += d;
        mir->prev_log_mag[k] = lm;
    }
    mir->flux_hist.push_back(flux);
    if (mir->flux_hist.size() > 240) mir->flux_hist.erase(mir->flux_hist.begin());

    double med = 0.0;
    if (!mir->flux_hist.empty()) {
        std::vector<double> tmp = mir->flux_hist;
        std::nth_element(tmp.begin(), tmp.begin() + tmp.size() / 2, tmp.end());
        med = tmp[tmp.size() / 2];
    }
    bool onset = (flux > med * 1.6 + 0.25);

    if (mir->flux_hist.size() >= 60) {
        double fps = 1.0 / dt;
        int min_lag = std::max(4, static_cast<int>(fps * 60.0 / 190.0));
        int max_lag = std::min(static_cast<int>(mir->flux_hist.size()) - 2, static_cast<int>(fps * 60.0 / 60.0));
        double best_score = -1.0; int best_lag = min_lag;
        for (int lag = min_lag; lag <= max_lag; ++lag) {
            double ac = 0.0;
            size_t cnt = mir->flux_hist.size() - lag;
            for (size_t i = 0; i < cnt; ++i) ac += mir->flux_hist[i] * mir->flux_hist[i + lag];
            double bpm = 60.0 * fps / lag;
            double prior = std::exp(-0.5 * std::pow(std::log2(bpm / 120.0) / 0.6, 2.0));
            double sc = (ac / std::max<size_t>(1, cnt)) * prior;
            if (sc > best_score) { best_score = sc; best_lag = lag; }
        }
        if (best_score > 1e-6) mir->est_bpm = 0.85 * mir->est_bpm + 0.15 * (60.0 * fps / best_lag);
    }
    mir->beat_phase = std::fmod(mir->beat_phase + dt * (mir->est_bpm / 60.0), 1.0);

    double sub = 0, kick = 0, mid = 0, air = 0;
    for (int k = 0; k < 12; ++k) sub += bins[k];
    for (int k = 12; k < 32; ++k) kick += bins[k];
    for (int k = 32; k < 66; ++k) mid += bins[k];
    for (int k = 66; k < 84; ++k) air += bins[k];
    double peak_pcm = 0.0;
    for (double s : pcm) peak_pcm = std::max(peak_pcm, std::fabs(s));
    double rms = 0.0;
    if (!pcm.empty() && peak_pcm > 0.0 && std::isfinite(peak_pcm)) {
        double inv_pk = 1.0 / peak_pcm;
        double sum_sq = 0.0;
        for (double s : pcm) {
            double ns = s * inv_pk;
            sum_sq += ns * ns;
        }
        rms = safe_finite(peak_pcm * std::sqrt(sum_sq / static_cast<double>(pcm.size())), 0.0);
    }
    double a_att = std::exp(-dt / 0.008), a_rel = std::exp(-dt / 0.15);
    double a = (rms > mir->env_fast) ? a_att : a_rel;
    mir->env_fast = safe_finite(a * mir->env_fast + (1.0 - a) * rms, 0.0);

    LPCSTR keys[9] = {"flux", "onset", "bpm", "beat_phase", "rms", "env", "sub", "kick", "mid"};
    double vals[9] = {flux, onset ? 1.0 : 0.0, mir->est_bpm, mir->beat_phase, rms, mir->env_fast, sub / 12.0, kick / 20.0, (mid + air) / 52.0};
    const bool spectrum = param_bool(p, 4, false);
    p->push_result_table_double(keys, vals, 9);
    if (spectrum && p->push_result_array_double) {
        p->push_result_array_double(bins, AudioMIRResource::CQT_BINS);
        p->push_result_array_double(chroma, 12);
    }
    AU2_ABI_END(p)
}

static std::wstring utf8_to_wide(const char* s) {
    if (!s || !*s) return L"Arial";
    int len = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    if (len <= 1) return L"Arial";
    std::wstring w(static_cast<size_t>(len - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, -1, w.data(), len);
    return w;
}

void mod_font_outline(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    std::wstring font = utf8_to_wide(param_str(p, 0, "Arial"));
    uint32_t cp = static_cast<uint32_t>(param_int(p, 1, 'A'));
    float em = static_cast<float>(safe_clamp(param_dbl(p, 2, 100.0), 4.0, 2048.0, 100.0));
    double tol = safe_clamp(param_dbl(p, 3, 0.35), 0.05, 10.0, 0.35);

    std::vector<PolyContour> contours;
    if (std::string_view(param_str(p, 4)) == "coverage") {
        p->push_result_boolean(cp <= 0x10ffffu && (cp < 0xd800u || cp > 0xdfffu) &&
                               extract_glyph_contours_dwrite(font, cp, em, tol, contours, true, param_bool(p, 5)));
        return;
    }
    if (!extract_glyph_contours_dwrite(font, cp, em, tol, contours)) {
        extract_glyph_contours_gdi(font, cp, em, contours);
    }
    if (contours.empty()) { p->set_error("gfxlib: failed to extract glyph outline"); return; }

    const size_t nc = contours.size();
    std::vector<double> abs_area(nc, 0.0);
    for (size_t i = 0; i < nc; ++i) {
        double area = 0.0;
        const auto& pts = contours[i].pts;
        for (size_t k = 0; k < pts.size(); ++k) {
            const Vec2& a = pts[k], &b = pts[(k + 1) % pts.size()];
            area += double(a.x) * b.y - double(b.x) * a.y;
        }
        abs_area[i] = std::fabs(area);
    }

    auto pip = [](const std::vector<Vec2>& ring, Vec2 q) noexcept -> bool {
        bool inside = false;
        size_t rn = ring.size();
        for (size_t i = 0, j = rn - 1; i < rn; j = i++) {
            double yi = ring[i].y, yj = ring[j].y;
            if ((yi > q.y) != (yj > q.y)) {
                double xi = ring[i].x, xj = ring[j].x;
                double xint = xi + (q.y - yi) * (xj - xi) / (yj - yi);
                if (q.x < xint) inside = !inside;
            }
        }
        return inside;
    };

    std::vector<int> depth(nc, 0);
    std::vector<int> parent(nc, -1);
    for (size_t i = 0; i < nc; ++i) {
        if (contours[i].pts.empty()) continue;
        Vec2 probe = contours[i].pts[0];
        double best_parent_area = std::numeric_limits<double>::infinity();
        for (size_t j = 0; j < nc; ++j) {
            if (i == j || abs_area[j] <= abs_area[i]) continue;
            if (pip(contours[j].pts, probe)) {
                ++depth[i];
                if (abs_area[j] < best_parent_area) {
                    best_parent_area = abs_area[j];
                    parent[i] = static_cast<int>(j);
                }
            }
        }
    }

    std::vector<double> all_pts;
    std::vector<int> contour_base(nc, 0);
    for (size_t i = 0; i < nc; ++i) {
        contour_base[i] = static_cast<int>(all_pts.size() / 2);
        for (const auto& pt : contours[i].pts) {
            all_pts.push_back(pt.x);
            all_pts.push_back(pt.y);
        }
    }

    std::vector<int> tris;
    for (size_t i = 0; i < nc; ++i) {
        if ((depth[i] & 1) != 0) continue; // holes are triangulated with their enclosing outer ring
        std::vector<double> outer_xy;
        std::vector<std::vector<double>> holes_xy;
        std::vector<int> local_to_global;
        outer_xy.reserve(contours[i].pts.size() * 2);
        for (size_t k = 0; k < contours[i].pts.size(); ++k) {
            outer_xy.push_back(contours[i].pts[k].x);
            outer_xy.push_back(contours[i].pts[k].y);
            local_to_global.push_back(contour_base[i] + static_cast<int>(k));
        }
        for (size_t j = 0; j < nc; ++j) {
            if (parent[j] == static_cast<int>(i) && (depth[j] & 1) != 0) {
                std::vector<double> hring;
                hring.reserve(contours[j].pts.size() * 2);
                for (size_t k = 0; k < contours[j].pts.size(); ++k) {
                    hring.push_back(contours[j].pts[k].x);
                    hring.push_back(contours[j].pts[k].y);
                    local_to_global.push_back(contour_base[j] + static_cast<int>(k));
                }
                holes_xy.push_back(std::move(hring));
            }
        }
        auto sub_tris = earcut_triangulate_2d(outer_xy, holes_xy);
        for (int lid : sub_tris) {
            if (lid >= 0 && static_cast<size_t>(lid) < local_to_global.size()) {
                tris.push_back(local_to_global[static_cast<size_t>(lid)]);
            }
        }
    }
    p->push_result_array_double(all_pts.data(), static_cast<int>(all_pts.size()));
    p->push_result_array_int(tris.empty() ? nullptr : tris.data(), static_cast<int>(tris.size()));
    p->push_result_int(static_cast<int>(contours.size()));
    AU2_ABI_END(p)
}

void mod_font_msdf_generate(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    std::wstring font = utf8_to_wide(param_str(p, 0, "Arial"));
    uint32_t cp = static_cast<uint32_t>(param_int(p, 1, 'A'));
    auto* dst = static_cast<PIXEL_RGBA*>(p->get_param_data(2));
    int w = param_int(p, 3, 64), h = param_int(p, 4, 64);
    float px_range = static_cast<float>(safe_clamp(param_dbl(p, 5, 4.0), 1.0, 32.0, 4.0));
    if (!validate_image_ptr_dims(dst, w, h) || w > 512 || h > 512) {
        p->set_error("gfxlib: invalid MSDF target buffer (max 512x512)"); return;
    }
    std::vector<PolyContour> contours;
    if (!extract_glyph_contours_dwrite(font, cp, 128.0f, 0.25, contours)) {
        extract_glyph_contours_gdi(font, cp, 128.0f, contours);
    }
    if (contours.empty()) { p->set_error("gfxlib: failed to extract glyph for MSDF"); return; }
    generate_msdf_from_contours(contours, dst, w, h, px_range);
    p->push_result_boolean(true);
    AU2_ABI_END(p)
}

void mod_layout_circle_pack(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    double w = safe_clamp(param_dbl(p, 0, 500.0), 10.0, 16384.0, 500.0);
    double h = safe_clamp(param_dbl(p, 1, 500.0), 10.0, 16384.0, 500.0);
    int target_n = std::clamp(param_int(p, 2, 100), 1, 5000);
    double r_min = safe_clamp(param_dbl(p, 3, 5.0), 1.0, 500.0, 5.0);
    double r_max = safe_clamp(param_dbl(p, 4, 40.0), r_min, 1000.0, 40.0);
    uint64_t rng = splitmix64(static_cast<uint64_t>(param_int(p, 5, 7)) + 1ULL);

    struct Circ { double x, y, r; };
    std::vector<Circ> cs;
    cs.reserve(target_n);
    auto u01 = [&]() noexcept { return (pcg32_next(rng) >> 8) / 16777216.0; };
    int attempts = target_n * 25;
    for (int a = 0; a < attempts && static_cast<int>(cs.size()) < target_n; ++a) {
        double cx = r_min + u01() * std::max(1.0, w - 2.0 * r_min);
        double cy = r_min + u01() * std::max(1.0, h - 2.0 * r_min);
        double max_r = std::min({r_max, cx, cy, w - cx, h - cy});
        for (const auto& c : cs) {
            double d = std::hypot(cx - c.x, cy - c.y) - c.r;
            if (d < max_r) max_r = d;
            if (max_r < r_min) break;
        }
        if (max_r >= r_min) cs.push_back({cx, cy, max_r});
    }
    std::vector<double> out(cs.size() * 3);
    for (size_t i = 0; i < cs.size(); ++i) { out[3 * i] = cs[i].x; out[3 * i + 1] = cs[i].y; out[3 * i + 2] = cs[i].r; }
    p->push_result_array_double(out.data(), static_cast<int>(out.size()));
    AU2_ABI_END(p)
}

void mod_layout_lloyd_voronoi(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto pts = param_array_doubles(p, 0, 2048);
    double w = safe_clamp(param_dbl(p, 1, 256.0), 8.0, 4096.0, 256.0);
    double h = safe_clamp(param_dbl(p, 2, 256.0), 8.0, 4096.0, 256.0);
    int iters = std::clamp(param_int(p, 3, 5), 1, 30);
    if (pts.size() < 4 || pts.size() % 2 != 0) { p->set_error("gfxlib: Lloyd Voronoi requires >=2 2D seeds"); return; }
    int n = static_cast<int>(pts.size() / 2);
    int gw = 64, gh = 64;
    for (int it = 0; it < iters; ++it) {
        std::vector<double> sx(n, 0.0), sy(n, 0.0), cnt(n, 0.0);
        for (int gy = 0; gy < gh; ++gy) {
            double py = (gy + 0.5) * h / gh;
            for (int gx = 0; gx < gw; ++gx) {
                double px = (gx + 0.5) * w / gw;
                int best = 0; double bd = 1e30;
                for (int i = 0; i < n; ++i) {
                    double d = (px - pts[2 * i]) * (px - pts[2 * i]) + (py - pts[2 * i + 1]) * (py - pts[2 * i + 1]);
                    if (d < bd) { bd = d; best = i; }
                }
                sx[best] += px; sy[best] += py; cnt[best] += 1.0;
            }
        }
        for (int i = 0; i < n; ++i) {
            if (cnt[i] > 0.0) { pts[2 * i] = sx[i] / cnt[i]; pts[2 * i + 1] = sy[i] / cnt[i]; }
        }
    }
    p->push_result_array_double(pts.data(), static_cast<int>(pts.size()));
    AU2_ABI_END(p)
}

namespace {
// B.getcolor.nearby uses directed K-nearest queries, then emits an undirected
// edge at its first occurrence. Equal distances are ordered by input index.
struct LinkTree {
    using Point = std::array<double, 3>;
    struct Node {
        Point lo, hi;
        double split;
        int axis;
    };
    struct Nearest {
        std::array<std::pair<double, int>, 32> hits{};
        int used = 0;
        int limit;
        double radius2;

        double cutoff() const {
            return used < limit ? radius2 : hits[used-1].first;
        }
        void insert(double d, int id) {
            if (d <= 1e-8 || d >= radius2 || d > cutoff()) return;
            const std::pair<double, int> value{d, id};
            int pos = used;
            while (pos && value < hits[pos-1]) {
                if (pos < limit) hits[pos] = hits[pos-1];
                --pos;
            }
            if (pos < limit) {
                hits[pos] = value;
                if (used < limit) ++used;
            }
        }
    };

    std::vector<Point> xyz;
    std::vector<int> order;
    std::vector<Node> nodes;
    static constexpr int leaf_size = 12;

    explicit LinkTree(int count) : xyz(count), order(count), nodes(count) {
        std::iota(order.begin(), order.end(), 0);
    }
    void build(int begin, int end) {
        if (end - begin <= leaf_size) return;
        const int mid = (begin + end) / 2;
        auto& node = nodes[mid];
        node.lo = node.hi = xyz[order[begin]];
        for (int i = begin + 1; i < end; ++i) {
            const auto& v = xyz[order[i]];
            for (int d = 0; d < 3; ++d) {
                node.lo[d] = std::min(node.lo[d], v[d]);
                node.hi[d] = std::max(node.hi[d], v[d]);
            }
        }
        int axis = 0;
        for (int d = 1; d < 3; ++d) {
            if (node.hi[d]-node.lo[d] > node.hi[axis]-node.lo[axis]) axis = d;
        }
        node.axis = axis;
        std::nth_element(order.begin()+begin, order.begin()+mid, order.begin()+end,
            [&](int a, int b) {
                return xyz[a][axis] == xyz[b][axis] ? a < b : xyz[a][axis] < xyz[b][axis];
            });
        // The right subtree may reorder order[mid] during its own partition.
        node.split = xyz[order[mid]][axis];
        build(begin, mid);
        build(mid, end);
    }
    void query(const Point& p, int begin, int end, Nearest& nearest) const {
        if (end - begin <= leaf_size) {
            for (int i = begin; i < end; ++i) {
                const auto& v = xyz[order[i]];
                const double dx = p[0]-v[0], dy = p[1]-v[1], dz = p[2]-v[2];
                nearest.insert(dx*dx + dy*dy + dz*dz, order[i]);
            }
            return;
        }
        const int mid = (begin + end) / 2;
        const auto& node = nodes[mid];
        double low = 0, high = 0;
        for (int d = 0; d < 3; ++d) {
            const double a = node.lo[d]-p[d], b = p[d]-node.hi[d];
            const double delta = std::max(0.0, std::max(a,b));
            low += delta*delta;
            high += std::max(a*a,b*b);
        }
        if (low > nearest.cutoff() || high <= 1e-8) return;
        const int d = node.axis;
        const double diff = p[d]-node.split;
        const bool left = diff < 0;
        query(p, left ? begin : mid, left ? mid : end, nearest);
        // A tied candidate in the opposite branch can have a smaller id.
        if (diff*diff <= nearest.cutoff())
            query(p, left ? mid : begin, left ? end : mid, nearest);
    }
};
} // namespace

void mod_proximity_links(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    if (!p || !p->push_result_boolean) return;
    if (!p->get_param_num || !p->get_param_array_num || !p->get_param_array_double ||
        !p->get_param_double || !p->push_result_array_double || p->get_param_num() != 3 ||
        (host_has_param_type(p) && (p->get_param_type(0) != PARAM_TYPE::TABLE ||
          p->get_param_type(1) != PARAM_TYPE::NUMBER || p->get_param_type(2) != PARAM_TYPE::NUMBER))) {
        p->push_result_boolean(false);
        return;
    }
    const int size = p->get_param_array_num(0), n = size / 3;
    const double radius = p->get_param_double(1), k = p->get_param_double(2);
    if (n < 2 || n > 16384 || size % 3 || !std::isfinite(radius) || radius <= 0 ||
        radius > 1e12 || !std::isfinite(k) || k < 1 || k > 32 || k != std::floor(k) ||
        n*k > 262144) {
        p->push_result_boolean(false);
        return;
    }
    const int limit = static_cast<int>(k);
    LinkTree tree(n);
    for (int i = 0; i < size; ++i) {
        const double v = p->get_param_array_double(0, i);
        if (!std::isfinite(v) || std::abs(v) > 1e12) {
            p->push_result_boolean(false);
            return;
        }
        tree.xyz[i/3][i%3] = v;
    }
    tree.build(0, n);
    std::vector<int> earlier(n * limit, -1);
    std::vector<double> links;
    links.reserve(3 * n * limit);
    for (int i = 0; i < n; ++i) {
        LinkTree::Nearest nearest{{}, 0, limit, radius*radius};
        tree.query(tree.xyz[i], 0, n, nearest);
        for (int j = 0; j < nearest.used; ++j) {
            const auto [d, id] = nearest.hits[j];
            if (id < i) {
                const auto row = earlier.begin() + id * limit;
                if (std::find(row, row + limit, i) != row + limit) continue;
            } else {
                earlier[i * limit + j] = id;
            }
            links.push_back(i+1);
            links.push_back(id+1);
            links.push_back(1.0 - std::sqrt(d)/radius);
        }
    }
    p->push_result_array_double(links.data(), static_cast<int>(links.size()));
    AU2_ABI_END(p)
}

void mod_layout_graph_fr(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto pos   = param_array_doubles(p, 0, 4096);
    auto edges = param_array_ints(p, 1, 16384);
    double w = safe_clamp(param_dbl(p, 2, 400.0), 10.0, 8192.0, 400.0);
    double h = safe_clamp(param_dbl(p, 3, 400.0), 10.0, 8192.0, 400.0);
    int iters = std::clamp(param_int(p, 4, 30), 1, 200);
    if (pos.size() < 4 || pos.size() % 2 != 0) { p->set_error("gfxlib: invalid graph nodes"); return; }
    int n = static_cast<int>(pos.size() / 2);
    double k = std::sqrt((w * h) / std::max(1, n));
    double temp = std::min(w, h) * 0.15;
    std::vector<double> dx(n), dy(n);
    for (int it = 0; it < iters; ++it) {
        std::fill(dx.begin(), dx.end(), 0.0);
        std::fill(dy.begin(), dy.end(), 0.0);
        for (int i = 0; i < n; ++i) {
            for (int j = i + 1; j < n; ++j) {
                double rx = pos[2 * i] - pos[2 * j], ry = pos[2 * i + 1] - pos[2 * j + 1];
                double d = std::max(std::hypot(rx, ry), 1e-4);
                double f = (k * k) / d;
                double fx = (rx / d) * f, fy = (ry / d) * f;
                dx[i] += fx; dy[i] += fy; dx[j] -= fx; dy[j] -= fy;
            }
        }
        for (size_t e = 0; e + 1 < edges.size(); e += 2) {
            int u = edges[e], v = edges[e + 1];
            if (u < 0 || v < 0 || u >= n || v >= n || u == v) continue;
            double rx = pos[2 * u] - pos[2 * v], ry = pos[2 * u + 1] - pos[2 * v + 1];
            double d = std::max(std::hypot(rx, ry), 1e-4);
            double scale = d / k;
            double fx = rx * scale, fy = ry * scale;
            dx[u] -= fx; dy[u] -= fy; dx[v] += fx; dy[v] += fy;
        }
        for (int i = 0; i < n; ++i) {
            double d = std::max(std::hypot(dx[i], dy[i]), 1e-6);
            double step = std::min(d, temp);
            double ux = std::isfinite(dx[i] / d) ? (dx[i] / d) : 0.0;
            double uy = std::isfinite(dy[i] / d) ? (dy[i] / d) : 0.0;
            pos[2 * i]     = safe_clamp(pos[2 * i]     + ux * step, 0.0, w, w * 0.5);
            pos[2 * i + 1] = safe_clamp(pos[2 * i + 1] + uy * step, 0.0, h, h * 0.5);
        }
        temp *= 0.94;
    }
    p->push_result_array_double(pos.data(), static_cast<int>(pos.size()));
    AU2_ABI_END(p)
}

}
