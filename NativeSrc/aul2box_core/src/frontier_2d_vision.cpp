#include "aul2box_common.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <limits>
#include <memory>
#include <queue>
#include <unordered_set>
#include <utility>
#include <vector>

namespace sgfx {
namespace {

static inline float rgba_luma01(const PIXEL_RGBA& px) noexcept {
    return (0.2126f * px.r + 0.7152f * px.g + 0.0722f * px.b) * (1.0f / 255.0f);
}

static inline uint8_t clamp_u8_f(float v) noexcept {
    if (!std::isfinite(v)) return 0;
    if (v <= 0.0f) return 0;
    if (v >= 255.0f) return 255;
    return static_cast<uint8_t>(v + 0.5f);
}

// O(1)-per-pixel Separable Sliding-Window Box Mean (double accumulator)

static void box_mean_2d(const float* src, float* dst, float* tmp, int w, int h, int r) {
    r = std::max(0, r);
    if (r == 0) {
        std::memcpy(dst, src, static_cast<size_t>(w) * static_cast<size_t>(h) * sizeof(float));
        return;
    }
    // Horizontal pass: src -> tmp
    g_pool.parallel_for(h, 8, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const float* srow = src + static_cast<size_t>(y) * w;
            float* trow = tmp + static_cast<size_t>(y) * w;
            double sum = 0.0;
            int cnt = 0;
            int hi_init = std::min(w - 1, r);
            for (int x = 0; x <= hi_init; ++x) { sum += srow[x]; ++cnt; }
            for (int x = 0; x < w; ++x) {
                trow[x] = static_cast<float>(sum / static_cast<double>(cnt));
                int rem_x = x - r;
                if (rem_x >= 0) { sum -= srow[rem_x]; --cnt; }
                int add_x = x + r + 1;
                if (add_x < w)  { sum += srow[add_x]; ++cnt; }
            }
        }
    });
    // Vertical pass: tmp -> dst (tiled by column chunks for cache locality)
    g_pool.parallel_for(w, 16, [&](int x0, int x1) {
        std::vector<double> col_sum(static_cast<size_t>(x1 - x0), 0.0);
        int cnt = 0;
        int hi_init = std::min(h - 1, r);
        for (int y = 0; y <= hi_init; ++y) {
            const float* row = tmp + static_cast<size_t>(y) * w + x0;
            for (int k = 0; k < x1 - x0; ++k) col_sum[static_cast<size_t>(k)] += row[k];
            ++cnt;
        }
        for (int y = 0; y < h; ++y) {
            float* drow = dst + static_cast<size_t>(y) * w + x0;
            double inv_c = 1.0 / static_cast<double>(cnt);
            for (int k = 0; k < x1 - x0; ++k) drow[k] = static_cast<float>(col_sum[static_cast<size_t>(k)] * inv_c);
            int rem_y = y - r;
            if (rem_y >= 0) {
                const float* row = tmp + static_cast<size_t>(rem_y) * w + x0;
                for (int k = 0; k < x1 - x0; ++k) col_sum[static_cast<size_t>(k)] -= row[k];
                --cnt;
            }
            int add_y = y + r + 1;
            if (add_y < h) {
                const float* row = tmp + static_cast<size_t>(add_y) * w + x0;
                for (int k = 0; k < x1 - x0; ++k) col_sum[static_cast<size_t>(k)] += row[k];
                ++cnt;
            }
        }
    });
}

// Separable 5-tap Gaussian [1,4,6,4,1]/16 & Scharr 3x3 Gradients

static void gauss5_blur(const float* src, float* dst, int w, int h) {
    std::vector<float> tmp(static_cast<size_t>(w) * h);
    auto clamp_i = [](int v, int hi) noexcept { return v < 0 ? 0 : (v >= hi ? hi - 1 : v); };
    g_pool.parallel_for(h, 8, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const float* s = src + static_cast<size_t>(y) * w;
            float* t = tmp.data() + static_cast<size_t>(y) * w;
            for (int x = 0; x < w; ++x) {
                t[x] = (s[clamp_i(x - 2, w)] + 4.0f * s[clamp_i(x - 1, w)] +
                        6.0f * s[x] + 4.0f * s[clamp_i(x + 1, w)] + s[clamp_i(x + 2, w)]) * (1.0f / 16.0f);
            }
        }
    });
    g_pool.parallel_for(h, 8, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const float* r0 = tmp.data() + static_cast<size_t>(clamp_i(y - 2, h)) * w;
            const float* r1 = tmp.data() + static_cast<size_t>(clamp_i(y - 1, h)) * w;
            const float* r2 = tmp.data() + static_cast<size_t>(y) * w;
            const float* r3 = tmp.data() + static_cast<size_t>(clamp_i(y + 1, h)) * w;
            const float* r4 = tmp.data() + static_cast<size_t>(clamp_i(y + 2, h)) * w;
            float* d = dst + static_cast<size_t>(y) * w;
            for (int x = 0; x < w; ++x) {
                d[x] = (r0[x] + 4.0f * r1[x] + 6.0f * r2[x] + 4.0f * r3[x] + r4[x]) * (1.0f / 16.0f);
            }
        }
    });
}

static void scharr_grad(const float* src, float* gx, float* gy, int w, int h) {
    auto clamp_i = [](int v, int hi) noexcept { return v < 0 ? 0 : (v >= hi ? hi - 1 : v); };
    g_pool.parallel_for(h, 8, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const float* rm = src + static_cast<size_t>(clamp_i(y - 1, h)) * w;
            const float* r0 = src + static_cast<size_t>(y) * w;
            const float* rp = src + static_cast<size_t>(clamp_i(y + 1, h)) * w;
            float* ox = gx + static_cast<size_t>(y) * w;
            float* oy = gy + static_cast<size_t>(y) * w;
            for (int x = 0; x < w; ++x) {
                int xm = clamp_i(x - 1, w), xp = clamp_i(x + 1, w);
                ox[x] = (3.0f * (rm[xp] - rm[xm]) + 10.0f * (r0[xp] - r0[xm]) + 3.0f * (rp[xp] - rp[xm])) * (1.0f / 32.0f);
                oy[x] = (3.0f * (rp[xm] - rm[xm]) + 10.0f * (rp[x]  - rm[x])  + 3.0f * (rp[xp] - rm[xp])) * (1.0f / 32.0f);
            }
        }
    });
}

// Feature Detection Result Meta-Table: { {x, y, score}, ... }

struct FeaturePt {
    double x = 0.0, y = 0.0, score = 0.0;
};

struct FeatureListData {
    std::vector<FeaturePt> pts;
    std::vector<double> flat_xys;
    std::vector<double> flat_xy;
};

static void feat_list_gc(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    delete static_cast<FeatureListData*>(p ? p->userdata : nullptr);
    AU2_ABI_END(p)
}

static void feat_list_len(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* d = static_cast<FeatureListData*>(p ? p->userdata : nullptr);
    p->push_result_int(d ? static_cast<int>(d->pts.size()) : 0);
    AU2_ABI_END(p)
}

static void feat_list_index(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* d = static_cast<FeatureListData*>(p ? p->userdata : nullptr);
    if (!d || p->get_param_num() < 2) return;
    bool is_num = host_has_param_type(p) ? (p->get_param_type(1) == PARAM_TYPE::NUMBER)
                                         : (!p->get_param_string || p->get_param_string(1) == nullptr);
    if (is_num) {
        int raw_idx = p->get_param_int(1);
        if (raw_idx >= 1 && static_cast<size_t>(raw_idx) <= d->pts.size()) {
            const auto& pt = d->pts[static_cast<size_t>(raw_idx - 1)];
            LPCSTR keys[3] = { "x", "y", "score" };
            double vals[3] = { pt.x, pt.y, pt.score };
            p->push_result_table_double(keys, vals, 3);
        }
        return;
    }
    const char* key = p->get_param_string ? p->get_param_string(1) : nullptr;
    if (!key) return;
    if (std::strcmp(key, "count") == 0) {
        p->push_result_int(static_cast<int>(d->pts.size()));
    } else if (std::strcmp(key, "flat") == 0 || std::strcmp(key, "points") == 0) {
        p->push_result_array_double(d->flat_xys.empty() ? nullptr : d->flat_xys.data(), static_cast<int>(d->flat_xys.size()));
    } else if (std::strcmp(key, "xy") == 0) {
        p->push_result_array_double(d->flat_xy.empty() ? nullptr : d->flat_xy.data(), static_cast<int>(d->flat_xy.size()));
    }
    AU2_ABI_END(p)
}

static META_METHOD_FUNCTION g_feat_list_meta[] = {
    { "__index", feat_list_index },
    { "__len",   feat_list_len },
    { "__gc",    feat_list_gc },
    { nullptr,   nullptr }
};

// RANSAC Homography Result Meta-Table: { H={9 floats}, inliers=count, ok=bool }

struct HomographyResData {
    double H[9] = {1,0,0, 0,1,0, 0,0,1};
    int inliers = 0;
    bool ok = false;
    double rmse = 0.0;
    std::vector<int> inlier_mask;
};

static void homography_res_gc(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    delete static_cast<HomographyResData*>(p ? p->userdata : nullptr);
    AU2_ABI_END(p)
}

static void homography_res_index(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* d = static_cast<HomographyResData*>(p ? p->userdata : nullptr);
    if (!d || p->get_param_num() < 2) return;
    const char* k = p->get_param_string ? p->get_param_string(1) : nullptr;
    if (!k) return;
    if (std::strcmp(k, "H") == 0)                p->push_result_array_double(d->H, 9);
    else if (std::strcmp(k, "inliers") == 0)     p->push_result_int(d->inliers);
    else if (std::strcmp(k, "ok") == 0)          p->push_result_boolean(d->ok);
    else if (std::strcmp(k, "rmse") == 0)        p->push_result_double(d->rmse);
    else if (std::strcmp(k, "inlier_mask") == 0) p->push_result_array_int(d->inlier_mask.empty() ? nullptr : d->inlier_mask.data(),
                                                                          static_cast<int>(d->inlier_mask.size()));
    AU2_ABI_END(p)
}

static META_METHOD_FUNCTION g_homography_res_meta[] = {
    { "__index", homography_res_index },
    { "__gc",    homography_res_gc },
    { nullptr,   nullptr }
};

// Solve N x N linear system Ax = b via partial-pivoting Gaussian elimination
static bool solve_linear_system(int n, double* A, double* b, double* x) noexcept {
    for (int col = 0; col < n; ++col) {
        int piv = col;
        double maxv = -1.0;
        for (int r = col; r < n; ++r) {
            double v = std::fabs(A[r * n + col]);
            if (!std::isfinite(v)) return false;
            if (v > maxv) { maxv = v; piv = r; }
        }
        if (!(maxv >= 1e-12) || !std::isfinite(maxv)) return false;
        if (piv != col) {
            for (int c = col; c < n; ++c) std::swap(A[col * n + c], A[piv * n + c]);
            std::swap(b[col], b[piv]);
        }
        double inv = 1.0 / A[col * n + col];
        for (int r = col + 1; r < n; ++r) {
            double f = A[r * n + col] * inv;
            A[r * n + col] = 0.0;
            for (int c = col + 1; c < n; ++c) A[r * n + c] -= f * A[col * n + c];
            b[r] -= f * b[col];
        }
    }
    for (int r = n - 1; r >= 0; --r) {
        double s = b[r];
        for (int c = r + 1; c < n; ++c) s -= A[r * n + c] * x[c];
        x[r] = s / A[r * n + r];
        if (!std::isfinite(x[r])) return false;
    }
    return true;
}

// Symmetric 9x9 Jacobi eigensolver -> returns eigenvector for smallest eigenvalue
static bool smallest_eigenvector_9x9(double M[81], double out_v[9]) noexcept {
    double V[81] = {};
    for (int i = 0; i < 9; ++i) V[i * 9 + i] = 1.0;

    for (int sweep = 0; sweep < 60; ++sweep) {
        double off = 0.0;
        for (int p = 0; p < 9; ++p)
            for (int q = p + 1; q < 9; ++q)
                off += M[p * 9 + q] * M[p * 9 + q];
        if (off < 1e-24) break;

        for (int p = 0; p < 9; ++p) {
            for (int q = p + 1; q < 9; ++q) {
                double mpq = M[p * 9 + q];
                if (std::fabs(mpq) < 1e-15) continue;
                double mpp = M[p * 9 + p], mqq = M[q * 9 + q];
                double tau = (mqq - mpp) / (2.0 * mpq);
                double t = (tau >= 0.0) ? (1.0 / (tau + std::sqrt(1.0 + tau * tau)))
                                        : (-1.0 / (-tau + std::sqrt(1.0 + tau * tau)));
                double c = 1.0 / std::sqrt(1.0 + t * t);
                double s = t * c;
                M[p * 9 + p] = mpp - t * mpq;
                M[q * 9 + q] = mqq + t * mpq;
                M[p * 9 + q] = 0.0;
                M[q * 9 + p] = 0.0;
                for (int r = 0; r < 9; ++r) {
                    if (r == p || r == q) continue;
                    double mrp = M[r * 9 + p], mrq = M[r * 9 + q];
                    M[r * 9 + p] = M[p * 9 + r] = c * mrp - s * mrq;
                    M[r * 9 + q] = M[q * 9 + r] = s * mrp + c * mrq;
                }
                for (int r = 0; r < 9; ++r) {
                    double vrp = V[r * 9 + p], vrq = V[r * 9 + q];
                    V[r * 9 + p] = c * vrp - s * vrq;
                    V[r * 9 + q] = s * vrp + c * vrq;
                }
            }
        }
    }

    int best = 0;
    double best_val = M[0];
    for (int i = 1; i < 9; ++i) {
        if (M[i * 9 + i] < best_val) { best_val = M[i * 9 + i]; best = i; }
    }
    double norm2 = 0.0;
    for (int r = 0; r < 9; ++r) {
        out_v[r] = V[r * 9 + best];
        norm2 += out_v[r] * out_v[r];
    }
    if (norm2 < 1e-24) return false;
    double inv = 1.0 / std::sqrt(norm2);
    for (int r = 0; r < 9; ++r) out_v[r] *= inv;
    return true;
}

static void mat3_mul(const double A[9], const double B[9], double C[9]) noexcept {
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            C[r * 3 + c] = A[r * 3 + 0] * B[0 * 3 + c]
                         + A[r * 3 + 1] * B[1 * 3 + c]
                         + A[r * 3 + 2] * B[2 * 3 + c];
        }
    }
}

static bool fit_homography_dlt(const std::vector<double>& src, const std::vector<double>& dst,
                               const std::vector<int>& idxs, double H_out[9]) noexcept {
    const size_t n = idxs.size();
    if (n < 4) return false;

    // Hartley normalization
    double msx = 0, msy = 0, mdx = 0, mdy = 0;
    for (int id : idxs) {
        msx += src[static_cast<size_t>(id) * 2];     msy += src[static_cast<size_t>(id) * 2 + 1];
        mdx += dst[static_cast<size_t>(id) * 2];     mdy += dst[static_cast<size_t>(id) * 2 + 1];
    }
    msx /= n; msy /= n; mdx /= n; mdy /= n;
    double ds = 0.0, dd = 0.0;
    for (int id : idxs) {
        ds += std::hypot(src[static_cast<size_t>(id) * 2] - msx, src[static_cast<size_t>(id) * 2 + 1] - msy);
        dd += std::hypot(dst[static_cast<size_t>(id) * 2] - mdx, dst[static_cast<size_t>(id) * 2 + 1] - mdy);
    }
    if (ds < 1e-9 || dd < 1e-9) return false;
    double ss = (std::sqrt(2.0) * n) / ds;
    double sd = (std::sqrt(2.0) * n) / dd;

    double Hn[9] = {};
    if (n == 4) {
        // Fast exact 8x8 solve for minimal 4-point sample (h22 = 1)
        double A[64] = {}, b[8] = {}, x8[8] = {};
        for (size_t k = 0; k < 4; ++k) {
            int id = idxs[k];
            double x = (src[static_cast<size_t>(id) * 2] - msx) * ss;
            double y = (src[static_cast<size_t>(id) * 2 + 1] - msy) * ss;
            double u = (dst[static_cast<size_t>(id) * 2] - mdx) * sd;
            double v = (dst[static_cast<size_t>(id) * 2 + 1] - mdy) * sd;
            double* r0 = A + (2 * k) * 8;
            r0[0] = x; r0[1] = y; r0[2] = 1; r0[3] = 0; r0[4] = 0; r0[5] = 0; r0[6] = -u * x; r0[7] = -u * y;
            b[2 * k] = u;
            double* r1 = A + (2 * k + 1) * 8;
            r1[0] = 0; r1[1] = 0; r1[2] = 0; r1[3] = x; r1[4] = y; r1[5] = 1; r1[6] = -v * x; r1[7] = -v * y;
            b[2 * k + 1] = v;
        }
        if (!solve_linear_system(8, A, b, x8)) return false;
        for (int i = 0; i < 8; ++i) Hn[i] = x8[i];
        Hn[8] = 1.0;
    } else {
        // Overdetermined DLT via AtA 9x9 smallest eigenvector
        double AtA[81] = {};
        for (int id : idxs) {
            double x = (src[static_cast<size_t>(id) * 2] - msx) * ss;
            double y = (src[static_cast<size_t>(id) * 2 + 1] - msy) * ss;
            double u = (dst[static_cast<size_t>(id) * 2] - mdx) * sd;
            double v = (dst[static_cast<size_t>(id) * 2 + 1] - mdy) * sd;
            double r0[9] = { -x, -y, -1, 0, 0, 0, u * x, u * y, u };
            double r1[9] = { 0, 0, 0, -x, -y, -1, v * x, v * y, v };
            for (int r = 0; r < 9; ++r) {
                for (int c = 0; c < 9; ++c) {
                    AtA[r * 9 + c] += r0[r] * r0[c] + r1[r] * r1[c];
                }
            }
        }
        if (!smallest_eigenvector_9x9(AtA, Hn)) return false;
    }

    // Denormalize: H = inv(Td) * Hn * Ts
    double Ts[9]    = { ss, 0, -ss * msx,  0, ss, -ss * msy,  0, 0, 1 };
    double invTd[9] = { 1.0 / sd, 0, mdx,  0, 1.0 / sd, mdy,  0, 0, 1 };
    double tmp[9];
    mat3_mul(invTd, Hn, tmp);
    mat3_mul(tmp, Ts, H_out);

    if (std::fabs(H_out[8]) > 1e-12) {
        double inv = 1.0 / H_out[8];
        for (int i = 0; i < 9; ++i) H_out[i] *= inv;
    }
    for (int i = 0; i < 9; ++i) if (!std::isfinite(H_out[i])) return false;
    return true;
}

static bool fit_affine_ls(const std::vector<double>& src, const std::vector<double>& dst,
                          const std::vector<int>& idxs, double H_out[9]) noexcept {
    const size_t n = idxs.size();
    if (n < 3) return false;
    double msx = 0.0, msy = 0.0, mdx = 0.0, mdy = 0.0;
    for (int id : idxs) {
        msx += src[static_cast<size_t>(id) * 2];     msy += src[static_cast<size_t>(id) * 2 + 1];
        mdx += dst[static_cast<size_t>(id) * 2];     mdy += dst[static_cast<size_t>(id) * 2 + 1];
    }
    msx /= static_cast<double>(n); msy /= static_cast<double>(n);
    mdx /= static_cast<double>(n); mdy /= static_cast<double>(n);
    double ds = 0.0;
    for (int id : idxs) {
        ds = std::max(ds, std::hypot(src[static_cast<size_t>(id) * 2] - msx,
                                     src[static_cast<size_t>(id) * 2 + 1] - msy));
    }
    if (!std::isfinite(ds) || ds < 1e-12) return false;
    const double inv_s = 1.0 / ds;
    double AtA[9] = {}, bu[3] = {}, bv[3] = {};
    for (int id : idxs) {
        double x = (src[static_cast<size_t>(id) * 2] - msx) * inv_s;
        double y = (src[static_cast<size_t>(id) * 2 + 1] - msy) * inv_s;
        double u = dst[static_cast<size_t>(id) * 2] - mdx;
        double v = dst[static_cast<size_t>(id) * 2 + 1] - mdy;
        double r[3] = {x, y, 1.0};
        for (int i = 0; i < 3; ++i) {
            bu[i] += r[i] * u;
            bv[i] += r[i] * v;
            for (int j = 0; j < 3; ++j) AtA[i * 3 + j] += r[i] * r[j];
        }
    }
    double A1[9], A2[9], cu[3] = {}, cv[3] = {};
    std::memcpy(A1, AtA, sizeof(AtA));
    std::memcpy(A2, AtA, sizeof(AtA));
    if (!solve_linear_system(3, A1, bu, cu)) return false;
    if (!solve_linear_system(3, A2, bv, cv)) return false;
    H_out[0] = cu[0] * inv_s; H_out[1] = cu[1] * inv_s; H_out[2] = mdx + cu[2] - H_out[0] * msx - H_out[1] * msy;
    H_out[3] = cv[0] * inv_s; H_out[4] = cv[1] * inv_s; H_out[5] = mdy + cv[2] - H_out[3] * msx - H_out[4] * msy;
    H_out[6] = 0.0;           H_out[7] = 0.0;           H_out[8] = 1.0;
    for (int i = 0; i < 6; ++i) if (!std::isfinite(H_out[i])) return false;
    return true;
}

// Skeleton Result Meta-Table (binary mask + polyline branches)

struct SkeletonResData {
    int w = 0, h = 0, pixel_count = 0;
    std::vector<int> mask;
    std::vector<std::vector<double>> branches;
    std::vector<double> flat_branches;
    std::vector<int> branch_sizes;
};

struct SkeletonBranchesRef {
    std::shared_ptr<SkeletonResData> data;
};

static void skel_branches_gc(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    delete static_cast<SkeletonBranchesRef*>(p ? p->userdata : nullptr);
    AU2_ABI_END(p)
}
static void skel_branches_len(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* r = static_cast<SkeletonBranchesRef*>(p ? p->userdata : nullptr);
    p->push_result_int((r && r->data) ? static_cast<int>(r->data->branches.size()) : 0);
    AU2_ABI_END(p)
}
static void skel_branches_index(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* r = static_cast<SkeletonBranchesRef*>(p ? p->userdata : nullptr);
    if (!r || !r->data || p->get_param_num() < 2) return;
    int raw_idx = p->get_param_int(1);
    if (raw_idx >= 1 && static_cast<size_t>(raw_idx) <= r->data->branches.size()) {
        auto& b = r->data->branches[static_cast<size_t>(raw_idx - 1)];
        p->push_result_array_double(b.empty() ? nullptr : b.data(), static_cast<int>(b.size()));
    }
    AU2_ABI_END(p)
}
static META_METHOD_FUNCTION g_skel_branches_meta[] = {
    { "__index", skel_branches_index },
    { "__len",   skel_branches_len },
    { "__gc",    skel_branches_gc },
    { nullptr,   nullptr }
};

struct SkeletonResHolder {
    std::shared_ptr<SkeletonResData> data;
};

static void skel_res_gc(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    delete static_cast<SkeletonResHolder*>(p ? p->userdata : nullptr);
    AU2_ABI_END(p)
}
static void skel_res_len(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* h = static_cast<SkeletonResHolder*>(p ? p->userdata : nullptr);
    p->push_result_int((h && h->data) ? static_cast<int>(h->data->branches.size()) : 0);
    AU2_ABI_END(p)
}
static void skel_res_index(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* h = static_cast<SkeletonResHolder*>(p ? p->userdata : nullptr);
    if (!h || !h->data || p->get_param_num() < 2) return;
    auto& d = *h->data;
    bool is_num = host_has_param_type(p) ? (p->get_param_type(1) == PARAM_TYPE::NUMBER)
                                         : (!p->get_param_string || p->get_param_string(1) == nullptr);
    if (is_num) {
        int raw_idx = p->get_param_int(1);
        if (raw_idx >= 1 && static_cast<size_t>(raw_idx) <= d.branches.size()) {
            auto& b = d.branches[static_cast<size_t>(raw_idx - 1)];
            p->push_result_array_double(b.empty() ? nullptr : b.data(), static_cast<int>(b.size()));
        }
        return;
    }
    const char* k = p->get_param_string ? p->get_param_string(1) : nullptr;
    if (!k) return;
    if (std::strcmp(k, "mask") == 0) {
        p->push_result_array_int(d.mask.empty() ? nullptr : d.mask.data(), static_cast<int>(d.mask.size()));
    } else if (std::strcmp(k, "branches") == 0) {
        p->push_result_meta_table(g_skel_branches_meta, new SkeletonBranchesRef{ h->data });
    } else if (std::strcmp(k, "num_branches") == 0) {
        p->push_result_int(static_cast<int>(d.branches.size()));
    } else if (std::strcmp(k, "pixel_count") == 0) {
        p->push_result_int(d.pixel_count);
    } else if (std::strcmp(k, "w") == 0) {
        p->push_result_int(d.w);
    } else if (std::strcmp(k, "h") == 0) {
        p->push_result_int(d.h);
    } else if (std::strcmp(k, "branch_sizes") == 0) {
        p->push_result_array_int(d.branch_sizes.empty() ? nullptr : d.branch_sizes.data(), static_cast<int>(d.branch_sizes.size()));
    } else if (std::strcmp(k, "flat_branches") == 0) {
        p->push_result_array_double(d.flat_branches.empty() ? nullptr : d.flat_branches.data(), static_cast<int>(d.flat_branches.size()));
    }
    AU2_ABI_END(p)
}
static META_METHOD_FUNCTION g_skel_res_meta[] = {
    { "__index", skel_res_index },
    { "__len",   skel_res_len },
    { "__gc",    skel_res_gc },
    { nullptr,   nullptr }
};

// Forward-Energy Seam Carving Helper (Rubinstein-Shamir-Avidan 2008)

static inline float px_diff(const PIXEL_RGBA& a, const PIXEL_RGBA& b) noexcept {
    return static_cast<float>(
        std::abs(int(a.r) - int(b.r)) +
        std::abs(int(a.g) - int(b.g)) +
        std::abs(int(a.b) - int(b.b)));
}

static void find_vertical_seam_forward(const std::vector<PIXEL_RGBA>& img, int w, int h,
                                       std::vector<int>& seam_x,
                                       std::vector<float>& dp,
                                       std::vector<int8_t>& bt) {
    const size_t N = static_cast<size_t>(w) * h;
    dp.resize(N);
    bt.resize(N);

    // Row 0: simple horizontal gradient
    for (int x = 0; x < w; ++x) {
        int xm = std::max(0, x - 1), xp = std::min(w - 1, x + 1);
        dp[static_cast<size_t>(x)] = px_diff(img[static_cast<size_t>(xp)], img[static_cast<size_t>(xm)]);
        bt[static_cast<size_t>(x)] = 0;
    }

    for (int y = 1; y < h; ++y) {
        const PIXEL_RGBA* row  = img.data() + static_cast<size_t>(y) * w;
        const PIXEL_RGBA* prev = img.data() + static_cast<size_t>(y - 1) * w;
        const float* dprev = dp.data() + static_cast<size_t>(y - 1) * w;
        float* dcur = dp.data() + static_cast<size_t>(y) * w;
        int8_t* bcur = bt.data() + static_cast<size_t>(y) * w;

        for (int x = 0; x < w; ++x) {
            int xm = std::max(0, x - 1), xp = std::min(w - 1, x + 1);
            float cu = px_diff(row[xp], row[xm]);
            float best_cost = dprev[x] + cu;
            int8_t best_dir = 0;

            if (x > 0) {
                float cl = cu + px_diff(prev[x], row[xm]);
                float c = dprev[x - 1] + cl;
                if (c < best_cost) { best_cost = c; best_dir = -1; }
            }
            if (x + 1 < w) {
                float cr = cu + px_diff(prev[x], row[xp]);
                float c = dprev[x + 1] + cr;
                if (c < best_cost) { best_cost = c; best_dir = +1; }
            }
            dcur[x] = best_cost;
            bcur[x] = best_dir;
        }
    }

    seam_x.resize(static_cast<size_t>(h));
    int best_x = 0;
    float best_v = dp[static_cast<size_t>(h - 1) * w];
    for (int x = 1; x < w; ++x) {
        float v = dp[static_cast<size_t>(h - 1) * w + x];
        if (v < best_v) { best_v = v; best_x = x; }
    }
    seam_x[static_cast<size_t>(h - 1)] = best_x;
    for (int y = h - 1; y > 0; --y) {
        best_x = std::clamp(best_x + bt[static_cast<size_t>(y) * w + best_x], 0, w - 1);
        seam_x[static_cast<size_t>(y - 1)] = best_x;
    }
}

static void remove_vertical_seams(std::vector<PIXEL_RGBA>& img, int& w, int h, int count) {
    std::vector<int> seam;
    std::vector<float> dp;
    std::vector<int8_t> bt;
    for (int s = 0; s < count && w > 1; ++s) {
        find_vertical_seam_forward(img, w, h, seam, dp, bt);
        int nw = w - 1;
        for (int y = 0; y < h; ++y) {
            int sx = seam[static_cast<size_t>(y)];
            PIXEL_RGBA* src_row = img.data() + static_cast<size_t>(y) * w;
            PIXEL_RGBA* dst_row = img.data() + static_cast<size_t>(y) * nw;
            if (sx > 0) std::memmove(dst_row, src_row, static_cast<size_t>(sx) * sizeof(PIXEL_RGBA));
            if (sx < nw) std::memmove(dst_row + sx, src_row + sx + 1, static_cast<size_t>(nw - sx) * sizeof(PIXEL_RGBA));
        }
        w = nw;
        img.resize(static_cast<size_t>(w) * h);
    }
}

static void insert_vertical_seams(std::vector<PIXEL_RGBA>& img, int& w, int h, int count) {
    if (count <= 0 || w <= 0) return;
    if (w == 1) {
        int nw = 1 + count;
        std::vector<PIXEL_RGBA> grown(static_cast<size_t>(nw) * h);
        for (int y = 0; y < h; ++y) {
            PIXEL_RGBA px = img[static_cast<size_t>(y)];
            PIXEL_RGBA* dst_row = grown.data() + static_cast<size_t>(y) * nw;
            for (int x = 0; x < nw; ++x) dst_row[x] = px;
        }
        img.swap(grown);
        w = nw;
        return;
    }
    int batch = std::min(count, std::max(1, w / 2));
    while (count > 0) {
        int k = std::min(count, batch);
        // Find k lowest-energy seams on a temporary copy tracking original x indices
        std::vector<PIXEL_RGBA> work = img;
        std::vector<int> orig_x(static_cast<size_t>(w) * h);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                orig_x[static_cast<size_t>(y) * w + x] = x;

        std::vector<std::vector<int>> insert_xs(static_cast<size_t>(h));
        int cw = w;
        std::vector<int> seam;
        std::vector<float> dp;
        std::vector<int8_t> bt;
        for (int s = 0; s < k && cw > 1; ++s) {
            find_vertical_seam_forward(work, cw, h, seam, dp, bt);
            int nw = cw - 1;
            for (int y = 0; y < h; ++y) {
                int sx = seam[static_cast<size_t>(y)];
                insert_xs[static_cast<size_t>(y)].push_back(orig_x[static_cast<size_t>(y) * cw + sx]);
                PIXEL_RGBA* sr = work.data() + static_cast<size_t>(y) * cw;
                PIXEL_RGBA* dr = work.data() + static_cast<size_t>(y) * nw;
                int* sxr = orig_x.data() + static_cast<size_t>(y) * cw;
                int* dxr = orig_x.data() + static_cast<size_t>(y) * nw;
                if (sx > 0) {
                    std::memmove(dr, sr, static_cast<size_t>(sx) * sizeof(PIXEL_RGBA));
                    std::memmove(dxr, sxr, static_cast<size_t>(sx) * sizeof(int));
                }
                if (sx < nw) {
                    std::memmove(dr + sx, sr + sx + 1, static_cast<size_t>(nw - sx) * sizeof(PIXEL_RGBA));
                    std::memmove(dxr + sx, sxr + sx + 1, static_cast<size_t>(nw - sx) * sizeof(int));
                }
            }
            cw = nw;
        }

        int target_w = w + k;
        std::vector<PIXEL_RGBA> grown(static_cast<size_t>(target_w) * h);
        for (int y = 0; y < h; ++y) {
            auto& ixs = insert_xs[static_cast<size_t>(y)];
            std::sort(ixs.begin(), ixs.end());
            const PIXEL_RGBA* sr = img.data() + static_cast<size_t>(y) * w;
            PIXEL_RGBA* dr = grown.data() + static_cast<size_t>(y) * target_w;
            size_t ip = 0;
            int out_x = 0;
            for (int x = 0; x < w; ++x) {
                dr[out_x++] = sr[x];
                while (ip < ixs.size() && ixs[ip] == x) {
                    const PIXEL_RGBA& a = sr[x];
                    const PIXEL_RGBA& b = sr[std::min(w - 1, x + 1)];
                    dr[out_x++] = {
                        static_cast<uint8_t>((int(a.r) + int(b.r)) >> 1),
                        static_cast<uint8_t>((int(a.g) + int(b.g)) >> 1),
                        static_cast<uint8_t>((int(a.b) + int(b.b)) >> 1),
                        static_cast<uint8_t>((int(a.a) + int(b.a)) >> 1)
                    };
                    ++ip;
                }
            }
        }
        img.swap(grown);
        w = target_w;
        count -= k;
        batch = std::max(1, w / 2);
    }
}

static void transpose_rgba(const std::vector<PIXEL_RGBA>& src, int w, int h, std::vector<PIXEL_RGBA>& dst) {
    dst.resize(static_cast<size_t>(w) * h);
    for (int y = 0; y < h; ++y) {
        const PIXEL_RGBA* row = src.data() + static_cast<size_t>(y) * w;
        for (int x = 0; x < w; ++x) {
            dst[static_cast<size_t>(x) * h + y] = row[x];
        }
    }
}

static void run_fft2d_export(SCRIPT_MODULE_PARAM* p, bool inverse) {
    auto re_in = param_array_doubles(p, 0, 16777216);
    auto im_in = param_array_doubles(p, 1, 16777216);
    int w = param_int(p, 2, 0);
    int h = param_int(p, 3, 0);
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096) {
        p->set_error("aul2box_core: fft2d invalid dimensions (must be 1..4096)");
        return;
    }
    const size_t N = static_cast<size_t>(w) * static_cast<size_t>(h);
    if (re_in.size() < N) {
        p->set_error("aul2box_core: fft2d real input shorter than w*h");
        return;
    }

    std::vector<float> re(N), im(N, 0.0f);
    for (size_t i = 0; i < N; ++i) {
        re[i] = static_cast<float>(safe_clamp(re_in[i], -3.4e38, 3.4e38, 0.0));
        if (i < im_in.size()) im[i] = static_cast<float>(safe_clamp(im_in[i], -3.4e38, 3.4e38, 0.0));
    }
    fft2d_arbitrary_inplace(re.data(), im.data(), w, h, inverse);

    std::vector<double> re_out(N), im_out(N);
    for (size_t i = 0; i < N; ++i) {
        re_out[i] = static_cast<double>(re[i]);
        im_out[i] = static_cast<double>(im[i]);
    }
    p->push_result_array_double(re_out.data(), static_cast<int>(N));
    p->push_result_array_double(im_out.data(), static_cast<int>(N));
}

} // anonymous namespace

// Exported SCRIPT_MODULE_FUNCTION Entry Points (Group N: 10 Exports)

void mod_fft2d_forward(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    run_fft2d_export(p, false);
    AU2_ABI_END(p)
}

void mod_fft2d_inverse(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    run_fft2d_export(p, true);
    AU2_ABI_END(p)
}

void mod_phase_corr_2d(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    const auto* pa_ptr = static_cast<const PIXEL_RGBA*>(p->get_param_data(0));
    const auto* pb_ptr = static_cast<const PIXEL_RGBA*>(p->get_param_data(1));
    int w = param_int(p, 2, 0);
    int h = param_int(p, 3, 0);
    if (w < 4 || h < 4 || w > 4096 || h > 4096) {
        p->set_error("aul2box_core: phase_corr_2d requires 4..4096 dims");
        return;
    }
    const size_t N = static_cast<size_t>(w) * static_cast<size_t>(h);
    std::vector<float> ar(N, 0.0f), ai(N, 0.0f), br(N, 0.0f), bi(N, 0.0f);
    std::vector<float> raw_a(N), raw_b(N);

    if (pa_ptr && pb_ptr) {
        for (size_t i = 0; i < N; ++i) {
            raw_a[i] = rgba_luma01(pa_ptr[i]);
            raw_b[i] = rgba_luma01(pb_ptr[i]);
            ar[i] = raw_a[i];
            br[i] = raw_b[i];
        }
    } else {
        auto arr_a = param_array_doubles(p, 0, 16777216);
        auto arr_b = param_array_doubles(p, 1, 16777216);
        if (arr_a.size() < N || arr_b.size() < N) {
            p->set_error("aul2box_core: phase_corr_2d invalid image buffers");
            return;
        }
        double max_abs_a = 0.0, max_abs_b = 0.0;
        for (size_t i = 0; i < N; ++i) {
            max_abs_a = std::max(max_abs_a, std::fabs(arr_a[i]));
            max_abs_b = std::max(max_abs_b, std::fabs(arr_b[i]));
        }
        double inv_a = (max_abs_a > 1e-30 && std::isfinite(max_abs_a)) ? (1.0 / max_abs_a) : 1.0;
        double inv_b = (max_abs_b > 1e-30 && std::isfinite(max_abs_b)) ? (1.0 / max_abs_b) : 1.0;
        for (size_t i = 0; i < N; ++i) {
            raw_a[i] = static_cast<float>(safe_clamp(arr_a[i] * inv_a, -1e6, 1e6, 0.0));
            raw_b[i] = static_cast<float>(safe_clamp(arr_b[i] * inv_b, -1e6, 1e6, 0.0));
            ar[i] = raw_a[i];
            br[i] = raw_b[i];
        }
    }

    // Separable 2D Hann window (O(1/k^3) spectral sidelobe decay suppresses border wraparound)
    std::vector<float> wx(static_cast<size_t>(w)), wy(static_cast<size_t>(h));
    for (int x = 0; x < w; ++x) wx[static_cast<size_t>(x)] = static_cast<float>(0.5 * (1.0 - std::cos(TAU_D * x / std::max(1, w - 1))));
    for (int y = 0; y < h; ++y) wy[static_cast<size_t>(y)] = static_cast<float>(0.5 * (1.0 - std::cos(TAU_D * y / std::max(1, h - 1))));

    // Subtract Hann-weighted mean so DC component after windowing is identically 0
    double wsum = 0.0, mean_a = 0.0, mean_b = 0.0;
    for (int y = 0; y < h; ++y) {
        double wvy = wy[static_cast<size_t>(y)];
        size_t row = static_cast<size_t>(y) * w;
        for (int x = 0; x < w; ++x) {
            double ww = wvy * wx[static_cast<size_t>(x)];
            wsum += ww;
            mean_a += ww * ar[row + x];
            mean_b += ww * br[row + x];
        }
    }
    const float ma = (wsum > 1e-12) ? static_cast<float>(mean_a / wsum) : 0.0f;
    const float mb = (wsum > 1e-12) ? static_cast<float>(mean_b / wsum) : 0.0f;
    for (int y = 0; y < h; ++y) {
        float wvy = wy[static_cast<size_t>(y)];
        size_t row = static_cast<size_t>(y) * w;
        for (int x = 0; x < w; ++x) {
            float ww = wvy * wx[static_cast<size_t>(x)];
            ar[row + x] = (ar[row + x] - ma) * ww;
            br[row + x] = (br[row + x] - mb) * ww;
        }
    }

    fft2d_arbitrary_inplace(ar.data(), ai.data(), w, h, false);
    fft2d_arbitrary_inplace(br.data(), bi.data(), w, h, false);

    // Normalized Cross-Power Spectrum (Regularized Phase Correlation):
    // R = conj(Fa) * Fb / (|conj(Fa) * Fb| + eps)
    // Adaptive noise-floor eps prevents amplifying 8-bit quantization noise while preserving
    // true phase whitening so non-periodic features break periodic sine-wave aliasing!
    std::vector<double> rr_d(N), ri_d(N);
    double max_mag = 0.0;
    double sum_mag2 = 0.0;
    for (size_t i = 0; i < N; ++i) {
        double rr = static_cast<double>(ar[i]) * br[i] + static_cast<double>(ai[i]) * bi[i];
        double ii = static_cast<double>(ar[i]) * bi[i] - static_cast<double>(ai[i]) * br[i];
        if (!std::isfinite(rr) || !std::isfinite(ii)) { rr = 0.0; ii = 0.0; }
        rr_d[i] = rr;
        ri_d[i] = ii;
        double mag = std::hypot(rr, ii);
        if (std::isfinite(mag)) {
            sum_mag2 += mag * mag;
            if (mag > max_mag) max_mag = mag;
        }
    }
    const double rms_mag = std::isfinite(sum_mag2) ? std::sqrt(sum_mag2 / static_cast<double>(std::max<size_t>(1, N))) : max_mag;
    const double eps = std::max({1e-12, max_mag * 1e-5, rms_mag * 0.01});
    std::vector<float> rr_spec(N, 0.0f), ri_spec(N, 0.0f);
    double active_w = 0.0;
    for (size_t i = 0; i < N; ++i) {
        double mag = std::hypot(rr_d[i], ri_d[i]);
        double denom = mag + eps;
        if (std::isfinite(denom) && denom > 0.0) {
            rr_spec[i] = static_cast<float>(rr_d[i] / denom);
            ri_spec[i] = static_cast<float>(ri_d[i] / denom);
            if (i != 0) active_w += mag / denom;
        }
    }
    rr_spec[0] = 0.0f;
    ri_spec[0] = 0.0f;

    std::vector<float> cr = rr_spec;
    std::vector<float> ci = ri_spec;
    fft2d_arbitrary_inplace(cr.data(), ci.data(), w, h, true);

    // Collect top-4 well-separated correlation peaks (guards against periodic sidelobes)
    struct PeakCand { int x, y; float v; };
    std::vector<PeakCand> top_peaks;
    for (int y = 0; y < h; ++y) {
        size_t row = static_cast<size_t>(y) * w;
        for (int x = 0; x < w; ++x) {
            float v = cr[row + x];
            if (!std::isfinite(v)) continue;
            if (top_peaks.size() == 4 && v <= top_peaks.back().v) continue;
            // Verify 3x3 local maximum (periodic wrap)
            bool is_loc = true;
            for (int dy_ = -1; dy_ <= 1 && is_loc; ++dy_) {
                int ny = (y + dy_ + h) % h;
                for (int dx_ = -1; dx_ <= 1; ++dx_) {
                    if (dx_ == 0 && dy_ == 0) continue;
                    int nx = (x + dx_ + w) % w;
                    if (cr[static_cast<size_t>(ny) * w + nx] > v) { is_loc = false; break; }
                }
            }
            if (!is_loc) continue;
            // Suppress candidates within 4px of an already stronger peak
            bool near_better = false;
            for (auto& tp : top_peaks) {
                int ddx = std::abs(tp.x - x); ddx = std::min(ddx, w - ddx);
                int ddy = std::abs(tp.y - y); ddy = std::min(ddy, h - ddy);
                if (ddx * ddx + ddy * ddy < 16) {
                    if (tp.v >= v) { near_better = true; break; }
                    tp = {x, y, v};
                    near_better = true;
                    break;
                }
            }
            if (!near_better) top_peaks.push_back({x, y, v});
            std::sort(top_peaks.begin(), top_peaks.end(), [](const PeakCand& a, const PeakCand& b) { return a.v > b.v; });
            if (top_peaks.size() > 4) top_peaks.resize(4);
        }
    }
    if (top_peaks.empty()) top_peaks.push_back({0, 0, safe_finite_f(cr[0], 0.0f)});

    auto at_wrap = [&](int x, int y) noexcept -> double {
        int xx = (x % w + w) % w;
        int yy = (y % h + h) % h;
        return static_cast<double>(cr[static_cast<size_t>(yy) * w + xx]);
    };

    // Parabolic sub-pixel interpolation around integer peak
    auto parabolic_1d = [](double vm, double v0, double vp) noexcept -> double {
        double den = vm - 2.0 * v0 + vp;
        if (std::fabs(den) > 1e-12) return std::clamp(0.5 * (vm - vp) / den, -0.5, 0.5);
        return 0.0;
    };

    // Zero-bias interior-overlap bicubic Gauss-Newton refiner & MSE evaluator
    auto sample_bicubic_val_grad = [&](const std::vector<float>& img, double fx, double fy,
                                       double& val, double& gx, double& gy) noexcept {
        int ix = static_cast<int>(std::floor(fx));
        int iy = static_cast<int>(std::floor(fy));
        double tx = fx - ix;
        double ty = fy - iy;
        auto cr_w = [](double t, double w4[4], double dw4[4]) noexcept {
            double t2 = t * t, t3 = t2 * t;
            w4[0]  = -0.5 * t + t2 - 0.5 * t3;
            w4[1]  =  1.0 - 2.5 * t2 + 1.5 * t3;
            w4[2]  =  0.5 * t + 2.0 * t2 - 1.5 * t3;
            w4[3]  = -0.5 * t2 + 0.5 * t3;
            dw4[0] = -0.5 + 2.0 * t - 1.5 * t2;
            dw4[1] = -5.0 * t + 4.5 * t2;
            dw4[2] =  0.5 + 4.0 * t - 4.5 * t2;
            dw4[3] = -t + 1.5 * t2;
        };
        double wx4[4], dwx4[4], wy4[4], dwy4[4];
        cr_w(tx, wx4, dwx4);
        cr_w(ty, wy4, dwy4);
        val = 0.0; gx = 0.0; gy = 0.0;
        for (int j = -1; j <= 2; ++j) {
            int sy = std::clamp(iy + j, 0, h - 1);
            const float* row = img.data() + static_cast<size_t>(sy) * w;
            double wyj = wy4[j + 1], dwyj = dwy4[j + 1];
            for (int i = -1; i <= 2; ++i) {
                int sx = std::clamp(ix + i, 0, w - 1);
                double p_val = static_cast<double>(row[sx]);
                val += p_val * wx4[i + 1] * wyj;
                gx  += p_val * dwx4[i + 1] * wyj;
                gy  += p_val * wx4[i + 1] * dwyj;
            }
        }
    };

    const int stride = (w * h > 262144) ? 2 : 1;
    auto eval_mse = [&](double sdx, double sdy) noexcept -> double {
        int x_lo = std::max(3, static_cast<int>(std::ceil(3.0 - sdx)));
        int x_hi = std::min(w - 4, static_cast<int>(std::floor(static_cast<double>(w - 4) - sdx)));
        int y_lo = std::max(3, static_cast<int>(std::ceil(3.0 - sdy)));
        int y_hi = std::min(h - 4, static_cast<int>(std::floor(static_cast<double>(h - 4) - sdy)));
        if (x_hi - x_lo < 4 || y_hi - y_lo < 4) return 1e30;
        double sum_r = 0.0, sum_r2 = 0.0;
        int cnt = 0;
        for (int y = y_lo; y <= y_hi; y += stride) {
            const float* arow = raw_a.data() + static_cast<size_t>(y) * w;
            for (int x = x_lo; x <= x_hi; x += stride) {
                double bv = 0, gx = 0, gy = 0;
                sample_bicubic_val_grad(raw_b, static_cast<double>(x) + sdx, static_cast<double>(y) + sdy, bv, gx, gy);
                double r = bv - static_cast<double>(arow[x]);
                sum_r += r;
                sum_r2 += r * r;
                ++cnt;
            }
        }
        if (cnt < 16) return 1e30;
        double m = sum_r / cnt;
        return (sum_r2 / cnt) - m * m;
    };

    auto refine_candidate = [&](double init_dx, double init_dy, double& out_dx, double& out_dy) noexcept -> double {
        double cur_dx = init_dx, cur_dy = init_dy;
        for (int it = 0; it < 10; ++it) {
            int x_lo = std::max(3, static_cast<int>(std::ceil(3.0 - cur_dx)));
            int x_hi = std::min(w - 4, static_cast<int>(std::floor(static_cast<double>(w - 4) - cur_dx)));
            int y_lo = std::max(3, static_cast<int>(std::ceil(3.0 - cur_dy)));
            int y_hi = std::min(h - 4, static_cast<int>(std::floor(static_cast<double>(h - 4) - cur_dy)));
            if (x_hi - x_lo < 4 || y_hi - y_lo < 4) break;
            double H00 = 0, H01 = 0, H02 = 0, H11 = 0, H12 = 0, H22 = 0;
            double b0 = 0, b1 = 0, b2 = 0;
            for (int y = y_lo; y <= y_hi; y += stride) {
                const float* arow = raw_a.data() + static_cast<size_t>(y) * w;
                for (int x = x_lo; x <= x_hi; x += stride) {
                    double bv = 0, gx = 0, gy = 0;
                    sample_bicubic_val_grad(raw_b, static_cast<double>(x) + cur_dx, static_cast<double>(y) + cur_dy, bv, gx, gy);
                    double r = bv - static_cast<double>(arow[x]);
                    H00 += gx * gx; H01 += gx * gy; H02 += gx;
                    H11 += gy * gy; H12 += gy;      H22 += 1.0;
                    b0  -= gx * r;  b1  -= gy * r;  b2  -= r;
                }
            }
            double M[9] = { H00, H01, H02,  H01, H11, H12,  H02, H12, H22 };
            double rhs[3] = { b0, b1, b2 };
            double sol[3] = {};
            if (!solve_linear_system(3, M, rhs, sol)) break;
            if (!std::isfinite(sol[0]) || !std::isfinite(sol[1])) break;
            double step_len = std::hypot(sol[0], sol[1]);
            if (step_len > 1.0) { sol[0] /= step_len; sol[1] /= step_len; }
            double cand_dx = cur_dx + sol[0];
            double cand_dy = cur_dy + sol[1];
            if (std::hypot(cand_dx - init_dx, cand_dy - init_dy) > 2.0) break;
            cur_dx = cand_dx;
            cur_dy = cand_dy;
            if (step_len < 1e-5) break;
        }
        double mse_init = eval_mse(init_dx, init_dy);
        double mse_ref  = eval_mse(cur_dx, cur_dy);
        if (mse_ref < mse_init) {
            out_dx = cur_dx;
            out_dy = cur_dy;
            return mse_ref;
        }
        out_dx = init_dx;
        out_dy = init_dy;
        return mse_init;
    };

    double dx = 0.0, dy = 0.0, best_mse = 1e300;
    float best_peak_v = top_peaks[0].v;
    for (const auto& pk : top_peaks) {
        if (pk.v < top_peaks[0].v * 0.35f) break;
        double pdx = (pk.x > w / 2) ? static_cast<double>(pk.x - w) : static_cast<double>(pk.x);
        double pdy = (pk.y > h / 2) ? static_cast<double>(pk.y - h) : static_cast<double>(pk.y);
        pdx += parabolic_1d(at_wrap(pk.x - 1, pk.y), at_wrap(pk.x, pk.y), at_wrap(pk.x + 1, pk.y));
        pdy += parabolic_1d(at_wrap(pk.x, pk.y - 1), at_wrap(pk.x, pk.y), at_wrap(pk.x, pk.y + 1));
        double rdx = pdx, rdy = pdy;
        double mse = refine_candidate(pdx, pdy, rdx, rdy);
        if (mse < best_mse) {
            best_mse = mse;
            dx = rdx;
            dy = rdy;
            best_peak_v = pk.v;
        }
    }

    double norm_peak = (active_w > 1.0) ? (static_cast<double>(best_peak_v) * static_cast<double>(N) / active_w)
                                        : static_cast<double>(best_peak_v);

    LPCSTR keys[3] = { "dx", "dy", "peak" };
    double vals[3] = { safe_finite(dx, 0.0), safe_finite(dy, 0.0), safe_clamp(norm_peak, 0.0, 1.0, 0.0) };
    p->push_result_table_double(keys, vals, 3);
    AU2_ABI_END(p)
}

void mod_guided_filter_2d(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* src = static_cast<PIXEL_RGBA*>(p->get_param_data(0));
    const auto* guide = static_cast<const PIXEL_RGBA*>(p->get_param_data(1));
    int w = param_int(p, 2, 0);
    int h = param_int(p, 3, 0);
    int radius = std::clamp(param_int(p, 4, 4), 1, 256);
    float eps = static_cast<float>(safe_clamp(param_dbl(p, 5, 0.01), 1e-8, 10.0, 0.01));
    auto* dst_opt = (p->get_param_num() >= 7) ? static_cast<PIXEL_RGBA*>(p->get_param_data(6)) : nullptr;
    PIXEL_RGBA* dst = dst_opt ? dst_opt : src;

    if (!validate_image_ptr_dims(src, w, h)) {
        p->set_error("aul2box_core: invalid buffer for guided_filter_2d");
        return;
    }
    if (!guide) guide = src;

    const size_t N = static_cast<size_t>(w) * static_cast<size_t>(h);
    std::vector<float> Ir(N), Ig(N), Ib(N);
    std::vector<float> mIr(N), mIg(N), mIb(N);
    std::vector<float> tmp(N), scratch(N);

    bool alpha_varies = false;
    uint8_t a0 = src[0].a;
    for (size_t i = 0; i < N; ++i) {
        Ir[i] = guide[i].r * (1.0f / 255.0f);
        Ig[i] = guide[i].g * (1.0f / 255.0f);
        Ib[i] = guide[i].b * (1.0f / 255.0f);
        if (src[i].a != a0) alpha_varies = true;
    }

    box_mean_2d(Ir.data(), mIr.data(), tmp.data(), w, h, radius);
    box_mean_2d(Ig.data(), mIg.data(), tmp.data(), w, h, radius);
    box_mean_2d(Ib.data(), mIb.data(), tmp.data(), w, h, radius);

    // 6 symmetric 3x3 covariance planes of guide I
    std::vector<float> vrr(N), vrg(N), vrb(N), vgg(N), vgb(N), vbb(N);
    auto build_cov = [&](const std::vector<float>& A, const std::vector<float>& B,
                         const std::vector<float>& mA, const std::vector<float>& mB,
                         std::vector<float>& out, float diag_eps) {
        for (size_t i = 0; i < N; ++i) scratch[i] = A[i] * B[i];
        box_mean_2d(scratch.data(), out.data(), tmp.data(), w, h, radius);
        if (diag_eps > 0.0f) {
            for (size_t i = 0; i < N; ++i) out[i] = std::max(0.0f, out[i] - mA[i] * mB[i]) + diag_eps;
        } else {
            for (size_t i = 0; i < N; ++i) out[i] = out[i] - mA[i] * mB[i];
        }
    };
    build_cov(Ir, Ir, mIr, mIr, vrr, eps);
    build_cov(Ir, Ig, mIr, mIg, vrg, 0.0f);
    build_cov(Ir, Ib, mIr, mIb, vrb, 0.0f);
    build_cov(Ig, Ig, mIg, mIg, vgg, eps);
    build_cov(Ig, Ib, mIg, mIb, vgb, 0.0f);
    build_cov(Ib, Ib, mIb, mIb, vbb, eps);

    // Precompute inverse of symmetric 3x3 (Sigma + eps*I) per pixel
    const double eps_d = static_cast<double>(eps);
    const double min_det = std::max(1e-30, 0.25 * eps_d * eps_d * eps_d);
    std::vector<float> i00(N), i01(N), i02(N), i11(N), i12(N), i22(N);
    g_pool.parallel_for(static_cast<int>(N), 4096, [&](int s, int e) {
        for (int idx = s; idx < e; ++idx) {
            size_t i = static_cast<size_t>(idx);
            double a = vrr[i], b = vrg[i], c = vrb[i];
            double d = vgg[i], ee = vgb[i], f = vbb[i];
            double c00 = d * f - ee * ee;
            double c01 = c * ee - b * f;
            double c02 = b * ee - c * d;
            double c11 = a * f - c * c;
            double c12 = b * c - a * ee;
            double c22 = a * d - b * b;
            double det = a * c00 + b * c01 + c * c02;
            if (det > min_det && c00 >= 0.0 && c11 >= 0.0 && c22 >= 0.0) {
                double inv = 1.0 / det;
                i00[i] = static_cast<float>(c00 * inv);
                i01[i] = static_cast<float>(c01 * inv);
                i02[i] = static_cast<float>(c02 * inv);
                i11[i] = static_cast<float>(c11 * inv);
                i12[i] = static_cast<float>(c12 * inv);
                i22[i] = static_cast<float>(c22 * inv);
            } else {
                i00[i] = static_cast<float>(1.0 / std::max(a, eps_d));
                i01[i] = 0.0f;
                i02[i] = 0.0f;
                i11[i] = static_cast<float>(1.0 / std::max(d, eps_d));
                i12[i] = 0.0f;
                i22[i] = static_cast<float>(1.0 / std::max(f, eps_d));
            }
        }
    });

    const int nch = alpha_varies ? 4 : 3;
    std::vector<float> Pc(N), mPc(N), covr(N), covg(N), covb(N);
    std::vector<float> ar(N), ag(N), ab(N), bb(N);
    std::vector<float> mar(N), mag(N), mab(N), mbb(N);
    std::vector<PIXEL_RGBA> out_buf(N);
    if (!alpha_varies) {
        for (size_t i = 0; i < N; ++i) out_buf[i].a = src[i].a;
    }

    for (int ch = 0; ch < nch; ++ch) {
        for (size_t i = 0; i < N; ++i) {
            Pc[i] = reinterpret_cast<const uint8_t*>(&src[i])[ch] * (1.0f / 255.0f);
        }
        box_mean_2d(Pc.data(), mPc.data(), tmp.data(), w, h, radius);
        build_cov(Ir, Pc, mIr, mPc, covr, 0.0f);
        build_cov(Ig, Pc, mIg, mPc, covg, 0.0f);
        build_cov(Ib, Pc, mIb, mPc, covb, 0.0f);

        g_pool.parallel_for(static_cast<int>(N), 4096, [&](int s, int e) {
            for (int idx = s; idx < e; ++idx) {
                size_t i = static_cast<size_t>(idx);
                float cr = covr[i], cg = covg[i], cb = covb[i];
                float a_r = i00[i] * cr + i01[i] * cg + i02[i] * cb;
                float a_g = i01[i] * cr + i11[i] * cg + i12[i] * cb;
                float a_b = i02[i] * cr + i12[i] * cg + i22[i] * cb;
                ar[i] = a_r;
                ag[i] = a_g;
                ab[i] = a_b;
                bb[i] = mPc[i] - (a_r * mIr[i] + a_g * mIg[i] + a_b * mIb[i]);
            }
        });

        box_mean_2d(ar.data(), mar.data(), tmp.data(), w, h, radius);
        box_mean_2d(ag.data(), mag.data(), tmp.data(), w, h, radius);
        box_mean_2d(ab.data(), mab.data(), tmp.data(), w, h, radius);
        box_mean_2d(bb.data(), mbb.data(), tmp.data(), w, h, radius);

        for (size_t i = 0; i < N; ++i) {
            float q = mar[i] * Ir[i] + mag[i] * Ig[i] + mab[i] * Ib[i] + mbb[i];
            reinterpret_cast<uint8_t*>(&out_buf[i])[ch] = float_to_u8(q);
        }
    }

    std::memcpy(dst, out_buf.data(), N * sizeof(PIXEL_RGBA));
    p->push_result_boolean(true);
    AU2_ABI_END(p)
}

void mod_canny_edges_2d(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* pix = static_cast<PIXEL_RGBA*>(p->get_param_data(0));
    int w = param_int(p, 1, 0);
    int h = param_int(p, 2, 0);
    double lo_th = safe_clamp(param_dbl(p, 3, 0.08), 0.0, 255.0, 0.08);
    double hi_th = safe_clamp(param_dbl(p, 4, 0.20), 0.0, 255.0, 0.20);
    auto* dst_opt = (p->get_param_num() >= 6) ? static_cast<PIXEL_RGBA*>(p->get_param_data(5)) : nullptr;
    PIXEL_RGBA* dst = dst_opt ? dst_opt : pix;

    if (!validate_image_ptr_dims(pix, w, h)) {
        p->set_error("aul2box_core: invalid buffer for canny_edges_2d");
        return;
    }
    if (p->get_param_num() < 9 && (lo_th > 1.0 || hi_th > 1.0)) { lo_th /= 255.0; hi_th /= 255.0; }
    if (lo_th > hi_th) std::swap(lo_th, hi_th);

    const size_t N = static_cast<size_t>(w) * static_cast<size_t>(h);
    const int passes = std::clamp(param_int(p, 6, 1), 1, 3);
    const bool rgb = param_bool(p, 7, false);
    const bool preserve_alpha = param_bool(p, 8, false);
    std::vector<float> gray(N), smooth(N), gx(N), gy(N), mag(N, 0.f);
    // Keep the strongest channel's gradient direction as well as its magnitude.
    auto channel = [&](int c) {
        for (size_t i = 0; i < N; ++i) {
            const auto& v = pix[i];
            gray[i] = !rgb ? rgba_luma01(v) : (c == 0 ? v.r : (c == 1 ? v.g : v.b)) / 255.0f;
        }
        for (int pass = 1; pass < passes; ++pass) {
            gauss5_blur(gray.data(), smooth.data(), w, h);
            gray.swap(smooth);
        }
        gauss5_blur(gray.data(), smooth.data(), w, h);
        if (c == 0) {
            scharr_grad(smooth.data(), gx.data(), gy.data(), w, h);
            for (size_t i = 0; i < N; ++i) mag[i] = std::hypot(gx[i], gy[i]);
        } else {
            std::vector<float> other_y(N);
            scharr_grad(smooth.data(), gray.data(), other_y.data(), w, h);
            for (size_t i = 0; i < N; ++i) {
                const float m = std::hypot(gray[i], other_y[i]);
                if (m > mag[i]) {mag[i] = m; gx[i] = gray[i]; gy[i] = other_y[i];}
            }
        }

    };
    channel(0);
    if (rgb) { channel(1); channel(2); }

    // Sub-pixel interpolated Non-Maximum Suppression along exact gradient direction
    auto sample_mag = [&](float fx, float fy) noexcept -> float {
        int x0 = std::clamp(static_cast<int>(std::floor(fx)), 0, w - 1);
        int y0 = std::clamp(static_cast<int>(std::floor(fy)), 0, h - 1);
        int x1 = std::min(w - 1, x0 + 1);
        int y1 = std::min(h - 1, y0 + 1);
        float tx = std::clamp(fx - x0, 0.0f, 1.0f);
        float ty = std::clamp(fy - y0, 0.0f, 1.0f);
        float v00 = mag[static_cast<size_t>(y0) * w + x0];
        float v10 = mag[static_cast<size_t>(y0) * w + x1];
        float v01 = mag[static_cast<size_t>(y1) * w + x0];
        float v11 = mag[static_cast<size_t>(y1) * w + x1];
        return (v00 * (1.0f - tx) + v10 * tx) * (1.0f - ty) + (v01 * (1.0f - tx) + v11 * tx) * ty;
    };

    std::vector<uint8_t> state(N, 0); // 0=none, 1=weak, 2=strong
    std::vector<int> queue;
    queue.reserve(N / 8 + 64);

    const float fl = static_cast<float>(lo_th);
    const float fh = static_cast<float>(hi_th);

    for (int y = 1; y < h - 1; ++y) {
        size_t row = static_cast<size_t>(y) * w;
        for (int x = 1; x < w - 1; ++x) {
            float m = mag[row + x];
            if (m < fl || m <= 1e-7f) continue;
            float inv = 1.0f / m;
            float dx = gx[row + x] * inv;
            float dy = gy[row + x] * inv;
            float mp = sample_mag(static_cast<float>(x) + dx, static_cast<float>(y) + dy);
            float mm = sample_mag(static_cast<float>(x) - dx, static_cast<float>(y) - dy);
            if (m >= mp && m >= mm) {
                if (m >= fh) {
                    state[row + x] = 2;
                    queue.push_back(y * w + x);
                } else {
                    state[row + x] = 1;
                }
            }
        }
    }

    // BFS 8-connected hysteresis from strong edges
    size_t qh = 0;
    while (qh < queue.size()) {
        int cur = queue[qh++];
        int cx = cur % w, cy = cur / w;
        for (int dy = -1; dy <= 1; ++dy) {
            int ny = cy + dy;
            if (ny < 0 || ny >= h) continue;
            for (int dx = -1; dx <= 1; ++dx) {
                if (dx == 0 && dy == 0) continue;
                int nx = cx + dx;
                if (nx < 0 || nx >= w) continue;
                int ni = ny * w + nx;
                if (state[static_cast<size_t>(ni)] == 1) {
                    state[static_cast<size_t>(ni)] = 2;
                    queue.push_back(ni);
                }
            }
        }
    }

    int edge_count = 0;
    for (size_t i = 0; i < N; ++i) {
        const uint8_t alpha = preserve_alpha ? pix[i].a : static_cast<uint8_t>(255);
        if (state[i] == 2) {
            dst[i] = {255, 255, 255, alpha};
            ++edge_count;
        } else {
            dst[i] = {0, 0, 0, alpha};
        }
    }
    p->push_result_int(edge_count);
    AU2_ABI_END(p)
}

void mod_detect_features_2d(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    const auto* pix = static_cast<const PIXEL_RGBA*>(p->get_param_data(0));
    int w = param_int(p, 1, 0);
    int h = param_int(p, 2, 0);
    int max_pts = std::clamp(param_int(p, 3, 200), 1, 10000);
    double thresh = safe_clamp(param_dbl(p, 4, 0.01), 1e-6, 1.0, 0.01);
    double min_dist = safe_clamp(param_dbl(p, 5, 3.0), 1.0, 256.0, 3.0);

    if (!validate_image_ptr_dims(pix, w, h)) {
        p->set_error("aul2box_core: invalid buffer for detect_features_2d");
        return;
    }

    const size_t N = static_cast<size_t>(w) * static_cast<size_t>(h);
    std::vector<float> gray(N), gx(N), gy(N);
    for (size_t i = 0; i < N; ++i) gray[i] = rgba_luma01(pix[i]);
    scharr_grad(gray.data(), gx.data(), gy.data(), w, h);

    std::vector<float> ixx(N), ixy(N), iyy(N), sxx(N), sxy(N), syy(N);
    for (size_t i = 0; i < N; ++i) {
        ixx[i] = gx[i] * gx[i];
        ixy[i] = gx[i] * gy[i];
        iyy[i] = gy[i] * gy[i];
    }
    gauss5_blur(ixx.data(), sxx.data(), w, h);
    gauss5_blur(ixy.data(), sxy.data(), w, h);
    gauss5_blur(iyy.data(), syy.data(), w, h);

    // Shi-Tomasi minimum eigenvalue response
    std::vector<float> resp(N, 0.0f);
    float max_r = 0.0f;
    for (size_t i = 0; i < N; ++i) {
        float a = sxx[i], b = sxy[i], c = syy[i];
        float diff = a - c;
        float disc = std::sqrt(std::max(0.0f, diff * diff + 4.0f * b * b));
        float lam_min = 0.5f * ((a + c) - disc);
        if (lam_min > 0.0f) {
            resp[i] = lam_min;
            if (lam_min > max_r) max_r = lam_min;
        }
    }

    auto out = std::make_unique<FeatureListData>();
    if (max_r > 1e-10f && w >= 3 && h >= 3) {
        const float cut = static_cast<float>(thresh) * max_r;
        struct Cand { int x, y; float s; };
        std::vector<Cand> cands;
        for (int y = 1; y < h - 1; ++y) {
            size_t r = static_cast<size_t>(y) * w;
            for (int x = 1; x < w - 1; ++x) {
                float v = resp[r + x];
                if (v < cut) continue;
                bool is_max = true;
                for (int dy = -1; dy <= 1 && is_max; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (dx == 0 && dy == 0) continue;
                        if (resp[static_cast<size_t>(y + dy) * w + (x + dx)] > v) { is_max = false; break; }
                    }
                }
                if (is_max) cands.push_back({x, y, v});
            }
        }

        std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.s > b.s; });
        const double md2 = min_dist * min_dist;
        for (const auto& c : cands) {
            if (static_cast<int>(out->pts.size()) >= max_pts) break;
            // Sub-pixel 3-point parabolic refinement
            double rx = static_cast<double>(c.x), ry = static_cast<double>(c.y);
            double xm = resp[static_cast<size_t>(c.y) * w + (c.x - 1)];
            double x0 = resp[static_cast<size_t>(c.y) * w + c.x];
            double xp = resp[static_cast<size_t>(c.y) * w + (c.x + 1)];
            double dx_den = xm - 2.0 * x0 + xp;
            if (std::fabs(dx_den) > 1e-12) rx += std::clamp(0.5 * (xm - xp) / dx_den, -0.5, 0.5);
            double ym = resp[static_cast<size_t>(c.y - 1) * w + c.x];
            double yp = resp[static_cast<size_t>(c.y + 1) * w + c.x];
            double dy_den = ym - 2.0 * x0 + yp;
            if (std::fabs(dy_den) > 1e-12) ry += std::clamp(0.5 * (ym - yp) / dy_den, -0.5, 0.5);

            bool too_close = false;
            for (const auto& kept : out->pts) {
                double ddx = kept.x - rx, ddy = kept.y - ry;
                if (ddx * ddx + ddy * ddy < md2) { too_close = true; break; }
            }
            if (too_close) continue;
            out->pts.push_back({rx, ry, static_cast<double>(c.s)});
            out->flat_xys.push_back(rx);
            out->flat_xys.push_back(ry);
            out->flat_xys.push_back(static_cast<double>(c.s));
            out->flat_xy.push_back(rx);
            out->flat_xy.push_back(ry);
        }
    }

    if (host_has_meta_table(p)) {
        p->push_result_meta_table(g_feat_list_meta, out.release());
    } else {
        p->push_result_array_double(out->flat_xys.empty() ? nullptr : out->flat_xys.data(), static_cast<int>(out->flat_xys.size()));
        p->push_result_int(static_cast<int>(out->pts.size()));
    }
    AU2_ABI_END(p)
}

void mod_ransac_homography_2d(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto src = param_array_doubles(p, 0, 200000);
    auto dst = param_array_doubles(p, 1, 200000);
    double reproj_th = safe_clamp(param_dbl(p, 2, 3.0), 1e-4, 1e4, 3.0);
    int max_iters = std::clamp(param_int(p, 3, 1000), 10, 50000);
    bool affine_only = param_bool(p, 4, false);

    const int n = static_cast<int>(std::min(src.size(), dst.size()) / 2);
    const int min_pts = affine_only ? 3 : 4;
    auto res = std::make_unique<HomographyResData>();
    res->inlier_mask.assign(static_cast<size_t>(std::max(0, n)), 0);

    if (n >= min_pts) {
        const double th2 = reproj_th * reproj_th;
        uint64_t rng = fnv1a_64(src.data(), std::min<size_t>(src.size(), 64) * sizeof(double));
        rng = splitmix64(rng ^ static_cast<uint64_t>(n) ^ (affine_only ? 0xABCDEFULL : 0x123456ULL));

        int best_inliers = 0;
        double best_err_sum = 1e300;
        double best_H[9] = {1,0,0, 0,1,0, 0,0,1};
        std::vector<int> best_mask(static_cast<size_t>(n), 0);
        std::vector<int> sample(static_cast<size_t>(min_pts));
        int adaptive_max = max_iters;

        auto non_collinear = [&](const std::vector<int>& s) noexcept -> bool {
            for (size_t i = 0; i < s.size(); ++i)
                for (size_t j = i + 1; j < s.size(); ++j)
                    for (size_t k = j + 1; k < s.size(); ++k) {
                        int a = s[i], b = s[j], c = s[k];
                        double o1 = shewchuk_orient2d(src[2*a], src[2*a+1], src[2*b], src[2*b+1], src[2*c], src[2*c+1]);
                        double o2 = shewchuk_orient2d(dst[2*a], dst[2*a+1], dst[2*b], dst[2*b+1], dst[2*c], dst[2*c+1]);
                        if (std::fabs(o1) < 1e-6 || std::fabs(o2) < 1e-6) return false;
                    }
            return true;
        };

        for (int iter = 0; iter < adaptive_max; ++iter) {
            // Draw unique minimal sample
            for (int k = 0; k < min_pts; ++k) {
                int idx = 0;
                bool dup = true;
                for (int tries = 0; tries < 32 && dup; ++tries) {
                    idx = static_cast<int>(pcg32_next(rng) % static_cast<uint32_t>(n));
                    dup = false;
                    for (int j = 0; j < k; ++j) if (sample[static_cast<size_t>(j)] == idx) { dup = true; break; }
                }
                sample[static_cast<size_t>(k)] = idx;
            }
            if (!non_collinear(sample)) continue;

            double H[9];
            bool ok_fit = affine_only ? fit_affine_ls(src, dst, sample, H)
                                      : fit_homography_dlt(src, dst, sample, H);
            if (!ok_fit) continue;

            int inl = 0;
            double err_sum = 0.0;
            for (int i = 0; i < n; ++i) {
                double x = src[static_cast<size_t>(i) * 2], y = src[static_cast<size_t>(i) * 2 + 1];
                double u = dst[static_cast<size_t>(i) * 2], v = dst[static_cast<size_t>(i) * 2 + 1];
                double w_ = H[6] * x + H[7] * y + H[8];
                if (std::fabs(w_) <= 1e-9) continue;
                double px = (H[0] * x + H[1] * y + H[2]) / w_;
                double py = (H[3] * x + H[4] * y + H[5]) / w_;
                double e2 = (px - u) * (px - u) + (py - v) * (py - v);
                if (e2 <= th2) {
                    ++inl;
                    err_sum += e2;
                }
            }

            if (inl > best_inliers || (inl == best_inliers && err_sum < best_err_sum)) {
                best_inliers = inl;
                best_err_sum = err_sum;
                std::memcpy(best_H, H, sizeof(best_H));
                // Adaptive early stop (99.9% confidence)
                double ratio = static_cast<double>(best_inliers) / static_cast<double>(n);
                if (ratio > 0.05 && ratio < 0.9999) {
                    double p_all = std::pow(ratio, static_cast<double>(min_pts));
                    double needed = std::log(1.0 - 0.999) / std::log(std::max(1e-12, 1.0 - p_all));
                    if (std::isfinite(needed) && needed > 0.0) {
                        adaptive_max = std::min(adaptive_max, std::max(iter + 16, static_cast<int>(std::ceil(needed))));
                    }
                }
            }
        }

        if (best_inliers >= min_pts) {
            // Refit on ALL consensus inliers
            std::vector<int> inlier_idxs;
            inlier_idxs.reserve(static_cast<size_t>(best_inliers));
            for (int i = 0; i < n; ++i) {
                double x = src[static_cast<size_t>(i) * 2], y = src[static_cast<size_t>(i) * 2 + 1];
                double u = dst[static_cast<size_t>(i) * 2], v = dst[static_cast<size_t>(i) * 2 + 1];
                double w_ = best_H[6] * x + best_H[7] * y + best_H[8];
                if (std::fabs(w_) <= 1e-9) continue;
                double px = (best_H[0] * x + best_H[1] * y + best_H[2]) / w_;
                double py = (best_H[3] * x + best_H[4] * y + best_H[5]) / w_;
                if ((px - u) * (px - u) + (py - v) * (py - v) <= th2) {
                    inlier_idxs.push_back(i);
                }
            }
            double H_ref[9];
            bool ok_ref = affine_only ? fit_affine_ls(src, dst, inlier_idxs, H_ref)
                                      : fit_homography_dlt(src, dst, inlier_idxs, H_ref);
            if (ok_ref) {
                int ref_inl = 0;
                double ref_e2 = 0.0;
                for (int i = 0; i < n; ++i) {
                    double x = src[static_cast<size_t>(i) * 2], y = src[static_cast<size_t>(i) * 2 + 1];
                    double u = dst[static_cast<size_t>(i) * 2], v = dst[static_cast<size_t>(i) * 2 + 1];
                    double w_ = H_ref[6] * x + H_ref[7] * y + H_ref[8];
                    if (std::fabs(w_) <= 1e-9) continue;
                    double px = (H_ref[0] * x + H_ref[1] * y + H_ref[2]) / w_;
                    double py = (H_ref[3] * x + H_ref[4] * y + H_ref[5]) / w_;
                    double e2 = (px - u) * (px - u) + (py - v) * (py - v);
                    if (e2 <= th2) { ++ref_inl; ref_e2 += e2; }
                }
                if (ref_inl > best_inliers || (ref_inl == best_inliers && ref_e2 <= best_err_sum)) {
                    std::memcpy(best_H, H_ref, sizeof(best_H));
                }
            }

            // Recompute final inliers & RMSE
            int final_inl = 0;
            double final_e2 = 0.0;
            for (int i = 0; i < n; ++i) {
                double x = src[static_cast<size_t>(i) * 2], y = src[static_cast<size_t>(i) * 2 + 1];
                double u = dst[static_cast<size_t>(i) * 2], v = dst[static_cast<size_t>(i) * 2 + 1];
                double w_ = best_H[6] * x + best_H[7] * y + best_H[8];
                if (std::fabs(w_) > 1e-9) {
                    double px = (best_H[0] * x + best_H[1] * y + best_H[2]) / w_;
                    double py = (best_H[3] * x + best_H[4] * y + best_H[5]) / w_;
                    double e2 = (px - u) * (px - u) + (py - v) * (py - v);
                    if (e2 <= th2) {
                        best_mask[static_cast<size_t>(i)] = 1;
                        ++final_inl;
                        final_e2 += e2;
                    }
                }
            }
            std::memcpy(res->H, best_H, sizeof(best_H));
            res->inliers = final_inl;
            res->ok = (final_inl >= min_pts);
            res->rmse = (final_inl > 0) ? std::sqrt(final_e2 / static_cast<double>(final_inl)) : 0.0;
            res->inlier_mask = std::move(best_mask);
        }
    }

    if (host_has_meta_table(p)) {
        p->push_result_meta_table(g_homography_res_meta, res.release());
    } else {
        p->push_result_array_double(res->H, 9);
        p->push_result_int(res->inliers);
        p->push_result_boolean(res->ok);
    }
    AU2_ABI_END(p)
}

void mod_inpaint_2d(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* pix = static_cast<PIXEL_RGBA*>(p->get_param_data(0));
    const auto* mask = static_cast<const PIXEL_RGBA*>(p->get_param_data(1));
    int w = param_int(p, 2, 0);
    int h = param_int(p, 3, 0);
    int radius = std::clamp(param_int(p, 4, 5), 1, 32);

    if (!validate_image_ptr_dims(pix, w, h) || !mask) {
        p->set_error("aul2box_core: invalid buffers for inpaint_2d");
        return;
    }

    const size_t N = static_cast<size_t>(w) * static_cast<size_t>(h);
    // Determine mask pixels (supports white-on-black OR alpha-mask)
    bool any_lum = false;
    for (size_t i = 0; i < N; ++i) {
        if (mask[i].r > 0 || mask[i].g > 0 || mask[i].b > 0) { any_lum = true; break; }
    }

    constexpr uint8_t KNOWN = 0, BAND = 1, INSIDE = 2;
    std::vector<uint8_t> flag(N, KNOWN);
    std::vector<float> T(N, 0.0f);
    int inside_total = 0;

    for (size_t i = 0; i < N; ++i) {
        bool in_m = any_lum
            ? ((0.2126f * mask[i].r + 0.7152f * mask[i].g + 0.0722f * mask[i].b) * (mask[i].a / 255.0f) > 127.0f)
            : (mask[i].a > 127);
        if (in_m) {
            flag[i] = INSIDE;
            T[i] = 1e6f;
            ++inside_total;
        }
    }

    if (inside_total == 0) {
        p->push_result_boolean(true);
        p->push_result_int(0);
        return;
    }

    // Float working copy of RGBA for smooth Telea gradient propagation
    std::vector<float> fr(N), fg(N), fb(N), fa(N);
    for (size_t i = 0; i < N; ++i) {
        fr[i] = static_cast<float>(pix[i].r);
        fg[i] = static_cast<float>(pix[i].g);
        fb[i] = static_cast<float>(pix[i].b);
        fa[i] = static_cast<float>(pix[i].a);
    }

    struct HeapNode {
        float dist;
        int idx;
        bool operator>(const HeapNode& o) const noexcept { return dist > o.dist; }
    };
    std::priority_queue<HeapNode, std::vector<HeapNode>, std::greater<HeapNode>> pq;

    static constexpr int dx4[4] = {1, -1, 0, 0};
    static constexpr int dy4[4] = {0, 0, 1, -1};

    // Initialize BAND pixels (INSIDE pixels with at least one KNOWN 4-neighbor)
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            size_t idx = static_cast<size_t>(y) * w + x;
            if (flag[idx] != INSIDE) continue;
            bool adj_known = false;
            for (int d = 0; d < 4; ++d) {
                int nx = x + dx4[d], ny = y + dy4[d];
                if (nx >= 0 && nx < w && ny >= 0 && ny < h &&
                    flag[static_cast<size_t>(ny) * w + nx] == KNOWN) {
                    adj_known = true;
                    break;
                }
            }
            if (adj_known) {
                flag[idx] = BAND;
                T[idx] = 1.0f;
                pq.push({1.0f, static_cast<int>(idx)});
            }
        }
    }

    auto solve_eikonal_pair = [&](int x1, int y1, int x2, int y2) noexcept -> float {
        bool k1 = (x1 >= 0 && x1 < w && y1 >= 0 && y1 < h && flag[static_cast<size_t>(y1) * w + x1] == KNOWN);
        bool k2 = (x2 >= 0 && x2 < w && y2 >= 0 && y2 < h && flag[static_cast<size_t>(y2) * w + x2] == KNOWN);
        if (k1 && k2) {
            float t1 = T[static_cast<size_t>(y1) * w + x1];
            float t2 = T[static_cast<size_t>(y2) * w + x2];
            float diff = t1 - t2;
            if (std::fabs(diff) >= 1.0f) return std::min(t1, t2) + 1.0f;
            return 0.5f * (t1 + t2 + std::sqrt(std::max(0.0f, 2.0f - diff * diff)));
        }
        if (k1) return T[static_cast<size_t>(y1) * w + x1] + 1.0f;
        if (k2) return T[static_cast<size_t>(y2) * w + x2] + 1.0f;
        return 1e6f;
    };

    auto update_eikonal = [&](int x, int y) noexcept -> float {
        float t = 1e6f;
        t = std::min(t, solve_eikonal_pair(x - 1, y, x, y - 1));
        t = std::min(t, solve_eikonal_pair(x + 1, y, x, y - 1));
        t = std::min(t, solve_eikonal_pair(x - 1, y, x, y + 1));
        t = std::min(t, solve_eikonal_pair(x + 1, y, x, y + 1));
        return t;
    };

    const int r2 = radius * radius;
    int inpainted = 0;

    while (!pq.empty()) {
        HeapNode cur = pq.top();
        pq.pop();
        size_t idx = static_cast<size_t>(cur.idx);
        if (flag[idx] != BAND) continue;

        int x = cur.idx % w;
        int y = cur.idx / w;

        // Compute level-set normal grad_T at (x, y)
        float gradTx = 0.0f, gradTy = 0.0f;
        if (x > 0 && x + 1 < w && flag[idx - 1] != INSIDE && flag[idx + 1] != INSIDE) {
            gradTx = 0.5f * (T[idx + 1] - T[idx - 1]);
        } else if (x > 0 && flag[idx - 1] == KNOWN) {
            gradTx = T[idx] - T[idx - 1];
        } else if (x + 1 < w && flag[idx + 1] == KNOWN) {
            gradTx = T[idx + 1] - T[idx];
        }
        if (y > 0 && y + 1 < h && flag[idx - w] != INSIDE && flag[idx + w] != INSIDE) {
            gradTy = 0.5f * (T[idx + w] - T[idx - w]);
        } else if (y > 0 && flag[idx - w] == KNOWN) {
            gradTy = T[idx] - T[idx - w];
        } else if (y + 1 < h && flag[idx + w] == KNOWN) {
            gradTy = T[idx + w] - T[idx];
        }

        // Telea (2004) weighted directional + geometric + level-set first-order estimator
        double sum_w = 0.0, acc_r = 0.0, acc_g = 0.0, acc_b = 0.0, acc_a = 0.0;
        int y_lo = std::max(0, y - radius), y_hi = std::min(h - 1, y + radius);
        int x_lo = std::max(0, x - radius), x_hi = std::min(w - 1, x + radius);

        for (int qy = y_lo; qy <= y_hi; ++qy) {
            size_t qrow = static_cast<size_t>(qy) * w;
            int rdy = y - qy;
            for (int qx = x_lo; qx <= x_hi; ++qx) {
                int rdx = x - qx;
                int d2 = rdx * rdx + rdy * rdy;
                if (d2 == 0 || d2 > r2) continue;
                size_t qi = qrow + static_cast<size_t>(qx);
                if (flag[qi] != KNOWN) continue;

                float dist = std::sqrt(static_cast<float>(d2));
                float dir_w = std::fabs(static_cast<float>(rdx) * gradTx + static_cast<float>(rdy) * gradTy) / dist;
                if (dir_w < 1e-4f) dir_w = 1e-4f;
                float dst_w = 1.0f / (static_cast<float>(d2) * dist);
                float lev_w = 1.0f / (1.0f + std::fabs(T[idx] - T[qi]));
                double wt = static_cast<double>(dir_w) * static_cast<double>(dst_w) * static_cast<double>(lev_w);

                // First-order Taylor gradient extrapolation from known neighborhood of q
                float grx = 0.0f, gry = 0.0f, ggx = 0.0f, ggy = 0.0f, gbx = 0.0f, gby = 0.0f;
                if (qx > 0 && qx + 1 < w && flag[qi - 1] == KNOWN && flag[qi + 1] == KNOWN) {
                    grx = 0.5f * (fr[qi + 1] - fr[qi - 1]);
                    ggx = 0.5f * (fg[qi + 1] - fg[qi - 1]);
                    gbx = 0.5f * (fb[qi + 1] - fb[qi - 1]);
                }
                if (qy > 0 && qy + 1 < h && flag[qi - w] == KNOWN && flag[qi + w] == KNOWN) {
                    gry = 0.5f * (fr[qi + w] - fr[qi - w]);
                    ggy = 0.5f * (fg[qi + w] - fg[qi - w]);
                    gby = 0.5f * (fb[qi + w] - fb[qi - w]);
                }
                float er = std::clamp(fr[qi] + grx * rdx + gry * rdy, 0.0f, 255.0f);
                float eg = std::clamp(fg[qi] + ggx * rdx + ggy * rdy, 0.0f, 255.0f);
                float eb = std::clamp(fb[qi] + gbx * rdx + gby * rdy, 0.0f, 255.0f);

                acc_r += wt * er;
                acc_g += wt * eg;
                acc_b += wt * eb;
                acc_a += wt * fa[qi];
                sum_w += wt;
            }
        }

        if (sum_w > 1e-12) {
            fr[idx] = static_cast<float>(acc_r / sum_w);
            fg[idx] = static_cast<float>(acc_g / sum_w);
            fb[idx] = static_cast<float>(acc_b / sum_w);
            fa[idx] = static_cast<float>(acc_a / sum_w);
        }
        flag[idx] = KNOWN;
        ++inpainted;

        // Advance Fast Marching front to 4-neighbors
        for (int d = 0; d < 4; ++d) {
            int nx = x + dx4[d], ny = y + dy4[d];
            if (nx < 0 || nx >= w || ny < 0 || ny >= h) continue;
            size_t ni = static_cast<size_t>(ny) * w + nx;
            if (flag[ni] == KNOWN) continue;
            float nt = update_eikonal(nx, ny);
            if (flag[ni] == INSIDE || nt < T[ni]) {
                T[ni] = nt;
                flag[ni] = BAND;
                pq.push({nt, static_cast<int>(ni)});
            }
        }
    }

    for (size_t i = 0; i < N; ++i) {
        pix[i] = { clamp_u8_f(fr[i]), clamp_u8_f(fg[i]), clamp_u8_f(fb[i]), clamp_u8_f(fa[i]) };
    }
    p->push_result_boolean(true);
    p->push_result_int(inpainted);
    AU2_ABI_END(p)
}

void mod_skeleton_2d(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* pix = static_cast<PIXEL_RGBA*>(p->get_param_data(0));
    int w = param_int(p, 1, 0);
    int h = param_int(p, 2, 0);
    double raw_th = safe_clamp(param_dbl(p, 3, 128.0), 0.0, 255.0, 128.0);
    if (raw_th > 0.0 && raw_th <= 1.0) raw_th *= 255.0;
    const uint8_t th = static_cast<uint8_t>(std::clamp(std::lround(raw_th), 1L, 255L));

    if (!validate_image_ptr_dims(pix, w, h)) {
        p->set_error("aul2box_core: invalid buffer for skeleton_2d");
        return;
    }

    const size_t N = static_cast<size_t>(w) * static_cast<size_t>(h);
    bool has_alpha = false;
    for (size_t i = 0; i < N; ++i) if (pix[i].a < 250) { has_alpha = true; break; }

    std::vector<uint8_t> bin(N, 0);
    for (size_t i = 0; i < N; ++i) {
        uint8_t v = has_alpha ? pix[i].a
                              : static_cast<uint8_t>(0.2126f * pix[i].r + 0.7152f * pix[i].g + 0.0722f * pix[i].b + 0.5f);
        bin[i] = (v >= th) ? 1 : 0;
    }

    // Zhang-Suen (1984) 2-Subiteration Topological Thinning
    std::vector<uint8_t> to_del(N, 0);
    bool changed = true;
    int max_iters = std::max(w, h) + 32;
    for (int it = 0; it < max_iters && changed; ++it) {
        changed = false;
        for (int sub = 0; sub < 2; ++sub) {
            std::fill(to_del.begin(), to_del.end(), 0);
            for (int y = 1; y < h - 1; ++y) {
                size_t rm = static_cast<size_t>(y - 1) * w;
                size_t r0 = static_cast<size_t>(y) * w;
                size_t rp = static_cast<size_t>(y + 1) * w;
                for (int x = 1; x < w - 1; ++x) {
                    if (!bin[r0 + x]) continue;
                    // Clockwise neighbors: P2(N), P3(NE), P4(E), P5(SE), P6(S), P7(SW), P8(W), P9(NW)
                    uint8_t p2 = bin[rm + x];
                    uint8_t p3 = bin[rm + x + 1];
                    uint8_t p4 = bin[r0 + x + 1];
                    uint8_t p5 = bin[rp + x + 1];
                    uint8_t p6 = bin[rp + x];
                    uint8_t p7 = bin[rp + x - 1];
                    uint8_t p8 = bin[r0 + x - 1];
                    uint8_t p9 = bin[rm + x - 1];

                    int B = p2 + p3 + p4 + p5 + p6 + p7 + p8 + p9;
                    if (B < 2 || B > 6) continue;
                    int A = (p2 == 0 && p3 == 1) + (p3 == 0 && p4 == 1) +
                            (p4 == 0 && p5 == 1) + (p5 == 0 && p6 == 1) +
                            (p6 == 0 && p7 == 1) + (p7 == 0 && p8 == 1) +
                            (p8 == 0 && p9 == 1) + (p9 == 0 && p2 == 1);
                    if (A != 1) continue;

                    bool cond = (sub == 0)
                        ? ((p2 * p4 * p6 == 0) && (p4 * p6 * p8 == 0))
                        : ((p2 * p4 * p8 == 0) && (p2 * p6 * p8 == 0));
                    if (cond) {
                        to_del[r0 + x] = 1;
                        changed = true;
                    }
                }
            }
            for (size_t i = 0; i < N; ++i) if (to_del[i]) bin[i] = 0;
        }
    }

    // Optional output to RGBA buffer if 5th arg is lightuserdata or boolean true
    if (p->get_param_num() >= 5) {
        if (auto* dst_opt = static_cast<PIXEL_RGBA*>(p->get_param_data(4)); dst_opt != nullptr) {
            for (size_t i = 0; i < N; ++i) {
                dst_opt[i] = bin[i] ? PIXEL_RGBA{255, 255, 255, 255} : PIXEL_RGBA{0, 0, 0, 0};
            }
        } else if (param_bool(p, 4, false)) {
            for (size_t i = 0; i < N; ++i) {
                pix[i] = bin[i] ? PIXEL_RGBA{255, 255, 255, 255} : PIXEL_RGBA{0, 0, 0, 0};
            }
        }
    }

    auto out = std::make_shared<SkeletonResData>();
    out->w = w;
    out->h = h;
    out->mask.resize(N);
    std::vector<uint8_t> deg(N, 0);
    static constexpr int dx8[8] = {0, 1, 1, 1, 0, -1, -1, -1};
    static constexpr int dy8[8] = {-1, -1, 0, 1, 1, 1, 0, -1};

    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            size_t i = static_cast<size_t>(y) * w + x;
            out->mask[i] = bin[i];
            if (!bin[i]) continue;
            ++out->pixel_count;
            uint8_t d = 0;
            for (int k = 0; k < 8; ++k) {
                int nx = x + dx8[k], ny = y + dy8[k];
                if (nx >= 0 && nx < w && ny >= 0 && ny < h && bin[static_cast<size_t>(ny) * w + nx]) ++d;
            }
            deg[i] = d;
        }
    }

    // Trace 8-connected polyline branches between endpoints (deg==1), junctions (deg>=3), and closed loops
    auto edge_key = [](int a, int b) noexcept -> uint64_t {
        uint32_t u = static_cast<uint32_t>(std::min(a, b));
        uint32_t v = static_cast<uint32_t>(std::max(a, b));
        return (static_cast<uint64_t>(u) << 32) | v;
    };
    std::unordered_set<uint64_t> visited_edges;

    auto trace_from = [&](int start_i, int next_i) {
        std::vector<double> poly;
        poly.push_back(static_cast<double>(start_i % w));
        poly.push_back(static_cast<double>(start_i / w));
        visited_edges.insert(edge_key(start_i, next_i));

        int prev = start_i;
        int cur = next_i;
        size_t guard = 0;
        while (guard++ < N) {
            poly.push_back(static_cast<double>(cur % w));
            poly.push_back(static_cast<double>(cur / w));
            if (cur == start_i || deg[static_cast<size_t>(cur)] != 2) break;
            int cx = cur % w, cy = cur / w;
            int nxt = -1;
            for (int k = 0; k < 8; ++k) {
                int nx = cx + dx8[k], ny = cy + dy8[k];
                if (nx < 0 || nx >= w || ny < 0 || ny >= h) continue;
                int ni = ny * w + nx;
                if (!bin[static_cast<size_t>(ni)] || ni == prev) continue;
                if (visited_edges.count(edge_key(cur, ni)) == 0) { nxt = ni; break; }
            }
            if (nxt < 0) break;
            visited_edges.insert(edge_key(cur, nxt));
            prev = cur;
            cur = nxt;
        }
        if (poly.size() >= 4) {
            out->branch_sizes.push_back(static_cast<int>(poly.size() / 2));
            out->flat_branches.insert(out->flat_branches.end(), poly.begin(), poly.end());
            out->branches.push_back(std::move(poly));
        }
    };

    // First trace from all endpoints and junctions (deg != 2)
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            int i = y * w + x;
            if (!bin[static_cast<size_t>(i)] || deg[static_cast<size_t>(i)] == 2) continue;
            for (int k = 0; k < 8; ++k) {
                int nx = x + dx8[k], ny = y + dy8[k];
                if (nx < 0 || nx >= w || ny < 0 || ny >= h) continue;
                int ni = ny * w + nx;
                if (bin[static_cast<size_t>(ni)] && visited_edges.count(edge_key(i, ni)) == 0) {
                    trace_from(i, ni);
                }
            }
        }
    }
    // Then trace any isolated closed loops (all pixels deg == 2)
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            int i = y * w + x;
            if (!bin[static_cast<size_t>(i)] || deg[static_cast<size_t>(i)] != 2) continue;
            for (int k = 0; k < 8; ++k) {
                int nx = x + dx8[k], ny = y + dy8[k];
                if (nx < 0 || nx >= w || ny < 0 || ny >= h) continue;
                int ni = ny * w + nx;
                if (bin[static_cast<size_t>(ni)] && visited_edges.count(edge_key(i, ni)) == 0) {
                    trace_from(i, ni);
                    break;
                }
            }
        }
    }

    if (host_has_meta_table(p)) {
        p->push_result_meta_table(g_skel_res_meta, new SkeletonResHolder{ std::move(out) });
    } else {
        p->push_result_array_int(out->mask.data(), static_cast<int>(out->mask.size()));
        p->push_result_array_double(out->flat_branches.empty() ? nullptr : out->flat_branches.data(),
                                    static_cast<int>(out->flat_branches.size()));
        p->push_result_array_int(out->branch_sizes.empty() ? nullptr : out->branch_sizes.data(),
                                 static_cast<int>(out->branch_sizes.size()));
    }
    AU2_ABI_END(p)
}

void mod_seam_carve_2d(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* pix = static_cast<PIXEL_RGBA*>(p->get_param_data(0));
    int w = param_int(p, 1, 0);
    int h = param_int(p, 2, 0);
    int new_w = param_int(p, 3, w);
    int new_h = param_int(p, 4, h);
    auto* dst_opt = (p->get_param_num() >= 6) ? static_cast<PIXEL_RGBA*>(p->get_param_data(5)) : nullptr;

    if (!validate_image_ptr_dims(pix, w, h) || !validate_image_dims(new_w, new_h)) {
        p->set_error("aul2box_core: invalid dims/buffer for seam_carve_2d");
        return;
    }
    if (!dst_opt && static_cast<uint64_t>(new_w) * static_cast<uint64_t>(new_h) >
                    static_cast<uint64_t>(w) * static_cast<uint64_t>(h)) {
        p->set_error("aul2box_core: seam_carve_2d enlargement requires explicit dst_pix buffer");
        return;
    }

    std::vector<PIXEL_RGBA> img(pix, pix + static_cast<size_t>(w) * h);
    int cw = w, ch = h;

    auto carve_h = [&]() {
        if (new_h == ch) return;
        std::vector<PIXEL_RGBA> tr;
        transpose_rgba(img, cw, ch, tr);
        int tw = ch, th = cw;
        if (new_h < tw) remove_vertical_seams(tr, tw, th, tw - new_h);
        else if (new_h > tw) insert_vertical_seams(tr, tw, th, new_h - tw);
        transpose_rgba(tr, tw, th, img);
        cw = th;
        ch = tw;
    };
    auto carve_w = [&]() {
        if (new_w < cw) remove_vertical_seams(img, cw, ch, cw - new_w);
        else if (new_w > cw) insert_vertical_seams(img, cw, ch, new_w - cw);
    };

    // Always shrink before enlarging across axes to bound peak memory <= max(w*h, new_w*new_h)
    if (new_w > cw && new_h < ch) {
        carve_h();
        carve_w();
    } else {
        carve_w();
        carve_h();
    }

    PIXEL_RGBA* dst = dst_opt ? dst_opt : pix;
    std::memcpy(dst, img.data(), static_cast<size_t>(cw) * static_cast<size_t>(ch) * sizeof(PIXEL_RGBA));
    p->push_result_boolean(true);
    p->push_result_int(cw);
    p->push_result_int(ch);
    AU2_ABI_END(p)
}

} // namespace sgfx
