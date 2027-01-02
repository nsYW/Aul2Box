#include "aul2box_common.hpp"
#include <fstream>
#include <sstream>
#include <numeric>

namespace sgfx {

namespace {

static constexpr double EDT_INF_SQ = 1e18;

static void edt_1d_sq(const double* f, double* d, int n, std::vector<int>& v, std::vector<double>& z) noexcept {
    int k = -1;
    for (int q = 0; q < n; ++q) {
        const double fq = f[q];
        if (!(fq < EDT_INF_SQ)) continue;
        if (k < 0) {
            k = 0;
            v[0] = q;
            z[0] = -std::numeric_limits<double>::infinity();
            z[1] =  std::numeric_limits<double>::infinity();
            continue;
        }
        const double dq = static_cast<double>(q);
        double s = 0.0;
        while (true) {
            const int vk = v[k];
            const double dvk = static_cast<double>(vk);
            s = ((fq + dq * dq) - (f[vk] + dvk * dvk)) / (2.0 * (dq - dvk));
            if (s <= z[k]) {
                if (k == 0) break;
                --k;
            } else {
                break;
            }
        }
        ++k;
        v[k] = q;
        z[k] = s;
        z[k + 1] = std::numeric_limits<double>::infinity();
    }
    if (k < 0) {
        for (int q = 0; q < n; ++q) d[q] = EDT_INF_SQ;
        return;
    }
    int cur = 0;
    for (int q = 0; q < n; ++q) {
        const double dq = static_cast<double>(q);
        while (z[cur + 1] < dq) ++cur;
        const double diff = dq - static_cast<double>(v[cur]);
        d[q] = diff * diff + f[v[cur]];
    }
}

static void edt_2d_sq(std::vector<double>& grid, int w, int h) {
    g_pool.parallel_for(w, 16, [&](int x0, int x1) {
        std::vector<double> f(static_cast<size_t>(h)), d(static_cast<size_t>(h));
        std::vector<int> v(static_cast<size_t>(h));
        std::vector<double> z(static_cast<size_t>(h + 1));
        for (int x = x0; x < x1; ++x) {
            for (int y = 0; y < h; ++y) f[y] = grid[static_cast<size_t>(y) * w + x];
            edt_1d_sq(f.data(), d.data(), h, v, z);
            for (int y = 0; y < h; ++y) grid[static_cast<size_t>(y) * w + x] = d[y];
        }
    });
    g_pool.parallel_for(h, 16, [&](int y0, int y1) {
        std::vector<double> f(static_cast<size_t>(w)), d(static_cast<size_t>(w));
        std::vector<int> v(static_cast<size_t>(w));
        std::vector<double> z(static_cast<size_t>(w + 1));
        for (int y = y0; y < y1; ++y) {
            double* row = grid.data() + static_cast<size_t>(y) * w;
            std::memcpy(f.data(), row, static_cast<size_t>(w) * sizeof(double));
            edt_1d_sq(f.data(), d.data(), w, v, z);
            std::memcpy(row, d.data(), static_cast<size_t>(w) * sizeof(double));
        }
    });
}

static inline bool buffers_overlap(const void* a, size_t a_bytes, const void* b, size_t b_bytes) noexcept {
    if (!a || !b || a_bytes == 0 || b_bytes == 0) return false;
    const auto pa = reinterpret_cast<uintptr_t>(a);
    const auto pb = reinterpret_cast<uintptr_t>(b);
    return (pa <= pb) ? ((pb - pa) < a_bytes) : ((pa - pb) < b_bytes);
}

}

void EDTFieldResource::sample(float x, float y, float& out_d, float& out_nx, float& out_ny) const noexcept {
    if (width < 1 || height < 1 || sdf.size() < static_cast<size_t>(width) * static_cast<size_t>(height)
        || !std::isfinite(x) || !std::isfinite(y)) {
        out_d = 1e6f; out_nx = 0.0f; out_ny = 1.0f; return;
    }
    auto at = [&](float px, float py) noexcept -> float {
        px = std::clamp(px, 0.0f, static_cast<float>(width - 1));
        py = std::clamp(py, 0.0f, static_cast<float>(height - 1));
        int x0 = std::clamp(static_cast<int>(px), 0, width - 1);
        int y0 = std::clamp(static_cast<int>(py), 0, height - 1);
        int x1 = std::min(x0 + 1, width - 1);
        int y1 = std::min(y0 + 1, height - 1);
        float fx = px - static_cast<float>(x0);
        float fy = py - static_cast<float>(y0);
        float v00 = sdf[static_cast<size_t>(y0) * width + x0];
        float v10 = sdf[static_cast<size_t>(y0) * width + x1];
        float v01 = sdf[static_cast<size_t>(y1) * width + x0];
        float v11 = sdf[static_cast<size_t>(y1) * width + x1];
        return (v00 * (1.0f - fx) + v10 * fx) * (1.0f - fy) + (v01 * (1.0f - fx) + v11 * fx) * fy;
    };
    out_d = at(x, y);
    float gx = at(x + 0.5f, y) - at(x - 0.5f, y);
    float gy = at(x, y + 0.5f) - at(x, y - 0.5f);
    float len = std::sqrt(gx * gx + gy * gy);
    if (len > 1e-6f) { out_nx = gx / len; out_ny = gy / len; }
    else { out_nx = 0.0f; out_ny = 1.0f; }
}

namespace {

static inline void linrgb_to_oklab(double r, double g, double b, double& L, double& a, double& bb) noexcept {
    double l = std::cbrt(0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b);
    double m = std::cbrt(0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b);
    double s = std::cbrt(0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b);
    L  = 0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s;
    a  = 1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s;
    bb = 0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s;
}

static inline void oklab_to_linrgb(double L, double a, double bb, double& r, double& g, double& b) noexcept {
    double l_ = L + 0.3963377774 * a + 0.2158037573 * bb;
    double m_ = L - 0.1055613458 * a - 0.0638541728 * bb;
    double s_ = L - 0.0894841775 * a - 1.2914855480 * bb;
    double l = l_ * l_ * l_, m = m_ * m_ * m_, s = s_ * s_ * s_;
    r =  4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s;
    g = -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s;
    b = -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s;
}

static inline void linrgb_to_jzazbz(double r, double g, double b, double ref_nits,
                                    double& Jz, double& az, double& bz) noexcept {
    double X = (0.4124564 * r + 0.3575761 * g + 0.1804375 * b) * ref_nits;
    double Y = (0.2126729 * r + 0.7151522 * g + 0.0721750 * b) * ref_nits;
    double Z = (0.0193339 * r + 0.1191920 * g + 0.9503041 * b) * ref_nits;
    constexpr double cb = 1.15, cg = 0.66;
    constexpr double c1 = 3424.0 / 4096.0, c2 = 2413.0 / 128.0, c3 = 2392.0 / 128.0;
    constexpr double n = 2610.0 / 16384.0, p = 1.7 * 2523.0 / 32.0;
    constexpr double d = -0.56, d0 = 1.6295499532821566e-11;

    double Xp = cb * X - (cb - 1.0) * Z;
    double Yp = cg * Y - (cg - 1.0) * X;
    double L = std::max(0.0,  0.41478972 * Xp + 0.579999   * Yp + 0.0146480  * Z);
    double M = std::max(0.0, -0.2015100  * Xp + 1.120649   * Yp + 0.0531008  * Z);
    double S = std::max(0.0, -0.0166008  * Xp + 0.264800   * Yp + 0.6684799  * Z);
    auto pq = [](double u) noexcept {
        double un = std::pow(std::max(u, 0.0) / 10000.0, n);
        return std::pow((c1 + c2 * un) / (1.0 + c3 * un), p);
    };
    double Lp = pq(L), Mp = pq(M), Sp = pq(S);
    double Iz = 0.5 * (Lp + Mp);
    az = 3.524000 * Lp - 4.066708 * Mp + 0.542708 * Sp;
    bz = 0.199076 * Lp + 1.096799 * Mp - 1.295875 * Sp;
    Jz = ((1.0 + d) * Iz) / (1.0 + d * Iz) - d0;
}

static inline void jzazbz_to_linrgb(double Jz, double az, double bz, double ref_nits,
                                    double& r, double& g, double& b) noexcept {
    constexpr double cb = 1.15, cg = 0.66;
    constexpr double c1 = 3424.0 / 4096.0, c2 = 2413.0 / 128.0, c3 = 2392.0 / 128.0;
    constexpr double n = 2610.0 / 16384.0, p = 1.7 * 2523.0 / 32.0;
    constexpr double d = -0.56, d0 = 1.6295499532821566e-11;

    double Iz = (Jz + d0) / (1.0 + d - d * (Jz + d0));
    double Lp = Iz + 0.1386050432715393 * az + 0.05804731615611886 * bz;
    double Mp = Iz - 0.1386050432715393 * az - 0.05804731615611886 * bz;
    double Sp = Iz - 0.09601924202631895 * az - 0.8118918960560390 * bz;
    auto inv_pq = [](double u) noexcept {
        double up = std::pow(std::max(u, 0.0), 1.0 / p);
        double num = std::max(0.0, up - c1);
        double den = c2 - c3 * up;
        if (den <= 1e-12) return 0.0;
        double ratio = std::max(0.0, num / den);
        return 10000.0 * std::pow(ratio, 1.0 / n);
    };
    double L = inv_pq(Lp), M = inv_pq(Mp), S = inv_pq(Sp);
    double Xp =  1.9242264357876067 * L - 1.0047923125953657 * M + 0.0376514040306180 * S;
    double Yp =  0.3503167620949991 * L + 0.7264811939316552 * M - 0.0653844229480850 * S;
    double Z  = -0.0909828109828475 * L - 0.3127282905230739 * M + 1.5227665613052603 * S;
    double X = (Xp + (cb - 1.0) * Z) / cb;
    double Y = (Yp + (cg - 1.0) * X) / cg;
    double inv_n = 1.0 / std::max(ref_nits, 1e-3);
    X *= inv_n; Y *= inv_n; Z *= inv_n;
    r =  3.2404548360214087 * X - 1.5371388501025751 * Y - 0.498531546868481 * Z;
    g = -0.9692663898756538 * X + 1.876010928842491 * Y + 0.041556082346673545 * Z;
    b =  0.05564341960421367 * X - 0.20402585426769818 * Y + 1.057225162457929 * Z;
}

static double ciede2000_exact(double L1, double a1, double b1, double L2, double a2, double b2) noexcept {
    constexpr double rad2deg = 180.0 / PI_D;
    constexpr double deg2rad = PI_D / 180.0;
    double C1 = std::hypot(a1, b1), C2 = std::hypot(a2, b2);
    double Cbar = 0.5 * (C1 + C2);
    double Cbar7 = std::pow(Cbar, 7.0);
    double G = 0.5 * (1.0 - std::sqrt(Cbar7 / (Cbar7 + 6103515625.0)));
    double a1p = (1.0 + G) * a1, a2p = (1.0 + G) * a2;
    double C1p = std::hypot(a1p, b1), C2p = std::hypot(a2p, b2);
    auto hue_deg = [](double ap, double bp) noexcept {
        if (std::fabs(ap) < 1e-12 && std::fabs(bp) < 1e-12) return 0.0;
        double h = std::atan2(bp, ap) * rad2deg;
        return h < 0.0 ? h + 360.0 : h;
    };
    double h1p = hue_deg(a1p, b1), h2p = hue_deg(a2p, b2);
    double dLp = L2 - L1;
    double dCp = C2p - C1p;
    double dhp = 0.0;
    if (C1p * C2p > 1e-12) {
        double dh = h2p - h1p;
        if (dh > 180.0) dh -= 360.0;
        else if (dh < -180.0) dh += 360.0;
        dhp = dh;
    }
    double dHp = 2.0 * std::sqrt(C1p * C2p) * std::sin(0.5 * dhp * deg2rad);
    double Lbarp = 0.5 * (L1 + L2);
    double Cbarp = 0.5 * (C1p + C2p);
    double hbarp = h1p + h2p;
    if (C1p * C2p > 1e-12) {
        if (std::fabs(h1p - h2p) <= 180.0) hbarp = 0.5 * (h1p + h2p);
        else if (h1p + h2p < 360.0) hbarp = 0.5 * (h1p + h2p + 360.0);
        else hbarp = 0.5 * (h1p + h2p - 360.0);
    }
    double T = 1.0
        - 0.17 * std::cos((hbarp - 30.0) * deg2rad)
        + 0.24 * std::cos((2.0 * hbarp) * deg2rad)
        + 0.32 * std::cos((3.0 * hbarp + 6.0) * deg2rad)
        - 0.20 * std::cos((4.0 * hbarp - 63.0) * deg2rad);
    double dth = 30.0 * std::exp(-std::pow((hbarp - 275.0) / 25.0, 2.0));
    double Cbarp7 = std::pow(Cbarp, 7.0);
    double RC = 2.0 * std::sqrt(Cbarp7 / (Cbarp7 + 6103515625.0));
    double L50 = Lbarp - 50.0;
    double SL = 1.0 + (0.015 * L50 * L50) / std::sqrt(20.0 + L50 * L50);
    double SC = 1.0 + 0.045 * Cbarp;
    double SH = 1.0 + 0.015 * Cbarp * T;
    double RT = -std::sin(2.0 * dth * deg2rad) * RC;
    double tL = dLp / SL, tC = dCp / SC, tH = dHp / SH;
    return std::sqrt(std::max(0.0, tL * tL + tC * tC + tH * tH + RT * tC * tH));
}

struct LUT3DResource : IManagedResource {
    int size = 33;
    Vec3 dom_min{0, 0, 0};
    Vec3 dom_max{1, 1, 1};
    std::vector<Vec3> data;

    size_t approx_bytes() const noexcept override { return sizeof(*this) + data.size() * sizeof(Vec3); }

    void make_identity(int n) {
        size = std::clamp(n, 2, 65);
        dom_min = {0, 0, 0}; dom_max = {1, 1, 1};
        data.resize(static_cast<size_t>(size) * size * size);
        float inv = 1.0f / (size - 1);
        for (int b = 0; b < size; ++b) {
            for (int g = 0; g < size; ++g) {
                for (int r = 0; r < size; ++r) {
                    data[(static_cast<size_t>(b) * size + g) * size + r] = {r * inv, g * inv, b * inv};
                }
            }
        }
    }

    inline const Vec3& at(int r, int g, int b) const noexcept {
        return data[(static_cast<size_t>(b) * size + g) * size + r];
    }

    Vec3 eval_tetrahedral(float r, float g, float b) const noexcept {
        if (size < 2 || data.empty()) return {r, g, b};
        float u = (safe_finite_f(r) - dom_min.x) / std::max(dom_max.x - dom_min.x, 1e-6f);
        float v = (safe_finite_f(g) - dom_min.y) / std::max(dom_max.y - dom_min.y, 1e-6f);
        float w = (safe_finite_f(b) - dom_min.z) / std::max(dom_max.z - dom_min.z, 1e-6f);
        u = std::clamp(u, 0.0f, 1.0f) * (size - 1);
        v = std::clamp(v, 0.0f, 1.0f) * (size - 1);
        w = std::clamp(w, 0.0f, 1.0f) * (size - 1);

        int r0 = std::min(size - 2, static_cast<int>(u));
        int g0 = std::min(size - 2, static_cast<int>(v));
        int b0 = std::min(size - 2, static_cast<int>(w));
        int r1 = r0 + 1, g1 = g0 + 1, b1 = b0 + 1;
        float dr = u - r0, dg = v - g0, db = w - b0;

        const Vec3& c000 = at(r0, g0, b0);
        const Vec3& c111 = at(r1, g1, b1);

        if (dr > dg) {
            if (dg > db) {
                const Vec3& c100 = at(r1, g0, b0);
                const Vec3& c110 = at(r1, g1, b0);
                return c000 * (1.0f - dr) + c100 * (dr - dg) + c110 * (dg - db) + c111 * db;
            } else if (dr > db) {
                const Vec3& c100 = at(r1, g0, b0);
                const Vec3& c101 = at(r1, g0, b1);
                return c000 * (1.0f - dr) + c100 * (dr - db) + c101 * (db - dg) + c111 * dg;
            } else {
                const Vec3& c001 = at(r0, g0, b1);
                const Vec3& c101 = at(r1, g0, b1);
                return c000 * (1.0f - db) + c001 * (db - dr) + c101 * (dr - dg) + c111 * dg;
            }
        } else {
            if (db > dg) {
                const Vec3& c001 = at(r0, g0, b1);
                const Vec3& c011 = at(r0, g1, b1);
                return c000 * (1.0f - db) + c001 * (db - dg) + c011 * (dg - dr) + c111 * dr;
            } else if (db > dr) {
                const Vec3& c010 = at(r0, g1, b0);
                const Vec3& c011 = at(r0, g1, b1);
                return c000 * (1.0f - dg) + c010 * (dg - db) + c011 * (db - dr) + c111 * dr;
            } else {
                const Vec3& c010 = at(r0, g1, b0);
                const Vec3& c110 = at(r1, g1, b0);
                return c000 * (1.0f - dg) + c010 * (dg - dr) + c110 * (dr - db) + c111 * db;
            }
        }
    }
};

struct OpticalFlowResource : IManagedResource {
    int width = 0, height = 0;
    std::vector<float> u, v;

    size_t approx_bytes() const noexcept override {
        return sizeof(*this) + (u.size() + v.size()) * sizeof(float);
    }

    static std::vector<float> rgba_to_luma(const PIXEL_RGBA* img, int w, int h) {
        std::vector<float> luma(static_cast<size_t>(w) * h);
        for (size_t i = 0; i < luma.size(); ++i) {
            luma[i] = (0.299f * img[i].r + 0.587f * img[i].g + 0.114f * img[i].b) * (1.0f / 255.0f);
        }
        return luma;
    }

    static std::vector<float> downsample_2x(const std::vector<float>& src, int w, int h, int& ow, int& oh) {
        ow = std::max(1, w / 2);
        oh = std::max(1, h / 2);
        std::vector<float> dst(static_cast<size_t>(ow) * oh);
        for (int y = 0; y < oh; ++y) {
            int sy0 = std::min(h - 1, y * 2);
            int sy1 = std::min(h - 1, y * 2 + 1);
            for (int x = 0; x < ow; ++x) {
                int sx0 = std::min(w - 1, x * 2);
                int sx1 = std::min(w - 1, x * 2 + 1);
                dst[static_cast<size_t>(y) * ow + x] = 0.25f * (
                    src[static_cast<size_t>(sy0) * w + sx0] + src[static_cast<size_t>(sy0) * w + sx1] +
                    src[static_cast<size_t>(sy1) * w + sx0] + src[static_cast<size_t>(sy1) * w + sx1]);
            }
        }
        return dst;
    }

    static inline float sample_bilerp_img(const std::vector<float>& img, int w, int h, float x, float y) noexcept {
        if (w <= 0 || h <= 0 || img.empty() || !std::isfinite(x) || !std::isfinite(y)) return 0.0f;
        x = std::clamp(x, 0.0f, static_cast<float>(w - 1));
        y = std::clamp(y, 0.0f, static_cast<float>(h - 1));
        int x0 = std::clamp(static_cast<int>(x), 0, w - 1);
        int y0 = std::clamp(static_cast<int>(y), 0, h - 1);
        int x1 = std::min(x0 + 1, w - 1);
        int y1 = std::min(y0 + 1, h - 1);
        float fx = x - static_cast<float>(x0);
        float fy = y - static_cast<float>(y0);
        float a = img[static_cast<size_t>(y0) * w + x0];
        float b = img[static_cast<size_t>(y0) * w + x1];
        float c = img[static_cast<size_t>(y1) * w + x0];
        float d = img[static_cast<size_t>(y1) * w + x1];
        return (a * (1.0f - fx) + b * fx) * (1.0f - fy) + (c * (1.0f - fx) + d * fx) * fy;
    }

    void compute_dis(const PIXEL_RGBA* prev, const PIXEL_RGBA* curr, int w, int h, int levels) {
        width = w; height = h;
        levels = std::clamp(levels, 1, 5);
        std::vector<std::vector<float>> p1(levels), p2(levels);
        std::vector<int> pw(levels), ph(levels);
        p1[0] = rgba_to_luma(prev, w, h);
        p2[0] = rgba_to_luma(curr, w, h);
        pw[0] = w; ph[0] = h;
        int actual_levels = 1;
        for (int l = 1; l < levels; ++l) {
            if (pw[l - 1] < 16 || ph[l - 1] < 16) break;
            p1[l] = downsample_2x(p1[l - 1], pw[l - 1], ph[l - 1], pw[l], ph[l]);
            p2[l] = downsample_2x(p2[l - 1], pw[l - 1], ph[l - 1], pw[l], ph[l]);
            ++actual_levels;
        }

        std::vector<float> fu, fv;
        for (int l = actual_levels - 1; l >= 0; --l) {
            int cw = pw[l], ch = ph[l];
            size_t cn = static_cast<size_t>(cw) * ch;
            if (l == actual_levels - 1) {
                fu.assign(cn, 0.0f);
                fv.assign(cn, 0.0f);
            } else {
                int ow = pw[l + 1], oh = ph[l + 1];
                const float scale_x = static_cast<float>(cw) / static_cast<float>(ow);
                const float scale_y = static_cast<float>(ch) / static_cast<float>(oh);
                std::vector<float> nfu(cn), nfv(cn);
                for (int y = 0; y < ch; ++y) {
                    float sy = (y + 0.5f) * oh / ch - 0.5f;
                    for (int x = 0; x < cw; ++x) {
                        float sx = (x + 0.5f) * ow / cw - 0.5f;
                        nfu[static_cast<size_t>(y) * cw + x] = scale_x * sample_bilerp_img(fu, ow, oh, sx, sy);
                        nfv[static_cast<size_t>(y) * cw + x] = scale_y * sample_bilerp_img(fv, ow, oh, sx, sy);
                    }
                }
                fu = std::move(nfu);
                fv = std::move(nfv);
            }

            std::vector<float> gx(cn, 0.0f), gy(cn, 0.0f);
            for (int y = 0; y < ch; ++y) {
                for (int x = 0; x < cw; ++x) {
                    size_t id = static_cast<size_t>(y) * cw + x;
                    if (cw > 1) {
                        if (x == 0) gx[id] = p1[l][id + 1] - p1[l][id];
                        else if (x == cw - 1) gx[id] = p1[l][id] - p1[l][id - 1];
                        else gx[id] = 0.5f * (p1[l][id + 1] - p1[l][id - 1]);
                    }
                    if (ch > 1) {
                        if (y == 0) gy[id] = p1[l][id + cw] - p1[l][id];
                        else if (y == ch - 1) gy[id] = p1[l][id] - p1[l][id - cw];
                        else gy[id] = 0.5f * (p1[l][id + cw] - p1[l][id - cw]);
                    }
                }
            }

            // Overlapping Inverse-Compositional Gauss-Newton (DIS Core)
            // Shrink patch size for small images (< 8 px) and add boundary-aligned strips so every pixel is covered.
            const int pw_patch = std::min(8, cw);
            const int ph_patch = std::min(8, ch);
            const int sx_stride = std::max(1, pw_patch / 2);
            const int sy_stride = std::max(1, ph_patch / 2);
            const float patch_area = static_cast<float>(pw_patch * ph_patch);
            std::vector<int> xs, ys;
            for (int px = 0; px + pw_patch <= cw; px += sx_stride) xs.push_back(px);
            if (xs.empty() || xs.back() + pw_patch < cw) xs.push_back(cw - pw_patch);
            for (int py = 0; py + ph_patch <= ch; py += sy_stride) ys.push_back(py);
            if (ys.empty() || ys.back() + ph_patch < ch) ys.push_back(ch - ph_patch);

            std::vector<float> acc_u(cn, 0.0f), acc_v(cn, 0.0f), acc_w(cn, 0.0f);

            for (int py : ys) {
                for (int px : xs) {
                    float hxx = 1e-4f, hxy = 0.0f, hyy = 1e-4f;
                    float init_u = 0.0f, init_v = 0.0f;
                    for (int j = 0; j < ph_patch; ++j) {
                        for (int i = 0; i < pw_patch; ++i) {
                            size_t id = static_cast<size_t>(py + j) * cw + (px + i);
                            float ix = gx[id], iy = gy[id];
                            hxx += ix * ix; hxy += ix * iy; hyy += iy * iy;
                            init_u += fu[id]; init_v += fv[id];
                        }
                    }
                    float det = hxx * hyy - hxy * hxy;
                    float wu = init_u / patch_area;
                    float wv = init_v / patch_area;
                    float ssd = 1e-3f;

                    if (det > 1e-6f) {
                        float inv_det = 1.0f / det;
                        for (int it = 0; it < 12; ++it) {
                            float bx = 0.0f, by = 0.0f;
                            ssd = 0.0f;
                            for (int j = 0; j < ph_patch; ++j) {
                                for (int i = 0; i < pw_patch; ++i) {
                                    int x = px + i, y = py + j;
                                    size_t id = static_cast<size_t>(y) * cw + x;
                                    float i2 = sample_bilerp_img(p2[l], cw, ch, x + wu, y + wv);
                                    float diff = i2 - p1[l][id];
                                    ssd += diff * diff;
                                    bx += diff * gx[id];
                                    by += diff * gy[id];
                                }
                            }
                            float du = -( hyy * bx - hxy * by) * inv_det;
                            float dv = -(-hxy * bx + hxx * by) * inv_det;
                            du = std::clamp(du, -4.0f, 4.0f);
                            dv = std::clamp(dv, -4.0f, 4.0f);
                            wu += du; wv += dv;
                            if (du * du + dv * dv < 1e-5f) break;
                        }
                    }

                    float weight = 1.0f / (std::sqrt(ssd / patch_area) + 0.02f);
                    for (int j = 0; j < ph_patch; ++j) {
                        for (int i = 0; i < pw_patch; ++i) {
                            size_t id = static_cast<size_t>(py + j) * cw + (px + i);
                            acc_u[id] += wu * weight;
                            acc_v[id] += wv * weight;
                            acc_w[id] += weight;
                        }
                    }
                }
            }

            for (size_t i = 0; i < cn; ++i) {
                if (acc_w[i] > 1e-6f) {
                    fu[i] = acc_u[i] / acc_w[i];
                    fv[i] = acc_v[i] / acc_w[i];
                }
            }

            std::vector<float> tmp_u = fu, tmp_v = fv;
            for (int it = 0; it < 3; ++it) {
                for (int y = 0; y < ch; ++y) {
                    int yu = std::max(0, y - 1);
                    int yd = std::min(ch - 1, y + 1);
                    for (int x = 0; x < cw; ++x) {
                        int xl = std::max(0, x - 1);
                        int xr = std::min(cw - 1, x + 1);
                        size_t id = static_cast<size_t>(y) * cw + x;
                        float avg_u = 0.25f * (fu[static_cast<size_t>(y) * cw + xl] + fu[static_cast<size_t>(y) * cw + xr] +
                                               fu[static_cast<size_t>(yu) * cw + x] + fu[static_cast<size_t>(yd) * cw + x]);
                        float avg_v = 0.25f * (fv[static_cast<size_t>(y) * cw + xl] + fv[static_cast<size_t>(y) * cw + xr] +
                                               fv[static_cast<size_t>(yu) * cw + x] + fv[static_cast<size_t>(yd) * cw + x]);
                        tmp_u[id] = 0.7f * fu[id] + 0.3f * avg_u;
                        tmp_v[id] = 0.7f * fv[id] + 0.3f * avg_v;
                    }
                }
                fu.swap(tmp_u);
                fv.swap(tmp_v);
            }
        }
        u = std::move(fu);
        v = std::move(fv);
    }
};

static Vec2 eval_mls_2d(const Vec2& v, const std::vector<Vec2>& P, const std::vector<Vec2>& Q,
                        int mode, float alpha, double* w) noexcept {
    const size_t m = std::min(P.size(), Q.size());
    if (m == 0 || !w) return v;
    double min_d2 = std::numeric_limits<double>::infinity();
    for (size_t i = 0; i < m; ++i) {
        const double dx = static_cast<double>(P[i].x) - static_cast<double>(v.x);
        const double dy = static_cast<double>(P[i].y) - static_cast<double>(v.y);
        const double d2 = dx * dx + dy * dy;
        if (d2 <= 1e-12) return Q[i];
        w[i] = d2;
        if (d2 < min_d2) min_d2 = d2;
    }
    if (!std::isfinite(min_d2) || min_d2 <= 0.0) return v;

    // Normalize distances by min_d2 before raising to -alpha so weights lie in (0, 1]
    // and never underflow at large coordinates or high alpha (e.g. alpha = 4, d = 1000).
    const double inv_min_d2 = 1.0 / min_d2;
    const double neg_alpha = -static_cast<double>(alpha);
    double wsum = 0.0, px = 0.0, py = 0.0, qx = 0.0, qy = 0.0;
    for (size_t i = 0; i < m; ++i) {
        const double rel_d2 = w[i] * inv_min_d2;
        const double wi = std::pow(rel_d2, neg_alpha);
        w[i] = wi;
        wsum += wi;
        px += wi * P[i].x; py += wi * P[i].y;
        qx += wi * Q[i].x; qy += wi * Q[i].y;
    }
    if (!(wsum > 0.0) || !std::isfinite(wsum)) return v;
    px /= wsum; py /= wsum; qx /= wsum; qy /= wsum;
    const double vx = static_cast<double>(v.x) - px;
    const double vy = static_cast<double>(v.y) - py;
    const double vpx = -vy, vpy = vx;

    if (mode == 2) {
        double a00 = 0.0, a01 = 0.0, a11 = 0.0;
        double b00 = 0.0, b01 = 0.0, b10 = 0.0, b11 = 0.0;
        for (size_t i = 0; i < m; ++i) {
            const double hpx = static_cast<double>(P[i].x) - px;
            const double hpy = static_cast<double>(P[i].y) - py;
            const double hqx = static_cast<double>(Q[i].x) - qx;
            const double hqy = static_cast<double>(Q[i].y) - qy;
            const double wi = w[i];
            a00 += wi * hpx * hpx; a01 += wi * hpx * hpy; a11 += wi * hpy * hpy;
            b00 += wi * hpx * hqx; b01 += wi * hpx * hqy;
            b10 += wi * hpy * hqx; b11 += wi * hpy * hqy;
        }
        const double trace = a00 + a11;
        const double det = a00 * a11 - a01 * a01;
        if (!(trace > 1e-15) || std::fabs(det) <= 1e-12 * trace * trace) {
            return {static_cast<float>(qx + vx), static_cast<float>(qy + vy)};
        }
        const double inv = 1.0 / det;
        const double ia00 = a11 * inv, ia01 = -a01 * inv, ia11 = a00 * inv;
        const double m00 = ia00 * b00 + ia01 * b10, m01 = ia00 * b01 + ia01 * b11;
        const double m10 = ia01 * b00 + ia11 * b10, m11 = ia01 * b01 + ia11 * b11;
        return {static_cast<float>(vx * m00 + vy * m10 + qx), static_cast<float>(vx * m01 + vy * m11 + qy)};
    }

    double mu = 0.0, mu_s = 0.0, mu_r = 0.0;
    for (size_t i = 0; i < m; ++i) {
        const double hpx = static_cast<double>(P[i].x) - px;
        const double hpy = static_cast<double>(P[i].y) - py;
        const double hqx = static_cast<double>(Q[i].x) - qx;
        const double hqy = static_cast<double>(Q[i].y) - qy;
        const double wi = w[i];
        mu   += wi * (hpx * hpx + hpy * hpy);
        mu_s += wi * (hpx * hqx + hpy * hqy);
        mu_r += wi * ((-hpy) * hqx + hpx * hqy);
    }
    if (mode == 0) {
        const double mag = std::hypot(mu_s, mu_r);
        if (!(mu > 1e-15) || !(mag > 1e-12 * mu)) {
            return {static_cast<float>(qx + vx), static_cast<float>(qy + vy)};
        }
        const double inv_mag = 1.0 / mag;
        const double rx = (mu_s * vx + mu_r * vpx) * inv_mag + qx;
        const double ry = (mu_s * vy + mu_r * vpy) * inv_mag + qy;
        return {static_cast<float>(rx), static_cast<float>(ry)};
    }
    if (!(mu > 1e-15)) {
        return {static_cast<float>(qx + vx), static_cast<float>(qy + vy)};
    }
    const double inv_mu = 1.0 / mu;
    const double rx = (mu_s * vx + mu_r * vpx) * inv_mu + qx;
    const double ry = (mu_s * vy + mu_r * vpy) * inv_mu + qy;
    return {static_cast<float>(rx), static_cast<float>(ry)};
}

struct ARAPSolverResource : IManagedResource {
    int nv = 0;
    std::vector<Vec2> rest_v;
    std::vector<std::vector<std::pair<int, double>>> adj;
    std::vector<int> pinned;
    std::vector<uint8_t> is_pinned;
    std::vector<double> chol_L;
    double pin_weight = 1e5;

    size_t approx_bytes() const noexcept override {
        return sizeof(*this) + rest_v.size() * sizeof(Vec2) + chol_L.size() * sizeof(double);
    }

    bool build(const std::vector<Vec2>& verts, const std::vector<int>& tris, const std::vector<int>& pins) {
        nv = static_cast<int>(verts.size());
        if (nv < 3 || nv > 1024 || pins.empty()) return false;
        rest_v = verts;
        pinned = pins;
        is_pinned.assign(static_cast<size_t>(nv), 0);
        for (int p : pins) {
            if (p < 0 || p >= nv || is_pinned[static_cast<size_t>(p)] != 0) {
                return false; // reject out-of-bounds or duplicate anchor indices
            }
            is_pinned[static_cast<size_t>(p)] = 1;
        }

        std::vector<std::vector<double>> W(nv, std::vector<double>(nv, 0.0));
        for (size_t i = 0; i + 2 < tris.size(); i += 3) {
            int idx[3] = {tris[i], tris[i + 1], tris[i + 2]};
            if (idx[0] < 0 || idx[1] < 0 || idx[2] < 0 || idx[0] >= nv || idx[1] >= nv || idx[2] >= nv) {
                return false;
            }
            for (int k = 0; k < 3; ++k) {
                int a = idx[k], b = idx[(k + 1) % 3], c = idx[(k + 2) % 3];
                if (a == b || b == c || a == c) return false;
                Vec2 ca = rest_v[a] - rest_v[c], cb = rest_v[b] - rest_v[c];
                double cr = std::fabs(double(ca.x) * cb.y - double(ca.y) * cb.x);
                double dt = double(ca.x) * cb.x + double(ca.y) * cb.y;
                double cot = (cr > 1e-8) ? std::max(0.05, 0.5 * dt / cr) : 0.5;
                W[a][b] += cot;
                W[b][a] += cot;
            }
        }
        adj.assign(nv, {});
        std::vector<double> A(static_cast<size_t>(nv) * nv, 0.0);
        for (int i = 0; i < nv; ++i) {
            double diag = 1e-6;
            for (int j = 0; j < nv; ++j) {
                if (W[i][j] > 0.0) {
                    adj[i].push_back({j, W[i][j]});
                    A[static_cast<size_t>(i) * nv + j] = -W[i][j];
                    diag += W[i][j];
                }
            }
            if (is_pinned[i]) diag += pin_weight;
            A[static_cast<size_t>(i) * nv + i] = diag;
        }
        // Verify every connected component has at least one anchor.
        std::vector<uint8_t> visited(static_cast<size_t>(nv), 0);
        std::vector<int> bfs;
        bfs.reserve(static_cast<size_t>(nv));
        for (int p : pinned) {
            visited[static_cast<size_t>(p)] = 1;
            bfs.push_back(p);
        }
        for (size_t head = 0; head < bfs.size(); ++head) {
            int u_v = bfs[head];
            for (const auto& [nb, w_ij] : adj[u_v]) {
                (void)w_ij;
                if (!visited[static_cast<size_t>(nb)]) {
                    visited[static_cast<size_t>(nb)] = 1;
                    bfs.push_back(nb);
                }
            }
        }
        for (int i = 0; i < nv; ++i) {
            if (!visited[static_cast<size_t>(i)]) return false;
        }
        chol_L.assign(static_cast<size_t>(nv) * nv, 0.0);
        for (int i = 0; i < nv; ++i) {
            for (int j = 0; j <= i; ++j) {
                double sum = A[static_cast<size_t>(i) * nv + j];
                for (int k = 0; k < j; ++k) {
                    sum -= chol_L[static_cast<size_t>(i) * nv + k] * chol_L[static_cast<size_t>(j) * nv + k];
                }
                if (i == j) {
                    if (sum <= 1e-12) return false;
                    chol_L[static_cast<size_t>(i) * nv + j] = std::sqrt(sum);
                } else {
                    chol_L[static_cast<size_t>(i) * nv + j] = sum / chol_L[static_cast<size_t>(j) * nv + j];
                }
            }
        }
        return true;
    }

    void solve_chol(const std::vector<double>& b, std::vector<double>& x) const {
        std::vector<double> y(nv, 0.0);
        for (int i = 0; i < nv; ++i) {
            double s = b[i];
            for (int k = 0; k < i; ++k) s -= chol_L[static_cast<size_t>(i) * nv + k] * y[k];
            y[i] = s / chol_L[static_cast<size_t>(i) * nv + i];
        }
        x.assign(nv, 0.0);
        for (int i = nv - 1; i >= 0; --i) {
            double s = y[i];
            for (int k = i + 1; k < nv; ++k) s -= chol_L[static_cast<size_t>(k) * nv + i] * x[k];
            x[i] = s / chol_L[static_cast<size_t>(i) * nv + i];
        }
    }

    std::vector<Vec2> solve(const std::vector<Vec2>& target_pins, int iters) const {
        std::vector<Vec2> cur = rest_v;
        for (size_t k = 0; k < pinned.size() && k < target_pins.size(); ++k) {
            if (pinned[k] >= 0 && pinned[k] < nv) cur[pinned[k]] = target_pins[k];
        }
        std::vector<std::array<double, 4>> R(nv, {1, 0, 0, 1});
        std::vector<double> bx(nv), by(nv), sx(nv), sy(nv);

        for (int it = 0; it < std::clamp(iters, 1, 20); ++it) {
            for (int i = 0; i < nv; ++i) {
                double s00 = 0, s01 = 0, s10 = 0, s11 = 0;
                for (const auto& [j, wij] : adj[i]) {
                    double e0x = rest_v[i].x - rest_v[j].x, e0y = rest_v[i].y - rest_v[j].y;
                    double e1x = cur[i].x - cur[j].x,       e1y = cur[i].y - cur[j].y;
                    s00 += wij * e0x * e1x; s01 += wij * e0x * e1y;
                    s10 += wij * e0y * e1x; s11 += wij * e0y * e1y;
                }
                double th = std::atan2(s01 - s10, s00 + s11);
                double c = std::cos(th), s = std::sin(th);
                R[i] = {c, -s, s, c};
            }
            std::fill(bx.begin(), bx.end(), 0.0);
            std::fill(by.begin(), by.end(), 0.0);
            for (int i = 0; i < nv; ++i) {
                for (const auto& [j, wij] : adj[i]) {
                    double ex = rest_v[i].x - rest_v[j].x, ey = rest_v[i].y - rest_v[j].y;
                    double r00 = 0.5 * (R[i][0] + R[j][0]), r01 = 0.5 * (R[i][1] + R[j][1]);
                    double r10 = 0.5 * (R[i][2] + R[j][2]), r11 = 0.5 * (R[i][3] + R[j][3]);
                    bx[i] += wij * (r00 * ex + r01 * ey);
                    by[i] += wij * (r10 * ex + r11 * ey);
                }
            }
            for (size_t k = 0; k < pinned.size() && k < target_pins.size(); ++k) {
                int pid = pinned[k];
                if (pid >= 0 && pid < nv) {
                    bx[pid] += pin_weight * target_pins[k].x;
                    by[pid] += pin_weight * target_pins[k].y;
                }
            }
            solve_chol(bx, sx);
            solve_chol(by, sy);
            for (int i = 0; i < nv; ++i) cur[i] = {static_cast<float>(sx[i]), static_cast<float>(sy[i])};
        }
        return cur;
    }
};

static inline float lanczos3(float x) noexcept {
    x = std::fabs(x);
    if (x < 1e-6f) return 1.0f;
    if (x >= 3.0f) return 0.0f;
    float px = PI_F * x;
    return (std::sin(px) / px) * (std::sin(px / 3.0f) / (px / 3.0f));
}

static inline PIXEL_RGBA sample_lanczos3(const PIXEL_RGBA* src, int w, int h, float sx, float sy) noexcept {
    if (!std::isfinite(sx) || !std::isfinite(sy) || w <= 0 || h <= 0) return {0, 0, 0, 0};
    sx = std::clamp(sx, -4.0f, static_cast<float>(w) + 3.0f);
    sy = std::clamp(sy, -4.0f, static_cast<float>(h) + 3.0f);
    int ix = static_cast<int>(std::floor(sx));
    int iy = static_cast<int>(std::floor(sy));
    float r = 0, g = 0, b = 0, a = 0, wsum = 0;
    for (int dy = -2; dy <= 3; ++dy) {
        int yy = std::clamp(iy + dy, 0, h - 1);
        float wy = lanczos3(sy - (iy + dy));
        for (int dx = -2; dx <= 3; ++dx) {
            int xx = std::clamp(ix + dx, 0, w - 1);
            float wt = wy * lanczos3(sx - (ix + dx));
            const PIXEL_RGBA& px = src[static_cast<size_t>(yy) * w + xx];
            r += px.r * wt; g += px.g * wt; b += px.b * wt; a += px.a * wt;
            wsum += wt;
        }
    }
    if (std::fabs(wsum) < 1e-6f) return {0, 0, 0, 0};
    float inv = 1.0f / (wsum * 255.0f);
    return {float_to_u8(r * inv), float_to_u8(g * inv), float_to_u8(b * inv), float_to_u8(a * inv)};
}

}

void mod_srgb_to_linear(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    p->push_result_double(srgb_to_linear_f(static_cast<float>(param_dbl(p, 0, 0.0))));
    p->push_result_double(srgb_to_linear_f(static_cast<float>(param_dbl(p, 1, 0.0))));
    p->push_result_double(srgb_to_linear_f(static_cast<float>(param_dbl(p, 2, 0.0))));
    AU2_ABI_END(p)
}

void mod_linear_to_srgb(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    p->push_result_double(linear_to_srgb_f(static_cast<float>(param_dbl(p, 0, 0.0))));
    p->push_result_double(linear_to_srgb_f(static_cast<float>(param_dbl(p, 1, 0.0))));
    p->push_result_double(linear_to_srgb_f(static_cast<float>(param_dbl(p, 2, 0.0))));
    AU2_ABI_END(p)
}

void mod_rgb_to_oklab(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    double r = srgb_to_linear_f(static_cast<float>(param_dbl(p, 0, 0.0)));
    double g = srgb_to_linear_f(static_cast<float>(param_dbl(p, 1, 0.0)));
    double b = srgb_to_linear_f(static_cast<float>(param_dbl(p, 2, 0.0)));
    double L, a, bb;
    linrgb_to_oklab(r, g, b, L, a, bb);
    p->push_result_double(L); p->push_result_double(a); p->push_result_double(bb);
    AU2_ABI_END(p)
}

void mod_oklab_to_rgb(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    double r, g, b;
    oklab_to_linrgb(param_dbl(p, 0, 0.0), param_dbl(p, 1, 0.0), param_dbl(p, 2, 0.0), r, g, b);
    p->push_result_double(linear_to_srgb_f(static_cast<float>(r)));
    p->push_result_double(linear_to_srgb_f(static_cast<float>(g)));
    p->push_result_double(linear_to_srgb_f(static_cast<float>(b)));
    AU2_ABI_END(p)
}

void mod_rgb_to_oklch(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    double L, a, bb;
    linrgb_to_oklab(srgb_to_linear_f(static_cast<float>(param_dbl(p, 0, 0.0))),
                    srgb_to_linear_f(static_cast<float>(param_dbl(p, 1, 0.0))),
                    srgb_to_linear_f(static_cast<float>(param_dbl(p, 2, 0.0))), L, a, bb);
    double C = std::hypot(a, bb);
    double h = std::atan2(bb, a);
    if (h < 0.0) h += TAU_D;
    p->push_result_double(L); p->push_result_double(C); p->push_result_double(h);
    AU2_ABI_END(p)
}

void mod_oklch_to_rgb(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    double L = param_dbl(p, 0, 0.0), C = param_dbl(p, 1, 0.0), h = param_dbl(p, 2, 0.0);
    double r, g, b;
    oklab_to_linrgb(L, C * std::cos(h), C * std::sin(h), r, g, b);
    p->push_result_double(linear_to_srgb_f(static_cast<float>(r)));
    p->push_result_double(linear_to_srgb_f(static_cast<float>(g)));
    p->push_result_double(linear_to_srgb_f(static_cast<float>(b)));
    AU2_ABI_END(p)
}

void mod_rgb_to_jzazbz(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    double nits = safe_clamp(param_dbl(p, 3, 203.0), 1.0, 10000.0, 203.0);
    double Jz, az, bz;
    linrgb_to_jzazbz(param_dbl(p, 0, 0.0), param_dbl(p, 1, 0.0), param_dbl(p, 2, 0.0), nits, Jz, az, bz);
    p->push_result_double(Jz); p->push_result_double(az); p->push_result_double(bz);
    AU2_ABI_END(p)
}

void mod_jzazbz_to_rgb(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    double nits = safe_clamp(param_dbl(p, 3, 203.0), 1.0, 10000.0, 203.0);
    double r, g, b;
    jzazbz_to_linrgb(param_dbl(p, 0, 0.0), param_dbl(p, 1, 0.0), param_dbl(p, 2, 0.0), nits, r, g, b);
    p->push_result_double(r); p->push_result_double(g); p->push_result_double(b);
    AU2_ABI_END(p)
}

void mod_ciede2000(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    double d = ciede2000_exact(param_dbl(p, 0), param_dbl(p, 1), param_dbl(p, 2),
                               param_dbl(p, 3), param_dbl(p, 4), param_dbl(p, 5));
    p->push_result_double(d);
    AU2_ABI_END(p)
}

void mod_tonemap_agx(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    Vec3 c = agx_tonemap_vec3({static_cast<float>(param_dbl(p, 0)),
                               static_cast<float>(param_dbl(p, 1)),
                               static_cast<float>(param_dbl(p, 2))},
                              static_cast<float>(param_dbl(p, 3, 0.0)),
                              param_bool(p, 4, false));
    p->push_result_double(c.x); p->push_result_double(c.y); p->push_result_double(c.z);
    AU2_ABI_END(p)
}

void mod_tonemap_pbr_neutral(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    float r = std::max(0.0f, static_cast<float>(param_dbl(p, 0)));
    float g = std::max(0.0f, static_cast<float>(param_dbl(p, 1)));
    float b = std::max(0.0f, static_cast<float>(param_dbl(p, 2)));
    float x = std::min({r, g, b});
    float off = (x < 0.08f) ? (x - 6.25f * x * x) : 0.04f;
    r -= off; g -= off; b -= off;
    float peak = std::max({r, g, b});
    if (peak >= 0.76f) {
        const float d = 0.24f;
        float np = 1.0f - (d * d) / (peak + d - 0.76f);
        float sc = np / peak;
        r *= sc; g *= sc; b *= sc;
        float des = 1.0f - 1.0f / (0.15f * (peak - np) + 1.0f);
        r += (1.0f - r) * des; g += (1.0f - g) * des; b += (1.0f - b) * des;
    }
    p->push_result_double(std::clamp(r, 0.0f, 1.0f));
    p->push_result_double(std::clamp(g, 0.0f, 1.0f));
    p->push_result_double(std::clamp(b, 0.0f, 1.0f));
    AU2_ABI_END(p)
}

void mod_tonemap_aces(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto f = [](float v) noexcept {
        v = std::max(0.0f, v);
        return std::clamp((v * (2.51f * v + 0.03f)) / (v * (2.43f * v + 0.59f) + 0.14f), 0.0f, 1.0f);
    };
    p->push_result_double(f(static_cast<float>(param_dbl(p, 0))));
    p->push_result_double(f(static_cast<float>(param_dbl(p, 1))));
    p->push_result_double(f(static_cast<float>(param_dbl(p, 2))));
    AU2_ABI_END(p)
}

void mod_tonemap_rgba_batch(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* data = static_cast<PIXEL_RGBA*>(p->get_param_data(0));
    int w = param_int(p, 1, 0), h = param_int(p, 2, 0);
    if (!validate_image_ptr_dims(data, w, h)) { p->set_error("gfxlib: invalid image for tonemap_rgba_batch"); return; }
    float exposure = static_cast<float>(safe_clamp(param_dbl(p, 3, 0.0), -16.0, 16.0, 0.0));
    float punchy   = static_cast<float>(safe_clamp(param_dbl(p, 4, 0.0), 0.0, 1.0, 0.0));
    int n = w * h;
    std::vector<float> lr(n), lg(n), lb(n), la(n);
    for (int i = 0; i < n; ++i) {
        lr[i] = srgb_to_linear_f(data[i].r / 255.0f);
        lg[i] = srgb_to_linear_f(data[i].g / 255.0f);
        lb[i] = srgb_to_linear_f(data[i].b / 255.0f);
        la[i] = data[i].a / 255.0f;
    }
    active_simd().agx_tonemap_rgba_batch(lr.data(), lg.data(), lb.data(), la.data(), n, exposure, punchy, data);
    p->push_result_boolean(true);
    AU2_ABI_END(p)
}

void mod_lut3d_load_cube(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    const char* src = param_str(p, 0, "");
    bool is_text = param_bool(p, 1, false);
    std::string text;
    if (is_text) {
        text = src;
    } else {
        if (!read_file_utf8_path(src, text)) { p->set_error("gfxlib: failed to open or read .cube file"); return; }
    }
    auto parse_finite_float = [](const std::string& tok, float& out) noexcept -> bool {
        if (tok.empty()) return false;
        char* end = nullptr;
        float v = std::strtof(tok.c_str(), &end);
        if (end == tok.c_str() || *end != '\0' || !std::isfinite(v)) return false;
        out = v;
        return true;
    };
    auto parse_3_floats = [&](std::istringstream& ls, float& a, float& b, float& c) -> bool {
        std::string ta, tb, tc, extra;
        if (!(ls >> ta >> tb >> tc)) return false;
        if (ls >> extra) return false;
        return parse_finite_float(ta, a) && parse_finite_float(tb, b) && parse_finite_float(tc, c);
    };

    auto lut = std::make_shared<LUT3DResource>();
    int n = 0;
    bool seen_size = false;
    std::vector<Vec3> entries;
    std::istringstream iss(text);
    std::string line;
    while (std::getline(iss, line)) {
        size_t first = line.find_first_not_of(" \t\r\n");
        if (first == std::string::npos || line[first] == '#') continue;
        std::string trimmed = line.substr(first);
        // Check TITLE before stripping inline '#' since titles may contain quoted '#'
        if (trimmed.rfind("TITLE", 0) == 0 && (trimmed.size() == 5 || trimmed[5] == ' ' || trimmed[5] == '\t' || trimmed[5] == '\r')) {
            continue;
        }
        size_t comment_pos = trimmed.find('#');
        if (comment_pos != std::string::npos) trimmed.resize(comment_pos);
        std::istringstream ls(trimmed);
        std::string tok;
        if (!(ls >> tok)) continue;
        if (tok == "LUT_3D_SIZE") {
            std::string sz_tok, extra;
            if (seen_size || !(ls >> sz_tok) || (ls >> extra)) {
                p->set_error("gfxlib: invalid LUT_3D_SIZE directive"); return;
            }
            char* end = nullptr;
            long parsed = std::strtol(sz_tok.c_str(), &end, 10);
            if (end == sz_tok.c_str() || *end != '\0' || parsed < 2 || parsed > 65) {
                p->set_error("gfxlib: LUT_3D_SIZE out of [2..65]"); return;
            }
            n = static_cast<int>(parsed);
            seen_size = true;
            entries.reserve(static_cast<size_t>(n) * n * n);
        } else if (tok == "DOMAIN_MIN") {
            float x = 0.0f, y = 0.0f, z = 0.0f;
            if (!parse_3_floats(ls, x, y, z)) {
                p->set_error("gfxlib: invalid DOMAIN_MIN in .cube LUT"); return;
            }
            lut->dom_min = {x, y, z};
        } else if (tok == "DOMAIN_MAX") {
            float x = 1.0f, y = 1.0f, z = 1.0f;
            if (!parse_3_floats(ls, x, y, z)) {
                p->set_error("gfxlib: invalid DOMAIN_MAX in .cube LUT"); return;
            }
            lut->dom_max = {x, y, z};
        } else if (tok == "LUT_1D_SIZE" || tok == "LUT_1D_INPUT_RANGE") {
            p->set_error("gfxlib: 1D .cube LUT not supported by lut3d_load_cube"); return;
        } else if (tok == "LUT_3D_INPUT_RANGE") {
            float lo = 0.0f, hi = 1.0f;
            std::string tlo, thi, extra;
            if (!(ls >> tlo >> thi) || (ls >> extra) || !parse_finite_float(tlo, lo) || !parse_finite_float(thi, hi)) {
                p->set_error("gfxlib: invalid LUT_3D_INPUT_RANGE in .cube LUT"); return;
            }
            lut->dom_min = {lo, lo, lo};
            lut->dom_max = {hi, hi, hi};
        } else {
            float r = 0.0f, g = 0.0f, b = 0.0f;
            std::string tg, tb, extra;
            if (!parse_finite_float(tok, r) || !(ls >> tg >> tb) || (ls >> extra)
                || !parse_finite_float(tg, g) || !parse_finite_float(tb, b)) {
                p->set_error("gfxlib: malformed RGB triplet in .cube LUT"); return;
            }
            entries.push_back({r, g, b});
        }
    }
    if (!seen_size || n < 2 || entries.size() != static_cast<size_t>(n) * n * n) {
        p->set_error("gfxlib: invalid or incomplete .cube 3D LUT"); return;
    }
    if (!(lut->dom_min.x < lut->dom_max.x && lut->dom_min.y < lut->dom_max.y && lut->dom_min.z < lut->dom_max.z)
        || !std::isfinite(lut->dom_max.x - lut->dom_min.x)
        || !std::isfinite(lut->dom_max.y - lut->dom_min.y)
        || !std::isfinite(lut->dom_max.z - lut->dom_min.z)) {
        p->set_error("gfxlib: invalid .cube LUT domain (DOMAIN_MIN must be strictly less than DOMAIN_MAX)"); return;
    }
    lut->size = n;
    lut->data = std::move(entries);
    auto hnd = g_handles.insert(HandleKind::LUT3D, lut);
    p->push_result_double(hnd.to_double());
    AU2_ABI_END(p)
}

void mod_lut3d_create_identity(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    int n = std::clamp(param_int(p, 0, 33), 2, 65);
    auto lut = std::make_shared<LUT3DResource>();
    lut->make_identity(n);
    auto hnd = g_handles.insert(HandleKind::LUT3D, lut);
    p->push_result_double(hnd.to_double());
    AU2_ABI_END(p)
}

void mod_lut3d_eval(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto lut = g_handles.get<LUT3DResource>(param_dbl(p, 0, -1.0), HandleKind::LUT3D);
    if (!lut) { p->set_error("gfxlib: invalid LUT3D handle"); return; }
    std::lock_guard<std::mutex> lk(lut->mtx);
    Vec3 o = lut->eval_tetrahedral(static_cast<float>(param_dbl(p, 1)),
                                   static_cast<float>(param_dbl(p, 2)),
                                   static_cast<float>(param_dbl(p, 3)));
    p->push_result_double(o.x); p->push_result_double(o.y); p->push_result_double(o.z);
    AU2_ABI_END(p)
}

void mod_lut3d_apply_rgba(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto lut = g_handles.get<LUT3DResource>(param_dbl(p, 0, -1.0), HandleKind::LUT3D);
    if (!lut) { p->set_error("gfxlib: invalid LUT3D handle"); return; }
    std::lock_guard<std::mutex> lk(lut->mtx);
    auto* data = static_cast<PIXEL_RGBA*>(p->get_param_data(1));
    int w = param_int(p, 2, 0), h = param_int(p, 3, 0);
    if (!validate_image_ptr_dims(data, w, h)) { p->set_error("gfxlib: invalid image for lut3d_apply_rgba"); return; }
    float strength = static_cast<float>(safe_clamp(param_dbl(p, 4, 1.0), 0.0, 1.0, 1.0));
    int total = w * h;
    g_pool.parallel_for(total, 4096, [&](int s, int e) {
        for (int i = s; i < e; ++i) {
            float r = data[i].r * (1.0f / 255.0f);
            float g = data[i].g * (1.0f / 255.0f);
            float b = data[i].b * (1.0f / 255.0f);
            Vec3 c = lut->eval_tetrahedral(r, g, b);
            data[i].r = float_to_u8(r + (c.x - r) * strength);
            data[i].g = float_to_u8(g + (c.y - g) * strength);
            data[i].b = float_to_u8(b + (c.z - b) * strength);
        }
    });
    p->push_result_boolean(true);
    AU2_ABI_END(p)
}

void mod_lut3d_export_strip(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto lut = g_handles.get<LUT3DResource>(param_dbl(p, 0, -1.0), HandleKind::LUT3D);
    if (!lut) { p->set_error("gfxlib: invalid LUT3D handle"); return; }
    std::lock_guard<std::mutex> lk(lut->mtx);
    auto* dst = static_cast<PIXEL_RGBA*>(p->get_param_data(1));
    int N = lut->size;
    int expected_w = N * N, expected_h = N;
    int w = param_int(p, 2, expected_w), h = param_int(p, 3, expected_h);
    if (!dst || w != expected_w || h != expected_h) { p->set_error("gfxlib: LUT strip must be (N*N) x N"); return; }
    for (int b = 0; b < N; ++b) {
        for (int g = 0; g < N; ++g) {
            for (int r = 0; r < N; ++r) {
                const Vec3& c = lut->at(r, g, b);
                dst[static_cast<size_t>(g) * expected_w + b * N + r] = {
                    float_to_u8(c.x), float_to_u8(c.y), float_to_u8(c.z), 255
                };
            }
        }
    }
    p->push_result_boolean(true);
    AU2_ABI_END(p)
}

void mod_lut3d_fill_strip(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* dst = static_cast<PIXEL_RGBA*>(p->get_param_data(0));
    int pw = param_int(p, 1, 0);
    int ph = param_int(p, 2, 0);
    int N  = param_int(p, 3, 0);
    if (!validate_image_ptr_dims(dst, pw, ph)) {
        p->set_error("gfxlib: invalid destination buffer for lut3d_fill_strip"); return;
    }
    if (N < 2 || N > 65 || pw < N * N || ph < N) {
        p->set_error("gfxlib: lut3d_fill_strip requires 2<=N<=65 and pw>=N*N, ph>=N"); return;
    }
    auto table_rgb = param_array_doubles(p, 4, 65 * 65 * 65 * 3);
    size_t need = static_cast<size_t>(N) * static_cast<size_t>(N) * static_cast<size_t>(N) * 3u;
    if (table_rgb.size() < need) {
        p->set_error("gfxlib: lut3d_fill_strip RGB table shorter than N*N*N*3"); return;
    }
    size_t k = 0;
    for (int bi = 0; bi < N; ++bi) {
        for (int gi = 0; gi < N; ++gi) {
            size_t row = static_cast<size_t>(gi) * static_cast<size_t>(pw);
            size_t x_base = static_cast<size_t>(bi) * static_cast<size_t>(N);
            for (int ri = 0; ri < N; ++ri) {
                dst[row + x_base + static_cast<size_t>(ri)] = {
                    float_to_u8(static_cast<float>(table_rgb[k])),
                    float_to_u8(static_cast<float>(table_rgb[k + 1])),
                    float_to_u8(static_cast<float>(table_rgb[k + 2])),
                    255
                };
                k += 3;
            }
        }
    }
    p->push_result_boolean(true);
    AU2_ABI_END(p)
}

void mod_color_transfer_wasserstein(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* src = static_cast<const PIXEL_RGBA*>(p->get_param_data(0));
    int sw = param_int(p, 1, 0), sh = param_int(p, 2, 0);
    auto* ref = static_cast<const PIXEL_RGBA*>(p->get_param_data(3));
    int rw = param_int(p, 4, 0), rh = param_int(p, 5, 0);
    int iters = std::clamp(param_int(p, 6, 20), 1, 64);
    if (!validate_image_ptr_dims(src, sw, sh) || !validate_image_ptr_dims(ref, rw, rh)) {
        p->set_error("gfxlib: invalid source/reference images for Wasserstein color transfer"); return;
    }

    // Subsample up to M = 8192 pixels from src & ref into Oklab space
    constexpr int MAX_M = 8192;
    auto sample_oklab = [](const PIXEL_RGBA* img, int w, int h, int M) {
        int total = w * h;
        int count = std::min(total, M);
        std::vector<PIXEL_RGBA> sub(count);
        for (int i = 0; i < count; ++i) {
            int idx = static_cast<int>((uint64_t(i) * total) / count);
            sub[i] = img[idx];
        }
        std::vector<float> L(count), a(count), b(count);
        active_simd().rgba_to_oklab_batch(sub.data(), count, L.data(), a.data(), b.data());
        std::vector<Vec3> pts(count);
        for (int i = 0; i < count; ++i) pts[i] = {L[i], a[i], b[i]};
        return pts;
    };

    int M = std::min({sw * sh, rw * rh, MAX_M});
    std::vector<Vec3> S = sample_oklab(src, sw, sh, M);
    std::vector<Vec3> T = sample_oklab(ref, rw, rh, M);

    // Initialize 33^3 LUT lattice in Oklab space
    constexpr int N = 33;
    constexpr int N3 = N * N * N;
    std::vector<Vec3> lattice(N3);
    float invN = 1.0f / (N - 1);
    for (int b = 0; b < N; ++b) {
        for (int g = 0; g < N; ++g) {
            for (int r = 0; r < N; ++r) {
                double L, a, bb;
                linrgb_to_oklab(srgb_to_linear_f(r * invN), srgb_to_linear_f(g * invN), srgb_to_linear_f(b * invN), L, a, bb);
                lattice[(b * N + g) * N + r] = {static_cast<float>(L), static_cast<float>(a), static_cast<float>(bb)};
            }
        }
    }

    // Iterative Sliced Wasserstein OT in 3D Oklab (simultaneously transporting S and the 33^3 LUT lattice!)
    const float gamma = 0.85f;

    for (int it = 0; it < iters; ++it) {
        uint32_t r4a[4], r4b[4], r4c[4];
        philox4x32_10(static_cast<uint32_t>(it), 0, 1, 2, 0x13579BDFu, 0x2468ACE0u, r4a);
        philox4x32_10(static_cast<uint32_t>(it), 3, 4, 5, 0x13579BDFu, 0x2468ACE0u, r4b);
        philox4x32_10(static_cast<uint32_t>(it), 6, 7, 8, 0x13579BDFu, 0x2468ACE0u, r4c);
        auto sf = [](uint32_t u) noexcept { return ((u >> 8) * (2.0f / 16777216.0f)) - 1.0f; };
        Vec3 e0 = normalize({sf(r4a[0]), sf(r4a[1]), sf(r4a[2])});
        Vec3 v1 = {sf(r4b[0]), sf(r4b[1]), sf(r4b[2])};
        Vec3 e1 = normalize(v1 - e0 * dot(v1, e0));
        Vec3 e2 = cross(e0, e1);
        Vec3 axes[3] = {e0, e1, e2};

        std::vector<float> s_proj[3], t_proj[3];
        for (int c = 0; c < 3; ++c) {
            s_proj[c].resize(M);
            t_proj[c].resize(M);
            for (int i = 0; i < M; ++i) {
                s_proj[c][i] = dot(S[i], axes[c]);
                t_proj[c][i] = dot(T[i], axes[c]);
            }
            std::sort(s_proj[c].begin(), s_proj[c].end());
            std::sort(t_proj[c].begin(), t_proj[c].end());
        }

        auto map_1d = [&](float val, const std::vector<float>& s_sorted, const std::vector<float>& t_sorted) noexcept -> float {
            if (M <= 1) return t_sorted[0];
            if (val <= s_sorted.front()) return t_sorted.front() + (val - s_sorted.front());
            if (val >= s_sorted.back())  return t_sorted.back() + (val - s_sorted.back());
            auto it_u = std::lower_bound(s_sorted.begin(), s_sorted.end(), val);
            int hi = static_cast<int>(it_u - s_sorted.begin());
            int lo = std::max(0, hi - 1);
            float denom = s_sorted[hi] - s_sorted[lo];
            float frac = (denom > 1e-7f) ? (val - s_sorted[lo]) / denom : 0.0f;
            return t_sorted[lo] + (t_sorted[hi] - t_sorted[lo]) * frac;
        };

        for (int i = 0; i < M; ++i) {
            Vec3 delta{0, 0, 0};
            for (int c = 0; c < 3; ++c) {
                float u = dot(S[i], axes[c]);
                float q = map_1d(u, s_proj[c], t_proj[c]);
                delta += axes[c] * (q - u);
            }
            S[i] += delta * gamma;
        }
        for (int i = 0; i < N3; ++i) {
            Vec3 delta{0, 0, 0};
            for (int c = 0; c < 3; ++c) {
                float u = dot(lattice[i], axes[c]);
                float q = map_1d(u, s_proj[c], t_proj[c]);
                delta += axes[c] * (q - u);
            }
            lattice[i] += delta * gamma;
        }
    }

    // Bake transported Oklab lattice back into sRGB LUT3D
    auto lut = std::make_shared<LUT3DResource>();
    lut->size = N;
    lut->data.resize(N3);
    for (int i = 0; i < N3; ++i) {
        double r, g, b;
        oklab_to_linrgb(lattice[i].x, lattice[i].y, lattice[i].z, r, g, b);
        lut->data[i] = {
            std::clamp(linear_to_srgb_f(static_cast<float>(r)), 0.0f, 1.0f),
            std::clamp(linear_to_srgb_f(static_cast<float>(g)), 0.0f, 1.0f),
            std::clamp(linear_to_srgb_f(static_cast<float>(b)), 0.0f, 1.0f)
        };
    }
    auto hnd = g_handles.insert(HandleKind::LUT3D, lut);
    p->push_result_double(hnd.to_double());
    AU2_ABI_END(p)
}

void mod_flow_dis_compute(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* prev = static_cast<const PIXEL_RGBA*>(p->get_param_data(0));
    auto* curr = static_cast<const PIXEL_RGBA*>(p->get_param_data(1));
    int w = param_int(p, 2, 0), h = param_int(p, 3, 0);
    int levels = param_int(p, 4, 4);
    if (!validate_image_ptr_dims(prev, w, h) || !validate_image_ptr_dims(curr, w, h)) {
        p->set_error("gfxlib: invalid images for DIS optical flow"); return;
    }
    auto fl = std::make_shared<OpticalFlowResource>();
    fl->compute_dis(prev, curr, w, h, levels);
    auto hnd = g_handles.insert(HandleKind::OpticalFlow, fl);
    p->push_result_double(hnd.to_double());
    AU2_ABI_END(p)
}

void mod_flow_sample(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto fl = g_handles.get<OpticalFlowResource>(param_dbl(p, 0, -1.0), HandleKind::OpticalFlow);
    if (!fl) { p->set_error("gfxlib: invalid OpticalFlow handle"); return; }
    std::lock_guard<std::mutex> lk(fl->mtx);
    float x = static_cast<float>(param_dbl(p, 1, 0.0));
    float y = static_cast<float>(param_dbl(p, 2, 0.0));
    float vx = OpticalFlowResource::sample_bilerp_img(fl->u, fl->width, fl->height, x, y);
    float vy = OpticalFlowResource::sample_bilerp_img(fl->v, fl->width, fl->height, x, y);
    p->push_result_double(vx);
    p->push_result_double(vy);
    AU2_ABI_END(p)
}

void mod_flow_stats(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto fl = g_handles.get<OpticalFlowResource>(param_dbl(p, 0, -1.0), HandleKind::OpticalFlow);
    if (!fl) { p->set_error("gfxlib: invalid OpticalFlow handle"); return; }
    std::lock_guard<std::mutex> lk(fl->mtx);
    int pad = std::min({12, fl->width / 6, fl->height / 6});
    double su = 0, sv = 0; int cnt = 0;
    for (int y = pad; y < fl->height - pad; ++y) {
        for (int x = pad; x < fl->width - pad; ++x) {
            size_t id = static_cast<size_t>(y) * fl->width + x;
            su += fl->u[id]; sv += fl->v[id]; ++cnt;
        }
    }
    if (cnt > 0) { su /= cnt; sv /= cnt; }
    p->push_result_double(su);
    p->push_result_double(sv);
    AU2_ABI_END(p)
}

void mod_flow_warp_rgba(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto fl = g_handles.get<OpticalFlowResource>(param_dbl(p, 0, -1.0), HandleKind::OpticalFlow);
    if (!fl) { p->set_error("gfxlib: invalid OpticalFlow handle"); return; }
    std::lock_guard<std::mutex> lk(fl->mtx);
    auto* src = static_cast<const PIXEL_RGBA*>(p->get_param_data(1));
    auto* dst = static_cast<PIXEL_RGBA*>(p->get_param_data(2));
    int w = param_int(p, 3, fl->width), h = param_int(p, 4, fl->height);
    float scale = static_cast<float>(safe_clamp(param_dbl(p, 5, 1.0), -10.0, 10.0, 1.0));
    if (!validate_image_ptr_dims(src, w, h) || !validate_image_ptr_dims(dst, w, h) || w != fl->width || h != fl->height) {
        p->set_error("gfxlib: invalid buffers for flow_warp_rgba"); return;
    }
    const size_t npix = static_cast<size_t>(w) * static_cast<size_t>(h);
    const size_t nbytes = npix * sizeof(PIXEL_RGBA);
    std::vector<PIXEL_RGBA> src_copy;
    if (buffers_overlap(src, nbytes, dst, nbytes)) {
        src_copy.assign(src, src + npix);
        src = src_copy.data();
    }
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            size_t id = static_cast<size_t>(y) * w + x;
            dst[id] = sample_lanczos3(src, w, h, x - fl->u[id] * scale, y - fl->v[id] * scale);
        }
    }
    p->push_result_boolean(true);
    AU2_ABI_END(p)
}

void mod_mls_deform_points(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto pts = param_array_doubles(p, 0, 500000);
    auto pp  = param_array_doubles(p, 1, 2048);
    auto qq  = param_array_doubles(p, 2, 2048);
    int mode = std::clamp(param_int(p, 3, 0), 0, 2);
    float alpha = static_cast<float>(safe_clamp(param_dbl(p, 4, 1.0), 0.25, 4.0, 1.0));
    if (pts.size() % 2 != 0 || pp.size() < 4 || pp.size() != qq.size() || pp.size() % 2 != 0) {
        p->set_error("gfxlib: invalid MLS handle/point arrays"); return;
    }
    size_t m = pp.size() / 2;
    std::vector<Vec2> P(m), Q(m);
    for (size_t i = 0; i < m; ++i) {
        P[i] = {static_cast<float>(pp[2 * i]), static_cast<float>(pp[2 * i + 1])};
        Q[i] = {static_cast<float>(qq[2 * i]), static_cast<float>(qq[2 * i + 1])};
    }
    std::vector<double> w_scratch(m);
    std::vector<double> out(pts.size());
    size_t n = pts.size() / 2;
    for (size_t i = 0; i < n; ++i) {
        Vec2 d = eval_mls_2d({static_cast<float>(pts[2 * i]), static_cast<float>(pts[2 * i + 1])},
                             P, Q, mode, alpha, w_scratch.data());
        out[2 * i] = d.x; out[2 * i + 1] = d.y;
    }
    p->push_result_array_double(out.data(), static_cast<int>(out.size()));
    AU2_ABI_END(p)
}

void mod_mls_warp_rgba(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* src = static_cast<const PIXEL_RGBA*>(p->get_param_data(0));
    auto* dst = static_cast<PIXEL_RGBA*>(p->get_param_data(1));
    int w = param_int(p, 2, 0), h = param_int(p, 3, 0);
    auto pp = param_array_doubles(p, 4, 256);
    auto qq = param_array_doubles(p, 5, 256);
    int mode = std::clamp(param_int(p, 6, 0), 0, 2);
    float alpha = static_cast<float>(safe_clamp(param_dbl(p, 7, 1.0), 0.25, 4.0, 1.0));
    if (!validate_image_ptr_dims(src, w, h) || !validate_image_ptr_dims(dst, w, h)
        || pp.size() < 4 || pp.size() != qq.size() || pp.size() % 2 != 0) {
        p->set_error("gfxlib: invalid MLS warp args"); return;
    }
    const size_t npix = static_cast<size_t>(w) * static_cast<size_t>(h);
    const size_t nbytes = npix * sizeof(PIXEL_RGBA);
    std::vector<PIXEL_RGBA> src_copy;
    if (buffers_overlap(src, nbytes, dst, nbytes)) {
        src_copy.assign(src, src + npix);
        src = src_copy.data();
    }
    size_t m = pp.size() / 2;
    std::vector<Vec2> P(m), Q(m);
    for (size_t i = 0; i < m; ++i) {
        P[i] = {static_cast<float>(pp[2 * i]), static_cast<float>(pp[2 * i + 1])};
        Q[i] = {static_cast<float>(qq[2 * i]), static_cast<float>(qq[2 * i + 1])};
    }
    g_pool.parallel_for(h, 8, [&](int y0, int y1) {
        std::vector<double> w_scratch(m);
        for (int y = y0; y < y1; ++y) {
            for (int x = 0; x < w; ++x) {
                Vec2 uv = eval_mls_2d({static_cast<float>(x), static_cast<float>(y)},
                                      Q, P, mode, alpha, w_scratch.data());
                if (uv.x < 0 || uv.y < 0 || uv.x > w - 1 || uv.y > h - 1) {
                    dst[static_cast<size_t>(y) * w + x] = {0, 0, 0, 0};
                } else {
                    dst[static_cast<size_t>(y) * w + x] = sample_lanczos3(src, w, h, uv.x, uv.y);
                }
            }
        }
    });
    p->push_result_boolean(true);
    AU2_ABI_END(p)
}

void mod_arap_create(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto v_arr = param_array_doubles(p, 0, 2048);
    auto t_arr = param_array_ints(p, 1, 16384);
    auto pins  = param_array_ints(p, 2, 1024);
    if (v_arr.size() < 6 || v_arr.size() % 2 != 0 || t_arr.size() < 3 || t_arr.size() % 3 != 0 || pins.empty()) {
        p->set_error("gfxlib: invalid ARAP mesh or pin list"); return;
    }
    std::vector<Vec2> verts(v_arr.size() / 2);
    for (size_t i = 0; i < verts.size(); ++i) verts[i] = {static_cast<float>(v_arr[2 * i]), static_cast<float>(v_arr[2 * i + 1])};
    auto arap = std::make_shared<ARAPSolverResource>();
    if (!arap->build(verts, t_arr, pins)) { p->set_error("gfxlib: invalid ARAP anchors/connectivity or Cholesky factorization failed"); return; }
    auto hnd = g_handles.insert(HandleKind::ARAPSolver, arap);
    p->push_result_double(hnd.to_double());
    AU2_ABI_END(p)
}

void mod_arap_solve(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto arap = g_handles.get<ARAPSolverResource>(param_dbl(p, 0, -1.0), HandleKind::ARAPSolver);
    if (!arap) { p->set_error("gfxlib: invalid ARAPSolver handle"); return; }
    std::lock_guard<std::mutex> lk(arap->mtx);
    auto targets = param_array_doubles(p, 1, 2048);
    int iters = std::clamp(param_int(p, 2, 6), 1, 20);
    if (targets.size() % 2 != 0 || targets.size() / 2 != arap->pinned.size()) {
        p->set_error("gfxlib: ARAP target count must match pinned anchor count"); return;
    }
    std::vector<Vec2> tp(targets.size() / 2);
    for (size_t i = 0; i < tp.size(); ++i) tp[i] = {static_cast<float>(targets[2 * i]), static_cast<float>(targets[2 * i + 1])};
    auto res = arap->solve(tp, iters);
    std::vector<double> out(res.size() * 2);
    for (size_t i = 0; i < res.size(); ++i) { out[2 * i] = res[i].x; out[2 * i + 1] = res[i].y; }
    p->push_result_array_double(out.data(), static_cast<int>(out.size()));
    AU2_ABI_END(p)
}

void mod_ewa_warp_rgba(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* src = static_cast<const PIXEL_RGBA*>(p->get_param_data(0));
    auto* dst = static_cast<PIXEL_RGBA*>(p->get_param_data(1));
    int sw = param_int(p, 2, 0), sh = param_int(p, 3, 0);
    int dw = param_int(p, 4, 0), dh = param_int(p, 5, 0);
    auto H = param_array_doubles(p, 6, 9);
    if (!validate_image_ptr_dims(src, sw, sh) || !validate_image_ptr_dims(dst, dw, dh) || H.size() < 9) {
        p->set_error("gfxlib: invalid EWA warp args"); return;
    }
    const size_t spix = static_cast<size_t>(sw) * static_cast<size_t>(sh);
    const size_t sbytes = spix * sizeof(PIXEL_RGBA);
    const size_t dbytes = static_cast<size_t>(dw) * static_cast<size_t>(dh) * sizeof(PIXEL_RGBA);
    std::vector<PIXEL_RGBA> src_copy;
    if (buffers_overlap(src, sbytes, dst, dbytes)) {
        src_copy.assign(src, src + spix);
        src = src_copy.data();
    }
    auto map_pt = [&](double x, double y, double& u, double& v) noexcept {
        double ww = H[6] * x + H[7] * y + H[8];
        if (std::fabs(ww) < 1e-8) ww = 1e-8;
        u = (H[0] * x + H[1] * y + H[2]) / ww;
        v = (H[3] * x + H[4] * y + H[5]) / ww;
    };
    g_pool.parallel_for(dh, 8, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            for (int x = 0; x < dw; ++x) {
                double u0, v0, ux, vx, uy, vy;
                map_pt(x, y, u0, v0);
                if (u0 < -1 || v0 < -1 || u0 > sw || v0 > sh) { dst[static_cast<size_t>(y) * dw + x] = {0, 0, 0, 0}; continue; }
                map_pt(x + 1.0, y, ux, vx);
                map_pt(x, y + 1.0, uy, vy);
                double dudx = ux - u0, dvdx = vx - v0, dudy = uy - u0, dvdy = vy - v0;
                double vxx = dudx * dudx + dudy * dudy + 1.0;
                double vxy = dudx * dvdx + dudy * dvdy;
                double vyy = dvdx * dvdx + dvdy * dvdy + 1.0;
                double det = std::max(vxx * vyy - vxy * vxy, 1e-6);
                double A = vyy / det, B = -2.0 * vxy / det, C = vxx / det;
                double rad_u = std::min(6.0, std::sqrt(vxx) * 2.0);
                double rad_v = std::min(6.0, std::sqrt(vyy) * 2.0);
                int iu0 = std::max(0, static_cast<int>(std::floor(u0 - rad_u)));
                int iu1 = std::min(sw - 1, static_cast<int>(std::ceil(u0 + rad_u)));
                int iv0 = std::max(0, static_cast<int>(std::floor(v0 - rad_v)));
                int iv1 = std::min(sh - 1, static_cast<int>(std::ceil(v0 + rad_v)));
                double sr = 0, sg = 0, sb = 0, sa = 0, swt = 0;
                for (int iv = iv0; iv <= iv1; ++iv) {
                    double dv = iv - v0;
                    for (int iu = iu0; iu <= iu1; ++iu) {
                        double du = iu - u0;
                        double q = A * du * du + B * du * dv + C * dv * dv;
                        if (q < 4.0) {
                            double wt = std::exp(-2.0 * q);
                            const PIXEL_RGBA& px = src[static_cast<size_t>(iv) * sw + iu];
                            sr += px.r * wt; sg += px.g * wt; sb += px.b * wt; sa += px.a * wt;
                            swt += wt;
                        }
                    }
                }
                if (swt > 1e-8) {
                    double inv = 1.0 / (swt * 255.0);
                    dst[static_cast<size_t>(y) * dw + x] = {
                        float_to_u8(float(sr * inv)), float_to_u8(float(sg * inv)),
                        float_to_u8(float(sb * inv)), float_to_u8(float(sa * inv))
                    };
                } else {
                    dst[static_cast<size_t>(y) * dw + x] = {0, 0, 0, 0};
                }
            }
        }
    });
    p->push_result_boolean(true);
    AU2_ABI_END(p)
}

// Each axis has at most 6 * max(input,output) + O(output) taps.
// Legacy weights retain the old float coordinates and accumulation order.
struct ResizeAxis {
    struct Tap { int index; float weight; };
    std::vector<Tap> taps;
    std::vector<int> start;
    ResizeAxis(int source, int target, bool filtered) : start(target+1) {
        taps.reserve(7*std::max(source,target));
        float scale = filtered ? std::max(1.f,float(source)/target) : 1.f;
        for (int x=0; x<target; ++x) {
            start[x] = static_cast<int>(taps.size());
            float u = (x+.5f)*source/target-.5f;
            const int radius = static_cast<int>(std::ceil(3*scale));
            int base = static_cast<int>(std::floor(u));
            double sum=0;
            for (int k=base-radius+1; k<=base+radius; ++k) {
                float weight = lanczos3((u-k)/scale);
                int idx = std::clamp(k,0,source-1);
                if (filtered && static_cast<int>(taps.size())>start[x] && taps.back().index==idx)
                    taps.back().weight += weight;
                else taps.push_back({idx,weight});
                sum += weight;
            }
            if (filtered) for (int j=start[x];j<static_cast<int>(taps.size());++j)
                taps[j].weight = static_cast<float>(taps[j].weight/sum);
        }
        start[target] = static_cast<int>(taps.size());
    }
};

static inline __m128 unpack_pixel(const PIXEL_RGBA& px) noexcept {
    static_assert(sizeof(PIXEL_RGBA)==4);
    int word;
    std::memcpy(&word,&px,sizeof(word));
    auto zero = _mm_setzero_si128();
    auto lanes = _mm_unpacklo_epi8(_mm_cvtsi32_si128(word),zero);
    return _mm_cvtepi32_ps(_mm_unpacklo_epi16(lanes,zero));
}

static inline PIXEL_RGBA pack_pixel(__m128 sum, float factor) noexcept {
    alignas(16) float channels[4];
    _mm_store_ps(channels,_mm_mul_ps(sum,_mm_set1_ps(factor)));
    return {float_to_u8(channels[0]),float_to_u8(channels[1]),float_to_u8(channels[2]),float_to_u8(channels[3])};
}

static void resize_lanczos(const PIXEL_RGBA* src, PIXEL_RGBA* dst, int sw, int sh, int dw, int dh, bool aa) {
    const ResizeAxis xs(sw,dw,aa), ys(sh,dh,aa);
    g_pool.parallel_for(dh,8,[&](int y0,int y1) {
        // Keep the existing 6x6 path bit compatible, including its rounding at half levels.
        if (!aa) {
            for (int y=y0;y<y1;++y) for (int x=0;x<dw;++x) {
                auto sum = _mm_setzero_ps();
                float total = 0;
                for (int j=ys.start[y];j<ys.start[y+1];++j) {
                    const auto& v=ys.taps[j];
                    const auto row=src+v.index*sw;
                    for (int k=xs.start[x];k<xs.start[x+1];++k) {
                        const auto& u=xs.taps[k];
                        const float wt=v.weight*u.weight;
                        total+=wt;
                        sum=_mm_add_ps(sum,_mm_mul_ps(unpack_pixel(row[u.index]),_mm_set1_ps(wt)));
                    }
                }
                dst[y*dw+x]=pack_pixel(sum,1.f/(total*255.f));
            }
            return;
        }

        // Reduce along the more strongly minified axis first. Only a scanline
        // and a small cache are live per worker, even for very wide kernels.
        const bool vertical = int64_t(sw)*dh < int64_t(sh)*dw;
        constexpr int slots = 16;
        std::array<int,slots> tag;
        tag.fill(-1);
        std::vector<__m128> cache(vertical ? 0 : slots*dw);
        std::vector<__m128> row(vertical ? sw : dw);
        auto horizontal = [&](int x, auto read) {
            auto sum = _mm_setzero_ps();
            for(int k=xs.start[x];k<xs.start[x+1];++k) {
                const auto& u=xs.taps[k];
                sum=_mm_add_ps(sum,_mm_mul_ps(read(u.index),_mm_set1_ps(u.weight)));
            }
            return sum;
        };
        for (int y=y0;y<y1;++y) {
            std::fill(row.begin(),row.end(),_mm_setzero_ps());
            for(int j=ys.start[y];j<ys.start[y+1];++j) {
                const auto& v=ys.taps[j];
                const auto line=src+v.index*sw;
                const auto weight=_mm_set1_ps(v.weight);
                if (vertical) {
                    for(int x=0;x<sw;++x)
                        row[x]=_mm_add_ps(row[x],_mm_mul_ps(unpack_pixel(line[x]),weight));
                } else {
                    const int slot=v.index%slots;
                    auto tmp=cache.data()+slot*dw;
                    if(tag[slot]!=v.index) {
                        for(int x=0;x<dw;++x)
                            tmp[x]=horizontal(x,[&](int u){return unpack_pixel(line[u]);});
                        tag[slot]=v.index;
                    }
                    for(int x=0;x<dw;++x)
                        row[x]=_mm_add_ps(row[x],_mm_mul_ps(tmp[x],weight));
                }
            }
            for(int x=0;x<dw;++x) {
                auto sum=vertical ? horizontal(x,[&](int u){return row[u];}) : row[x];
                dst[y*dw+x]=pack_pixel(sum,1.f/255.f);
            }
        }
    });
}

void mod_lanczos3_resize_rgba(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* src = static_cast<const PIXEL_RGBA*>(p->get_param_data(0));
    auto* dst = static_cast<PIXEL_RGBA*>(p->get_param_data(1));
    int sw = param_int(p, 2, 0), sh = param_int(p, 3, 0);
    int dw = param_int(p, 4, 0), dh = param_int(p, 5, 0);
    if (!validate_image_ptr_dims(src, sw, sh) || !validate_image_ptr_dims(dst, dw, dh)) {
        p->set_error("gfxlib: invalid Lanczos3 resize buffers"); return;
    }
    const bool antialias = param_bool(p,6,false);
    const auto from=reinterpret_cast<uintptr_t>(src), to=reinterpret_cast<uintptr_t>(dst);
    const bool overlap = from<=to ? to-from < size_t(sw)*sh*sizeof(*src) : from-to < size_t(dw)*dh*sizeof(*dst);
    std::vector<PIXEL_RGBA> copy;
    if (overlap) {
        copy.assign(src,src+size_t(sw)*sh);
        src=copy.data();
    }
    resize_lanczos(src,dst,sw,sh,dw,dh,antialias);
    p->push_result_boolean(true);
    AU2_ABI_END(p)
}

void mod_edt_exact(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* src = static_cast<const PIXEL_RGBA*>(p->get_param_data(0));
    int w = param_int(p, 1, 0), h = param_int(p, 2, 0);
    int thresh = std::clamp(param_int(p, 3, 128), 1, 255);
    if (!validate_image_ptr_dims(src, w, h)) { p->set_error("gfxlib: invalid image for edt_exact"); return; }

    size_t n = static_cast<size_t>(w) * h;
    std::vector<double> out_sq(n, EDT_INF_SQ), in_sq(n, EDT_INF_SQ);
    for (size_t i = 0; i < n; ++i) {
        if (src[i].a >= thresh) out_sq[i] = 0.0;
        else in_sq[i] = 0.0;
    }
    edt_2d_sq(out_sq, w, h);
    edt_2d_sq(in_sq, w, h);

    auto res = std::make_shared<EDTFieldResource>();
    res->width = w; res->height = h;
    res->sdf.resize(n);
    for (size_t i = 0; i < n; ++i) {
        double do_ = (out_sq[i] < EDT_INF_SQ * 0.5) ? std::sqrt(out_sq[i]) : static_cast<double>(w + h);
        double di_ = (in_sq[i]  < EDT_INF_SQ * 0.5) ? std::sqrt(in_sq[i])  : static_cast<double>(w + h);
        res->sdf[i] = static_cast<float>(do_ - di_);
    }
    auto hnd = g_handles.insert(HandleKind::EDTField, res);
    p->push_result_double(hnd.to_double());
    AU2_ABI_END(p)
}

void mod_sdf_sample(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto sdf = g_handles.get<EDTFieldResource>(param_dbl(p, 0, -1.0), HandleKind::EDTField);
    if (!sdf) { p->set_error("gfxlib: invalid EDTField handle"); return; }
    std::lock_guard<std::mutex> lk(sdf->mtx);
    float d, nx, ny;
    sdf->sample(static_cast<float>(param_dbl(p, 1, 0.0)), static_cast<float>(param_dbl(p, 2, 0.0)), d, nx, ny);
    p->push_result_double(d);
    p->push_result_double(nx);
    p->push_result_double(ny);
    AU2_ABI_END(p)
}

void mod_dither_ostromoukhov(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* data = static_cast<PIXEL_RGBA*>(p->get_param_data(0));
    int w = param_int(p, 1, 0), h = param_int(p, 2, 0);
    int levels = std::clamp(param_int(p, 3, 2), 2, 64);
    if (!validate_image_ptr_dims(data, w, h)) { p->set_error("gfxlib: invalid image for dither"); return; }

    struct OstroW { float d1, d2, d3; };
    static const std::array<OstroW, 256> kOstroLut = []() {
        struct KeyEntry { int lvl; float a1, a2, a3; };
        constexpr KeyEntry keys[] = {
            {   0,   13.0f,    0.0f,    5.0f },
            {   1,   13.0f,    0.0f,    5.0f },
            {   2,   21.0f,    0.0f,   10.0f },
            {   3,    7.0f,    0.0f,    4.0f },
            {   4,    8.0f,    0.0f,    5.0f },
            {  10,   47.0f,    3.0f,   28.0f },
            {  22,   23.0f,    3.0f,   13.0f },
            {  32,   15.0f,    3.0f,    8.0f },
            {  44,   22.0f,    9.0f,   11.0f },
            {  64,   25.0f,   12.0f,   12.0f },
            {  72,   42.0f,   17.0f,   13.0f },
            {  77,   35.0f,   14.0f,    9.0f },
            {  85,   71.0f,   21.0f,    8.0f },
            {  95,   18.0f,    9.0f,    4.0f },
            { 102,   17.0f,   10.0f,    5.0f },
            { 107,   14.0f,    9.0f,    6.0f },
            { 112,   11.0f,    7.0f,    5.0f },
            { 127, 7025.0f, 2939.0f, 1081.0f },
        };
        constexpr size_t nkeys = sizeof(keys) / sizeof(keys[0]);
        std::array<OstroW, 256> lut{};
        for (int i = 0; i <= 127; ++i) {
            size_t seg = 0;
            while (seg + 1 < nkeys && keys[seg + 1].lvl < i) ++seg;
            const auto& k0 = keys[seg];
            const auto& k1 = keys[std::min(seg + 1, nkeys - 1)];
            float s0 = k0.a1 + k0.a2 + k0.a3;
            float s1 = k1.a1 + k1.a2 + k1.a3;
            float t = (k1.lvl > k0.lvl) ? static_cast<float>(i - k0.lvl) / static_cast<float>(k1.lvl - k0.lvl) : 0.0f;
            float d1 = (k0.a1 / s0) * (1.0f - t) + (k1.a1 / s1) * t;
            float d2 = (k0.a2 / s0) * (1.0f - t) + (k1.a2 / s1) * t;
            float d3 = 1.0f - d1 - d2;
            lut[static_cast<size_t>(i)]       = { d1, d2, d3 };
            lut[static_cast<size_t>(255 - i)] = { d1, d2, d3 };
        }
        return lut;
    }();

    const size_t npix = static_cast<size_t>(w) * h;
    std::vector<float> buf_r(npix), buf_g(npix), buf_b(npix);
    for (size_t i = 0; i < npix; ++i) {
        buf_r[i] = data[i].r; buf_g[i] = data[i].g; buf_b[i] = data[i].b;
    }
    const float step = 255.0f / (levels - 1);
    for (int y = 0; y < h; ++y) {
        const bool rev = (y & 1) != 0;
        const int dir = rev ? -1 : 1;
        for (int xi = 0; xi < w; ++xi) {
            const int x = rev ? (w - 1 - xi) : xi;
            const size_t id = static_cast<size_t>(y) * w + x;
            auto proc = [&](std::vector<float>& ch, uint8_t orig_u8) noexcept -> uint8_t {
                int lut_idx = orig_u8;
                if (levels > 2) {
                    float q = orig_u8 / step;
                    float frac = q - std::floor(q);
                    lut_idx = std::clamp(static_cast<int>(std::lround(frac * 255.0f)), 0, 255);
                }
                const OstroW& ow = kOstroLut[static_cast<size_t>(lut_idx)];
                float old_v = ch[id];
                float new_v = std::clamp(std::round(old_v / step) * step, 0.0f, 255.0f);
                float err = old_v - new_v;
                if (x + dir >= 0 && x + dir < w) ch[id + dir] += err * ow.d1;
                if (y + 1 < h) {
                    if (x - dir >= 0 && x - dir < w) ch[id + w - dir] += err * ow.d2;
                    ch[id + w] += err * ow.d3;
                }
                return static_cast<uint8_t>(new_v + 0.5f);
            };
            data[id].r = proc(buf_r, data[id].r);
            data[id].g = proc(buf_g, data[id].g);
            data[id].b = proc(buf_b, data[id].b);
        }
    }
    p->push_result_boolean(true);
    AU2_ABI_END(p)
}

}
