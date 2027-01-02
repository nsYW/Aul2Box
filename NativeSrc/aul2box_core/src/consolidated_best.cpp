#include "aul2box_common.hpp"
#include "phys2d_internal.hpp"
#include <initguid.h>
#include <objbase.h>
#include <wincodec.h>
#include <emmintrin.h>

#include <cwctype>
#include <map>
#include <unordered_map>

namespace sgfx {

namespace {

// SSE2/Scalar Fallbacks for Consolidated + Frontier SIMD Kernels

static void sse2_pixel_sort_luma_mask(const uint8_t* rgba_bytes, size_t n,
                                      float lo_lum, float hi_lum, bool write_luma_key,
                                      uint8_t* mask_out, uint16_t* key_out) noexcept {
    constexpr float cR = 0.2126f / 255.0f;
    constexpr float cG = 0.7152f / 255.0f;
    constexpr float cB = 0.0722f / 255.0f;
    for (size_t i = 0; i < n; ++i) {
        const uint8_t* p = rgba_bytes + i * 4;
        float lum = ((cR * static_cast<float>(p[0])) + (cG * static_cast<float>(p[1]))) + (cB * static_cast<float>(p[2]));
        mask_out[i] = (p[3] > 0 && lum >= lo_lum && lum <= hi_lum) ? 1 : 0;
        if (write_luma_key) {
            float scaled = std::clamp(lum * 65535.0f, 0.0f, 65535.0f);
            key_out[i] = static_cast<uint16_t>(static_cast<int>(scaled + 0.5f));
        }
    }
}

static void sse2_pixel_sort_oklab_keys(const uint8_t* rgba_bytes, size_t n, const float* srgb_to_lin,
                                       bool is_lightness, uint16_t* key_out) noexcept {
    for (size_t i = 0; i < n; ++i) {
        const uint8_t* p = rgba_bytes + i * 4;
        float r = srgb_to_lin[p[0]];
        float g = srgb_to_lin[p[1]];
        float b = srgb_to_lin[p[2]];
        float l = 0.4122214708f * r + 0.5363325363f * g + 0.0514459929f * b;
        float m = 0.2119034982f * r + 0.6806995451f * g + 0.1073969566f * b;
        float s = 0.0883024619f * r + 0.2817188376f * g + 0.6299787005f * b;
        float l_ = (l > 0.0f) ? std::cbrtf(l) : 0.0f;
        float m_ = (m > 0.0f) ? std::cbrtf(m) : 0.0f;
        float s_ = (s > 0.0f) ? std::cbrtf(s) : 0.0f;
        float val = 0.0f;
        if (is_lightness) {
            float L = 0.2104542553f * l_ + 0.7936177850f * m_ - 0.0040720468f * s_;
            val = L * 65535.0f;
        } else {
            float A = 1.9779984951f * l_ - 2.4285922050f * m_ + 0.4505937099f * s_;
            float B = 0.0259040371f * l_ + 0.7827717662f * m_ - 0.8086757660f * s_;
            val = std::sqrt(A * A + B * B) * (65535.0f / 0.4f);
        }
        int iv = static_cast<int>(val + 0.5f);
        key_out[i] = static_cast<uint16_t>(iv < 0 ? 0 : (iv > 65535 ? 65535 : iv));
    }
}

static void sse2_resize_vert_accum(float* dst_row, const float* src_row, int floats, float w) noexcept {
    __m128 vw = _mm_set1_ps(w);
    int f = 0;
    for (; f + 4 <= floats; f += 4) {
        __m128 a = _mm_loadu_ps(dst_row + f);
        __m128 b = _mm_loadu_ps(src_row + f);
        _mm_storeu_ps(dst_row + f, _mm_add_ps(a, _mm_mul_ps(b, vw)));
    }
    for (; f < floats; ++f) dst_row[f] += src_row[f] * w;
}

static void sse2_pga_batch_transform(const float m8[8], const float* in_xyz, float* out_xyz, int count) noexcept {
    const float s = m8[0], a1 = m8[1], a2 = m8[2], a3 = m8[3];
    const float b1 = m8[4], b2 = m8[5], b3 = m8[6], p  = m8[7];
    const float tx = 2.0f * (a2 * b3 - a3 * b2 - s * b1 - p * a1);
    const float ty = 2.0f * (a3 * b1 - a1 * b3 - s * b2 - p * a2);
    const float tz = 2.0f * (a1 * b2 - a2 * b1 - s * b3 - p * a3);

    for (int i = 0; i < count; ++i) {
        float x = in_xyz[i * 3 + 0];
        float y = in_xyz[i * 3 + 1];
        float z = in_xyz[i * 3 + 2];
        float ux = a2 * z - a3 * y - s * x;
        float uy = a3 * x - a1 * z - s * y;
        float uz = a1 * y - a2 * x - s * z;
        out_xyz[i * 3 + 0] = x + 2.0f * (a2 * uz - a3 * uy) + tx;
        out_xyz[i * 3 + 1] = y + 2.0f * (a3 * ux - a1 * uz) + ty;
        out_xyz[i * 3 + 2] = z + 2.0f * (a1 * uy - a2 * ux) + tz;
    }
}

static void sse2_mpm_polar_jelly_batch(const float* f00, const float* f01, const float* f10, const float* f11,
                                       int n, float mu0, float lam0, float stress_scale,
                                       float* s00, float* s01, float* s10, float* s11) noexcept {
    for (int i = 0; i < n; ++i) {
        float a = f00[i], b = f01[i], c = f10[i], d = f11[i];
        float x = a + d, y = c - b, d2 = x * x + y * y;
        float cr = 1.0f, sr = 0.0f;
        if (d2 > 1e-20f) {
            float inv = 1.0f / std::sqrt(d2);
            cr = x * inv;
            sr = y * inv;
        }
        float d00 = a - cr, d01 = b + sr, d10 = c - sr, d11 = d - cr;
        float J = a * d - b * c;
        float pres = lam0 * (J - 1.0f) * J;
        s00[i] = stress_scale * (2.0f * mu0 * (d00 * a + d01 * b) + pres);
        s01[i] = stress_scale * (2.0f * mu0 * (d00 * c + d01 * d));
        s10[i] = stress_scale * (2.0f * mu0 * (d10 * a + d11 * b));
        s11[i] = stress_scale * (2.0f * mu0 * (d10 * c + d11 * d) + pres);
    }
}

// 1. Unified Hardened GDI Glyph Extractor + Earcut Wrapper

struct Vec2d {
    double x = 0.0;
    double y = 0.0;
};

static inline double fixed_to_dbl(FIXED f) noexcept {
    return static_cast<double>(f.value) + static_cast<double>(f.fract) / 65536.0;
}

static std::vector<uint32_t> decode_utf8_codepoints(const char* s) {
    std::vector<uint32_t> out;
    if (!s || !*s) return out;
    const auto* u = reinterpret_cast<const uint8_t*>(s);
    size_t i = 0;
    while (u[i] != 0 && out.size() < 256) {
        if (u[i] < 0x80) {
            out.push_back(u[i]);
            i += 1;
        } else if ((u[i] & 0xE0) == 0xC0 && u[i + 1]) {
            out.push_back(((u[i] & 0x1Fu) << 6) | (u[i + 1] & 0x3Fu));
            i += 2;
        } else if ((u[i] & 0xF0) == 0xE0 && u[i + 1] && u[i + 2]) {
            out.push_back(((u[i] & 0x0Fu) << 12) | ((u[i + 1] & 0x3Fu) << 6) | (u[i + 2] & 0x3Fu));
            i += 3;
        } else if ((u[i] & 0xF8) == 0xF0 && u[i + 1] && u[i + 2] && u[i + 3]) {
            out.push_back(((u[i] & 0x07u) << 18) | ((u[i + 1] & 0x3Fu) << 12) |
                          ((u[i + 2] & 0x3Fu) << 6) | (u[i + 3] & 0x3Fu));
            i += 4;
        } else {
            out.push_back(u[i]);
            i += 1;
        }
    }
    return out;
}

static void wang_quad(Vec2d p0, Vec2d p1, Vec2d p2, double tol, std::vector<Vec2d>& out) {
    double dev = std::hypot(p0.x - 2.0 * p1.x + p2.x, p0.y - 2.0 * p1.y + p2.y);
    int n = 1;
    if (tol > 1e-9 && dev > 0.0) {
        n = std::clamp(static_cast<int>(std::ceil(std::sqrt(dev / (8.0 * tol)))), 1, 64);
    }
    for (int i = 1; i <= n; ++i) {
        double t = static_cast<double>(i) / n;
        double u = 1.0 - t;
        Vec2d q{
            u * u * p0.x + 2.0 * u * t * p1.x + t * t * p2.x,
            u * u * p0.y + 2.0 * u * t * p1.y + t * t * p2.y
        };
        if (out.empty() || std::hypot(q.x - out.back().x, q.y - out.back().y) > 1e-6) {
            out.push_back(q);
        }
    }
}

static void wang_cubic(Vec2d p0, Vec2d p1, Vec2d p2, Vec2d p3, double tol, std::vector<Vec2d>& out) {
    double d1 = std::hypot(p0.x - 2.0 * p1.x + p2.x, p0.y - 2.0 * p1.y + p2.y);
    double d2 = std::hypot(p1.x - 2.0 * p2.x + p3.x, p1.y - 2.0 * p2.y + p3.y);
    double m = std::max(d1, d2);
    int n = 1;
    if (tol > 1e-9 && m > 0.0) {
        n = std::clamp(static_cast<int>(std::ceil(std::sqrt((0.75 * m) / tol))), 1, 64);
    }
    for (int i = 1; i <= n; ++i) {
        double t = static_cast<double>(i) / n;
        double u = 1.0 - t;
        double u2 = u * u, t2 = t * t;
        Vec2d q{
            u2 * u * p0.x + 3.0 * u2 * t * p1.x + 3.0 * u * t2 * p2.x + t2 * t * p3.x,
            u2 * u * p0.y + 3.0 * u2 * t * p1.y + 3.0 * u * t2 * p2.y + t2 * t * p3.y
        };
        if (out.empty() || std::hypot(q.x - out.back().x, q.y - out.back().y) > 1e-6) {
            out.push_back(q);
        }
    }
}

static double ring_abs_area(const std::vector<Vec2d>& ring) noexcept {
    double s = 0.0;
    size_t n = ring.size();
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        s += (ring[j].x + ring[i].x) * (ring[j].y - ring[i].y);
    }
    return 0.5 * std::fabs(s);
}

static bool pt_in_ring(Vec2d pt, const std::vector<Vec2d>& ring) noexcept {
    bool inside = false;
    size_t n = ring.size();
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        double yi = ring[i].y, yj = ring[j].y;
        if (((yi > pt.y) != (yj > pt.y)) &&
            (pt.x < (ring[j].x - ring[i].x) * (pt.y - yi) / ((yj - yi) + 1e-30) + ring[i].x)) {
            inside = !inside;
        }
    }
    return inside;
}

struct GlyphExtractData {
    double width = 0.0;
    double height = 0.0;
    double x = 0.0;
    double y = 0.0;
    double boxw = 0.0;
    double boxh = 0.0;
    std::vector<std::vector<double>> contours_xy;
    std::vector<int> contour_sizes;
    std::vector<double> flat_points;
    std::vector<double> vertices;
    std::vector<int> indices;
};

struct GlyphContoursRef {
    std::shared_ptr<GlyphExtractData> data;
};

static void glyph_contours_gc(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    delete static_cast<GlyphContoursRef*>(p ? p->userdata : nullptr);
    AU2_ABI_END(p)
}

static void glyph_contours_len(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* r = static_cast<GlyphContoursRef*>(p ? p->userdata : nullptr);
    p->push_result_int((r && r->data) ? static_cast<int>(r->data->contours_xy.size()) : 0);
    AU2_ABI_END(p)
}

static void glyph_contours_index(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* r = static_cast<GlyphContoursRef*>(p ? p->userdata : nullptr);
    if (!r || !r->data || p->get_param_num() < 2) return;
    int idx = p->get_param_int(1) - 1;
    if (idx >= 0 && idx < static_cast<int>(r->data->contours_xy.size())) {
        auto& c = r->data->contours_xy[static_cast<size_t>(idx)];
        p->push_result_array_double(c.empty() ? nullptr : c.data(), static_cast<int>(c.size()));
    }
    AU2_ABI_END(p)
}

static META_METHOD_FUNCTION g_glyph_contours_meta[] = {
    { "__index", glyph_contours_index },
    { "__len",   glyph_contours_len },
    { "__gc",    glyph_contours_gc },
    { nullptr,   nullptr }
};

struct GlyphExtractHolder {
    std::shared_ptr<GlyphExtractData> data;
};

static void glyph_extract_gc(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    delete static_cast<GlyphExtractHolder*>(p ? p->userdata : nullptr);
    AU2_ABI_END(p)
}

static void glyph_extract_len(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* h = static_cast<GlyphExtractHolder*>(p ? p->userdata : nullptr);
    p->push_result_int((h && h->data) ? static_cast<int>(h->data->contours_xy.size()) : 0);
    AU2_ABI_END(p)
}

static void glyph_extract_index(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* h = static_cast<GlyphExtractHolder*>(p ? p->userdata : nullptr);
    if (!h || !h->data || p->get_param_num() < 2) return;
    auto& d = *h->data;
    const char* key = p->get_param_string ? p->get_param_string(1) : nullptr;
    if (!key) return;
    if (std::strcmp(key, "num_contours") == 0) {
        p->push_result_int(static_cast<int>(d.contours_xy.size()));
    } else if (std::strcmp(key, "contours") == 0) {
        if (host_has_meta_table(p)) {
            p->push_result_meta_table(g_glyph_contours_meta, new GlyphContoursRef{ h->data });
        } else {
            p->push_result_array_double(d.flat_points.empty() ? nullptr : d.flat_points.data(),
                                        static_cast<int>(d.flat_points.size()));
        }
    } else if (std::strcmp(key, "contour_sizes") == 0) {
        p->push_result_array_int(d.contour_sizes.empty() ? nullptr : d.contour_sizes.data(),
                                 static_cast<int>(d.contour_sizes.size()));
    } else if (std::strcmp(key, "flat_points") == 0) {
        p->push_result_array_double(d.flat_points.empty() ? nullptr : d.flat_points.data(),
                                    static_cast<int>(d.flat_points.size()));
    } else if (std::strcmp(key, "width") == 0) {
        p->push_result_double(d.width);
    } else if (std::strcmp(key, "height") == 0) {
        p->push_result_double(d.height);
    } else if (std::strcmp(key, "x") == 0) {
        p->push_result_double(d.x);
    } else if (std::strcmp(key, "y") == 0) {
        p->push_result_double(d.y);
    } else if (std::strcmp(key, "boxw") == 0) {
        p->push_result_double(d.boxw);
    } else if (std::strcmp(key, "boxh") == 0) {
        p->push_result_double(d.boxh);
    } else if (std::strcmp(key, "vertices") == 0) {
        p->push_result_array_double(d.vertices.empty() ? nullptr : d.vertices.data(),
                                    static_cast<int>(d.vertices.size()));
    } else if (std::strcmp(key, "indices") == 0) {
        p->push_result_array_int(d.indices.empty() ? nullptr : d.indices.data(),
                                 static_cast<int>(d.indices.size()));
    } else if (std::strcmp(key, "num_triangles") == 0) {
        p->push_result_int(static_cast<int>(d.indices.size() / 3));
    }
    AU2_ABI_END(p)
}

static META_METHOD_FUNCTION g_glyph_extract_meta[] = {
    { "__index", glyph_extract_index },
    { "__len",   glyph_extract_len },
    { "__gc",    glyph_extract_gc },
    { nullptr,   nullptr }
};

static void triangulate_rings_with_holes(const std::vector<std::vector<Vec2d>>& rings,
                                         std::vector<double>& out_verts,
                                         std::vector<int>& out_indices) {
    const size_t nc = rings.size();
    if (nc == 0) return;

    std::vector<int> base_v(nc, 0);
    for (size_t c = 0; c < nc; ++c) {
        base_v[c] = static_cast<int>(out_verts.size() / 2);
        for (const auto& pt : rings[c]) {
            out_verts.push_back(pt.x);
            out_verts.push_back(pt.y);
        }
    }

    std::vector<double> areas(nc, 0.0);
    for (size_t c = 0; c < nc; ++c) areas[c] = ring_abs_area(rings[c]);

    std::vector<int> parent(nc, -1);
    std::vector<int> depth(nc, 0);
    for (size_t c = 0; c < nc; ++c) {
        if (rings[c].size() < 3) continue;
        Vec2d probe = rings[c][0];
        double best_area = 1e300;
        int best_parent = -1;
        int d = 0;
        for (size_t o = 0; o < nc; ++o) {
            if (o == c || rings[o].size() < 3) continue;
            if (areas[o] > areas[c] && pt_in_ring(probe, rings[o])) {
                ++d;
                if (areas[o] < best_area) {
                    best_area = areas[o];
                    best_parent = static_cast<int>(o);
                }
            }
        }
        depth[c] = d;
        parent[c] = best_parent;
    }

    for (size_t outer = 0; outer < nc; ++outer) {
        if (rings[outer].size() < 3 || (depth[outer] & 1) != 0) continue;

        std::vector<double> outer_xy;
        std::vector<int> local_to_global;
        outer_xy.reserve(rings[outer].size() * 2);
        for (size_t k = 0; k < rings[outer].size(); ++k) {
            outer_xy.push_back(rings[outer][k].x);
            outer_xy.push_back(rings[outer][k].y);
            local_to_global.push_back(base_v[outer] + static_cast<int>(k));
        }

        std::vector<std::vector<double>> holes_xy;
        for (size_t h = 0; h < nc; ++h) {
            if (rings[h].size() < 3) continue;
            if ((depth[h] & 1) == 1 && parent[h] == static_cast<int>(outer)) {
                std::vector<double> hxy;
                hxy.reserve(rings[h].size() * 2);
                for (size_t k = 0; k < rings[h].size(); ++k) {
                    hxy.push_back(rings[h][k].x);
                    hxy.push_back(rings[h][k].y);
                    local_to_global.push_back(base_v[h] + static_cast<int>(k));
                }
                holes_xy.push_back(std::move(hxy));
            }
        }

        auto tris = earcut_triangulate_2d(outer_xy, holes_xy);
        for (int li : tris) {
            if (li >= 0 && li < static_cast<int>(local_to_global.size())) {
                out_indices.push_back(local_to_global[static_cast<size_t>(li)]);
            }
        }
    }
}

// 2. Hardened 2D Rigid-Body Physics Engine (shared via phys2d_internal.hpp)

// 3. Hardened Pixel Sorter (AVX2 + 2-Pass 16-bit Radix Sort)

struct SortElem {
    uint16_t key;
    uint16_t pad;
    uint32_t rgba;
};

static const float* get_srgb_lut_256() noexcept {
    static float lut[256];
    static bool init = []() noexcept {
        for (int i = 0; i < 256; ++i) lut[i] = srgb_to_linear_f(i / 255.0f);
        return true;
    }();
    (void)init;
    return lut;
}

static void sort_span_16(SortElem* data, size_t len, std::vector<SortElem>& scratch, bool reverse) {
    if (len <= 1) return;
    if (len <= 32) {
        for (size_t i = 1; i < len; ++i) {
            SortElem cur = data[i];
            size_t j = i;
            while (j > 0 && data[j - 1].key > cur.key) { data[j] = data[j - 1]; --j; }
            data[j] = cur;
        }
    } else if (len <= 256) {
        std::stable_sort(data, data + len, [](const SortElem& a, const SortElem& b) { return a.key < b.key; });
    } else {
        if (scratch.size() < len) scratch.resize(len);
        uint32_t c0[256] = {}, c1[256] = {};
        for (size_t i = 0; i < len; ++i) {
            c0[data[i].key & 0xFFu]++;
            c1[data[i].key >> 8]++;
        }
        uint32_t o0[256], o1[256], s0 = 0, s1 = 0;
        for (int b = 0; b < 256; ++b) { o0[b] = s0; s0 += c0[b]; o1[b] = s1; s1 += c1[b]; }
        for (size_t i = 0; i < len; ++i) scratch[o0[data[i].key & 0xFFu]++] = data[i];
        for (size_t i = 0; i < len; ++i) data[o1[scratch[i].key >> 8]++] = scratch[i];
    }
    if (reverse) std::reverse(data, data + len);
}

static void compute_sort_mask_keys(const PIXEL_RGBA* src, size_t n, float lo, float hi, int mode,
                                   uint8_t* mask, uint16_t* keys) {
    const auto& simd = active_simd();
    simd.pixel_sort_luma_mask(reinterpret_cast<const uint8_t*>(src), n, lo, hi, mode == 0, mask, keys);
    if (mode == 0) return;
    if (mode == 1 || mode == 7) {
        simd.pixel_sort_oklab_keys(reinterpret_cast<const uint8_t*>(src), n, get_srgb_lut_256(), mode == 1, keys);
    } else if (mode == 2) {
        for (size_t i = 0; i < n; ++i) {
            int r = src[i].r, g = src[i].g, b = src[i].b;
            int mx = std::max({r, g, b}), mn = std::min({r, g, b}), d = mx - mn;
            float h = 0.0f;
            if (d > 0) {
                if (mx == r) h = float(g - b) / d + (g < b ? 6.0f : 0.0f);
                else if (mx == g) h = float(b - r) / d + 2.0f;
                else h = float(r - g) / d + 4.0f;
                h *= (1.0f / 6.0f);
            }
            keys[i] = static_cast<uint16_t>(std::clamp(int(h * 65535.0f + 0.5f), 0, 65535));
        }
    } else if (mode == 3) {
        for (size_t i = 0; i < n; ++i) {
            int r = src[i].r, g = src[i].g, b = src[i].b;
            int mx = std::max({r, g, b}), mn = std::min({r, g, b});
            float sat = (mx > 0) ? (float(mx - mn) / mx) : 0.0f;
            keys[i] = static_cast<uint16_t>(std::clamp(int(sat * 65535.0f + 0.5f), 0, 65535));
        }
    } else if (mode == 4) {
        for (size_t i = 0; i < n; ++i) keys[i] = static_cast<uint16_t>(src[i].r * 257u);
    } else if (mode == 5) {
        for (size_t i = 0; i < n; ++i) keys[i] = static_cast<uint16_t>(src[i].g * 257u);
    } else {
        for (size_t i = 0; i < n; ++i) keys[i] = static_cast<uint16_t>(src[i].b * 257u);
    }
}

// 4. Hardened Polyphase Resize (Lanczos-4 / Bicubic / Area / Bilinear / Nearest)

struct PolyTap {
    int start = 0;
    int count = 0;
    int offset = 0;
};

static double resize_kernel(double x, int interp) noexcept {
    x = std::fabs(x);
    if (interp == 1) return (x < 1.0) ? (1.0 - x) : 0.0;
    if (interp == 2) {
        if (x < 1.0) return (1.5 * x - 2.5) * x * x + 1.0;
        if (x < 2.0) return ((-0.5 * x + 2.5) * x - 4.0) * x + 2.0;
        return 0.0;
    }
    if (interp == 3) return (x < 0.5) ? 1.0 : 0.0;
    // Lanczos-4
    if (x < 1e-8) return 1.0;
    if (x >= 4.0) return 0.0;
    double px = PI_D * x;
    return (std::sin(px) / px) * (std::sin(px * 0.25) / (px * 0.25));
}

static void build_polyphase_table(int src_n, int dst_n, int interp,
                                  std::vector<PolyTap>& taps, std::vector<float>& weights) {
    taps.resize(static_cast<size_t>(dst_n));
    weights.clear();
    const double scale = static_cast<double>(src_n) / dst_n;
    const double base_r = (interp == 1) ? 1.0 : ((interp == 2) ? 2.0 : ((interp == 3) ? 0.5 : 4.0));
    const double support = (scale > 1.0) ? (base_r * scale) : base_r;
    const double inv_scale = (scale > 1.0) ? (1.0 / scale) : 1.0;

    for (int i = 0; i < dst_n; ++i) {
        double center = (i + 0.5) * scale - 0.5;
        int left = std::max(0, static_cast<int>(std::floor(center - support)));
        int right = std::min(src_n - 1, static_cast<int>(std::ceil(center + support)));
        PolyTap t;
        t.start = left;
        t.offset = static_cast<int>(weights.size());
        double sum = 0.0;
        for (int s = left; s <= right; ++s) {
            double w = resize_kernel((s - center) * inv_scale, interp);
            weights.push_back(static_cast<float>(w));
            sum += w;
        }
        t.count = right - left + 1;
        if (std::fabs(sum) > 1e-8) {
            float inv = static_cast<float>(1.0 / sum);
            for (int k = 0; k < t.count; ++k) weights[static_cast<size_t>(t.offset + k)] *= inv;
        } else if (t.count > 0) {
            weights[static_cast<size_t>(t.offset)] = 1.0f;
            for (int k = 1; k < t.count; ++k) weights[static_cast<size_t>(t.offset + k)] = 0.0f;
        }
        taps[static_cast<size_t>(i)] = t;
    }
}

static void resize_rgba_polyphase(const PIXEL_RGBA* src, int sw, int sh,
                                  PIXEL_RGBA* dst, int dw, int dh, int interp) {
    std::vector<PIXEL_RGBA> copy_src;
    const uintptr_t s_lo = reinterpret_cast<uintptr_t>(src);
    const uintptr_t s_hi = s_lo + static_cast<size_t>(sw) * static_cast<size_t>(sh) * sizeof(PIXEL_RGBA);
    const uintptr_t d_lo = reinterpret_cast<uintptr_t>(dst);
    const uintptr_t d_hi = d_lo + static_cast<size_t>(dw) * static_cast<size_t>(dh) * sizeof(PIXEL_RGBA);
    if (s_lo < d_hi && d_lo < s_hi) {
        copy_src.assign(src, src + static_cast<size_t>(sw) * static_cast<size_t>(sh));
        src = copy_src.data();
    }

    if (interp == 0) {
        g_pool.parallel_for(dh, 16, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                int sy = std::clamp(static_cast<int>((y + 0.5) * sh / dh), 0, sh - 1);
                const PIXEL_RGBA* sr = src + static_cast<size_t>(sy) * sw;
                PIXEL_RGBA* dr = dst + static_cast<size_t>(y) * dw;
                for (int x = 0; x < dw; ++x) {
                    int sx = std::clamp(static_cast<int>((x + 0.5) * sw / dw), 0, sw - 1);
                    dr[x] = sr[sx];
                }
            }
        });
        return;
    }

    std::vector<PolyTap> h_taps, v_taps;
    std::vector<float> h_w, v_w;
    build_polyphase_table(sw, dw, interp, h_taps, h_w);
    build_polyphase_table(sh, dh, interp, v_taps, v_w);

    const bool horiz_first = (static_cast<uint64_t>(sh) * static_cast<uint64_t>(dw) <=
                              static_cast<uint64_t>(sw) * static_cast<uint64_t>(dh));
    if (horiz_first) {
        std::vector<float> tmp(static_cast<size_t>(sh) * dw * 4u, 0.0f);
        g_pool.parallel_for(sh, 8, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                const PIXEL_RGBA* sr = src + static_cast<size_t>(y) * sw;
                float* tr = tmp.data() + static_cast<size_t>(y) * dw * 4u;
                for (int x = 0; x < dw; ++x) {
                    const auto& tp = h_taps[static_cast<size_t>(x)];
                    const float* w = h_w.data() + tp.offset;
                    float r = 0.0f, g = 0.0f, b = 0.0f, a = 0.0f;
                    for (int k = 0; k < tp.count; ++k) {
                        const PIXEL_RGBA& px = sr[tp.start + k];
                        float wk = w[k];
                        float af = px.a * (1.0f / 255.0f);
                        r += wk * (px.r * af);
                        g += wk * (px.g * af);
                        b += wk * (px.b * af);
                        a += wk * af;
                    }
                    tr[x * 4 + 0] = r; tr[x * 4 + 1] = g; tr[x * 4 + 2] = b; tr[x * 4 + 3] = a;
                }
            }
        });

        const auto accum_fn = active_simd().resize_vert_accum;
        const int row_floats = dw * 4;
        g_pool.parallel_for(dh, 8, [&](int y0, int y1) {
            std::vector<float> acc(static_cast<size_t>(row_floats));
            for (int y = y0; y < y1; ++y) {
                std::fill(acc.begin(), acc.end(), 0.0f);
                const auto& tp = v_taps[static_cast<size_t>(y)];
                const float* w = v_w.data() + tp.offset;
                for (int k = 0; k < tp.count; ++k) {
                    accum_fn(acc.data(), tmp.data() + static_cast<size_t>(tp.start + k) * row_floats, row_floats, w[k]);
                }
                PIXEL_RGBA* dr = dst + static_cast<size_t>(y) * dw;
                for (int x = 0; x < dw; ++x) {
                    float a = std::clamp(acc[x * 4 + 3], 0.0f, 1.0f);
                    if (a <= 1e-4f) {
                        dr[x] = {0, 0, 0, 0};
                    } else {
                        float inv_a = 1.0f / a;
                        dr[x].r = static_cast<uint8_t>(std::clamp(acc[x * 4 + 0] * inv_a + 0.5f, 0.0f, 255.0f));
                        dr[x].g = static_cast<uint8_t>(std::clamp(acc[x * 4 + 1] * inv_a + 0.5f, 0.0f, 255.0f));
                        dr[x].b = static_cast<uint8_t>(std::clamp(acc[x * 4 + 2] * inv_a + 0.5f, 0.0f, 255.0f));
                        dr[x].a = static_cast<uint8_t>(std::clamp(a * 255.0f + 0.5f, 0.0f, 255.0f));
                    }
                }
            }
        });
    } else {
        // Vertical-first when sw*dh < sh*dw so intermediate buffer never exceeds MAX_IMG_PIXELS
        std::vector<float> tmp(static_cast<size_t>(dh) * sw * 4u, 0.0f);
        g_pool.parallel_for(dh, 8, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                float* tr = tmp.data() + static_cast<size_t>(y) * sw * 4u;
                const auto& tp = v_taps[static_cast<size_t>(y)];
                const float* w = v_w.data() + tp.offset;
                for (int k = 0; k < tp.count; ++k) {
                    const PIXEL_RGBA* sr = src + static_cast<size_t>(tp.start + k) * sw;
                    float wk = w[k];
                    for (int x = 0; x < sw; ++x) {
                        const PIXEL_RGBA& px = sr[x];
                        float af = px.a * (1.0f / 255.0f);
                        float wf = wk * af;
                        tr[x * 4 + 0] += wf * px.r;
                        tr[x * 4 + 1] += wf * px.g;
                        tr[x * 4 + 2] += wf * px.b;
                        tr[x * 4 + 3] += wf;
                    }
                }
            }
        });
        g_pool.parallel_for(dh, 8, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                const float* tr = tmp.data() + static_cast<size_t>(y) * sw * 4u;
                PIXEL_RGBA* dr = dst + static_cast<size_t>(y) * dw;
                for (int x = 0; x < dw; ++x) {
                    const auto& tp = h_taps[static_cast<size_t>(x)];
                    const float* w = h_w.data() + tp.offset;
                    float r = 0.0f, g = 0.0f, b = 0.0f, a = 0.0f;
                    for (int k = 0; k < tp.count; ++k) {
                        const float* sp = tr + static_cast<size_t>(tp.start + k) * 4u;
                        float wk = w[k];
                        r += wk * sp[0];
                        g += wk * sp[1];
                        b += wk * sp[2];
                        a += wk * sp[3];
                    }
                    a = std::clamp(a, 0.0f, 1.0f);
                    if (a <= 1e-4f) {
                        dr[x] = {0, 0, 0, 0};
                    } else {
                        float inv_a = 1.0f / a;
                        dr[x].r = static_cast<uint8_t>(std::clamp(r * inv_a + 0.5f, 0.0f, 255.0f));
                        dr[x].g = static_cast<uint8_t>(std::clamp(g * inv_a + 0.5f, 0.0f, 255.0f));
                        dr[x].b = static_cast<uint8_t>(std::clamp(b * inv_a + 0.5f, 0.0f, 255.0f));
                        dr[x].a = static_cast<uint8_t>(std::clamp(a * 255.0f + 0.5f, 0.0f, 255.0f));
                    }
                }
            }
        });
    }
}

// 5. Separable Van Herk-Gil-Werman 2D Morphology

template <bool IsMax>
static inline uint8_t vh_op(uint8_t a, uint8_t b) noexcept {
    if constexpr (IsMax) return a > b ? a : b;
    else return a < b ? a : b;
}

template <bool IsMax>
static void van_herk_1d(const uint8_t* src, uint8_t* dst, int len, int r,
                        std::vector<uint8_t>& pref, std::vector<uint8_t>& suff) {
    if (r <= 0 || len <= 1) { std::memcpy(dst, src, static_cast<size_t>(len)); return; }
    const int k = 2 * r + 1;
    const int pad = len + 2 * r;
    const int blocks = (pad + k - 1) / k;
    const int total = blocks * k;
    pref.resize(static_cast<size_t>(total));
    suff.resize(static_cast<size_t>(total));
    auto getp = [&](int idx) noexcept -> uint8_t { return src[std::clamp(idx - r, 0, len - 1)]; };
    for (int b = 0; b < blocks; ++b) {
        int base = b * k;
        pref[static_cast<size_t>(base)] = getp(base);
        for (int i = 1; i < k; ++i)
            pref[static_cast<size_t>(base + i)] = vh_op<IsMax>(pref[static_cast<size_t>(base + i - 1)], getp(base + i));
        suff[static_cast<size_t>(base + k - 1)] = getp(base + k - 1);
        for (int i = k - 2; i >= 0; --i)
            suff[static_cast<size_t>(base + i)] = vh_op<IsMax>(suff[static_cast<size_t>(base + i + 1)], getp(base + i));
    }
    for (int x = 0; x < len; ++x) {
        dst[x] = vh_op<IsMax>(suff[static_cast<size_t>(x)], pref[static_cast<size_t>(x + 2 * r)]);
    }
}

template <bool IsMax>
static void morph_pass_rgba(const PIXEL_RGBA* src, PIXEL_RGBA* dst, int w, int h, int rx, int ry, int shape) {
    const size_t n = static_cast<size_t>(w) * h;
    if (rx == 0 && ry == 0) {
        if (src != dst) std::memcpy(dst, src, n * sizeof(PIXEL_RGBA));
        return;
    }
    if (shape == 0) {
        // Exact O(1)/pixel separable rectangle via Van Herk
        std::vector<PIXEL_RGBA> tmp(n);
        g_pool.parallel_for(h, 8, [&](int y0, int y1) {
            std::vector<uint8_t> in(static_cast<size_t>(w)), out(static_cast<size_t>(w)), p, s;
            for (int y = y0; y < y1; ++y) {
                const PIXEL_RGBA* sr = src + static_cast<size_t>(y) * w;
                PIXEL_RGBA* tr = tmp.data() + static_cast<size_t>(y) * w;
                for (int c = 0; c < 4; ++c) {
                    const uint8_t* sb = reinterpret_cast<const uint8_t*>(sr);
                    uint8_t* tb = reinterpret_cast<uint8_t*>(tr);
                    for (int x = 0; x < w; ++x) in[static_cast<size_t>(x)] = sb[x * 4 + c];
                    van_herk_1d<IsMax>(in.data(), out.data(), w, rx, p, s);
                    for (int x = 0; x < w; ++x) tb[x * 4 + c] = out[static_cast<size_t>(x)];
                }
            }
        });
        g_pool.parallel_for(w, 16, [&](int x0, int x1) {
            std::vector<uint8_t> in(static_cast<size_t>(h)), out(static_cast<size_t>(h)), p, s;
            for (int x = x0; x < x1; ++x) {
                for (int c = 0; c < 4; ++c) {
                    for (int y = 0; y < h; ++y)
                        in[static_cast<size_t>(y)] = reinterpret_cast<const uint8_t*>(tmp.data() + static_cast<size_t>(y) * w + x)[c];
                    van_herk_1d<IsMax>(in.data(), out.data(), h, ry, p, s);
                    for (int y = 0; y < h; ++y)
                        reinterpret_cast<uint8_t*>(dst + static_cast<size_t>(y) * w + x)[c] = out[static_cast<size_t>(y)];
                }
            }
        });
    } else if (shape == 1) {
        // Cross: min/max of horizontal span and vertical span
        std::vector<PIXEL_RGBA> hbuf(n), vbuf(n);
        morph_pass_rgba<IsMax>(src, hbuf.data(), w, h, rx, 0, 0);
        morph_pass_rgba<IsMax>(src, vbuf.data(), w, h, 0, ry, 0);
        for (size_t i = 0; i < n; ++i) {
            dst[i].r = vh_op<IsMax>(hbuf[i].r, vbuf[i].r);
            dst[i].g = vh_op<IsMax>(hbuf[i].g, vbuf[i].g);
            dst[i].b = vh_op<IsMax>(hbuf[i].b, vbuf[i].b);
            dst[i].a = vh_op<IsMax>(hbuf[i].a, vbuf[i].a);
        }
    } else {
        // Ellipse: precompute per-dy horizontal half-width and combine 1D row extrema
        std::vector<int> row_hw(static_cast<size_t>(ry + 1), 0);
        for (int dy = 0; dy <= ry; ++dy) {
            double fy = (ry > 0) ? (static_cast<double>(dy) / ry) : 0.0;
            double rem = std::max(0.0, 1.0 - fy * fy);
            row_hw[static_cast<size_t>(dy)] = static_cast<int>(std::floor(rx * std::sqrt(rem) + (shape == 3 ? 0.5 : 1e-6)));
        }
        std::vector<PIXEL_RGBA> src_copy;
        if (src == dst) { src_copy.assign(src, src + n); src = src_copy.data(); }
        g_pool.parallel_for(h, 8, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                PIXEL_RGBA* dr = dst + static_cast<size_t>(y) * w;
                for (int x = 0; x < w; ++x) {
                    uint8_t br = IsMax ? 0 : 255, bg = br, bb = br, ba = br;
                    for (int dy = -ry; dy <= ry; ++dy) {
                        int sy = std::clamp(y + dy, 0, h - 1);
                        int hw = row_hw[static_cast<size_t>(std::abs(dy))];
                        const PIXEL_RGBA* sr = src + static_cast<size_t>(sy) * w;
                        int xlo = std::max(0, x - hw), xhi = std::min(w - 1, x + hw);
                        for (int sx = xlo; sx <= xhi; ++sx) {
                            const auto& px = sr[sx];
                            br = vh_op<IsMax>(br, px.r);
                            bg = vh_op<IsMax>(bg, px.g);
                            bb = vh_op<IsMax>(bb, px.b);
                            ba = vh_op<IsMax>(ba, px.a);
                        }
                    }
                    dr[x] = {br, bg, bb, ba};
                }
            }
        });
    }
}

// 6. Puppet Deform (MLS Rigid/Similarity/Affine + Catmull-Rom Inverse Warp)

static Vec2d eval_mls_2d(Vec2d v, const std::vector<Vec2d>& p, const std::vector<Vec2d>& q,
                         int mode, double alpha, double* w) noexcept {
    const size_t k = std::min(p.size(), q.size());
    if (k == 0) return v;
    if (k == 1) return {v.x + (q[0].x - p[0].x), v.y + (q[0].y - p[0].y)};

    double min_d2 = std::numeric_limits<double>::infinity();
    size_t min_i = 0;
    for (size_t i = 0; i < k; ++i) {
        double dx = v.x - p[i].x, dy = v.y - p[i].y;
        double d2 = dx * dx + dy * dy;
        w[i] = d2;
        if (d2 < min_d2) { min_d2 = d2; min_i = i; }
    }
    if (!std::isfinite(min_d2)) return v;
    if (min_d2 < 1e-10) return q[min_i];

    // Scale-invariant normalized weights (1.0 <= wsum <= k, zero underflow at any alpha/canvas size)
    double wsum = 0.0;
    for (size_t i = 0; i < k; ++i) {
        double d2 = w[i];
        double wi = 0.0;
        if (std::isfinite(d2) && d2 > 0.0) {
            double ratio = min_d2 / d2;
            wi = (std::fabs(alpha - 1.0) < 1e-6) ? ratio : std::pow(ratio, alpha);
            if (!std::isfinite(wi)) wi = 0.0;
        }
        w[i] = wi;
        wsum += wi;
    }
    if (!(wsum > 0.0) || !std::isfinite(wsum)) return v;

    double inv_wsum = 1.0 / wsum;
    double px = 0.0, py = 0.0, qx = 0.0, qy = 0.0;
    for (size_t i = 0; i < k; ++i) {
        w[i] *= inv_wsum;
        px += w[i] * p[i].x; py += w[i] * p[i].y;
        qx += w[i] * q[i].x; qy += w[i] * q[i].y;
    }
    if (!std::isfinite(px) || !std::isfinite(py) || !std::isfinite(qx) || !std::isfinite(qy)) return v;
    double vx = v.x - px, vy = v.y - py;

    if (mode == 2 && k >= 3) {
        double m00 = 0.0, m01 = 0.0, m11 = 0.0;
        for (size_t i = 0; i < k; ++i) {
            double hpx = p[i].x - px, hpy = p[i].y - py;
            m00 += w[i] * hpx * hpx;
            m01 += w[i] * hpx * hpy;
            m11 += w[i] * hpy * hpy;
        }
        double det = m00 * m11 - m01 * m01;
        double tr = m00 + m11;
        if (std::isfinite(det) && std::fabs(det) > std::max(1e-12, 1e-12 * tr * tr)) {
            double inv00 = m11 / det, inv01 = -m01 / det, inv11 = m00 / det;
            double ax = vx * inv00 + vy * inv01;
            double ay = vx * inv01 + vy * inv11;
            double rx = qx, ry = qy;
            for (size_t i = 0; i < k; ++i) {
                double coeff = w[i] * (ax * (p[i].x - px) + ay * (p[i].y - py));
                rx += coeff * (q[i].x - qx);
                ry += coeff * (q[i].y - qy);
            }
            if (std::isfinite(rx) && std::isfinite(ry)) return {rx, ry};
        }
    }

    // Rigid (0) or Similarity (1)
    double mu_s = 0.0, frx = 0.0, fry = 0.0;
    for (size_t i = 0; i < k; ++i) {
        double hpx = p[i].x - px, hpy = p[i].y - py;
        double hqx = q[i].x - qx, hqy = q[i].y - qy;
        mu_s += w[i] * (hpx * hpx + hpy * hpy);
        double a00 = hpx * vx + hpy * vy;
        double a01 = hpx * vy - hpy * vx;
        frx += w[i] * (hqx * a00 - hqy * a01);
        fry += w[i] * (hqx * a01 + hqy * a00);
    }
    if (mode == 1) {
        if (!(mu_s > 1e-12) || !std::isfinite(mu_s)) return {qx, qy};
        return {qx + frx / mu_s, qy + fry / mu_s};
    }
    double flen = std::hypot(frx, fry);
    double vlen = std::hypot(vx, vy);
    if (!(flen > 1e-12) || !(vlen > 1e-12) || !std::isfinite(flen) || !std::isfinite(vlen)) return {qx, qy};
    double s = vlen / flen;
    return {qx + frx * s, qy + fry * s};
}

static inline void catmull_rom_w(float t, float w[4]) noexcept {
    float t2 = t * t, t3 = t2 * t;
    w[0] = -0.5f * t + t2 - 0.5f * t3;
    w[1] = 1.0f - 2.5f * t2 + 1.5f * t3;
    w[2] = 0.5f * t + 2.0f * t2 - 1.5f * t3;
    w[3] = -0.5f * t2 + 0.5f * t3;
}

static PIXEL_RGBA sample_catmull_rom(const PIXEL_RGBA* src, int w, int h, float fx, float fy) noexcept {
    if (!(fx >= -0.5f && fy >= -0.5f && fx <= w - 0.5f && fy <= h - 0.5f)) return {0, 0, 0, 0};
    int ix = static_cast<int>(std::floor(fx));
    int iy = static_cast<int>(std::floor(fy));
    float wx[4], wy[4];
    catmull_rom_w(fx - ix, wx);
    catmull_rom_w(fy - iy, wy);
    float pr = 0.0f, pg = 0.0f, pb = 0.0f, pa = 0.0f;
    for (int j = -1; j <= 2; ++j) {
        int sy = iy + j;
        if (sy < 0 || sy >= h) continue;
        const PIXEL_RGBA* row = src + static_cast<size_t>(sy) * w;
        float wj = wy[j + 1];
        for (int i = -1; i <= 2; ++i) {
            int sx = ix + i;
            if (sx < 0 || sx >= w) continue;
            const auto& px = row[sx];
            if (px.a == 0) continue;
            float wij = wx[i + 1] * wj;
            float a = px.a * (1.0f / 255.0f);
            pr += wij * (px.r * a);
            pg += wij * (px.g * a);
            pb += wij * (px.b * a);
            pa += wij * a;
        }
    }
    float ac = std::clamp(pa, 0.0f, 1.0f);
    if (ac <= 1e-4f) return {0, 0, 0, 0};
    float inv = 1.0f / ac;
    return {
        static_cast<uint8_t>(std::clamp(pr * inv + 0.5f, 0.0f, 255.0f)),
        static_cast<uint8_t>(std::clamp(pg * inv + 0.5f, 0.0f, 255.0f)),
        static_cast<uint8_t>(std::clamp(pb * inv + 0.5f, 0.0f, 255.0f)),
        static_cast<uint8_t>(std::clamp(ac * 255.0f + 0.5f, 0.0f, 255.0f))
    };
}

// 7. Extrude 3D (Marching Squares + Iterative Stack Douglas-Peucker)

struct ExtEdgeKey {
    int32_t x, y;
    uint8_t dir;
    bool operator==(const ExtEdgeKey& o) const noexcept { return x == o.x && y == o.y && dir == o.dir; }
};
struct ExtEdgeHash {
    size_t operator()(const ExtEdgeKey& k) const noexcept {
        uint64_t v = (static_cast<uint64_t>(static_cast<uint32_t>(k.x)) << 33) ^
                     (static_cast<uint64_t>(static_cast<uint32_t>(k.y)) << 1) ^ k.dir;
        v ^= v >> 33; v *= 0xff51afd7ed558ccdULL; v ^= v >> 33;
        return static_cast<size_t>(v);
    }
};
struct ExtSeg { ExtEdgeKey sk, ek; Vec2d p0, p1; bool used = false; };

static double pt_seg_d2(Vec2d p, Vec2d a, Vec2d b) noexcept {
    double abx = b.x - a.x, aby = b.y - a.y, apx = p.x - a.x, apy = p.y - a.y;
    double ab2 = abx * abx + aby * aby;
    if (ab2 <= 1e-18) return apx * apx + apy * apy;
    double t = std::clamp((apx * abx + apy * aby) / ab2, 0.0, 1.0);
    double dx = apx - t * abx, dy = apy - t * aby;
    return dx * dx + dy * dy;
}

static void dp_iterative(const std::vector<Vec2d>& pts, double eps2, std::vector<uint8_t>& keep) {
    if (pts.size() <= 2) return;
    std::vector<std::pair<size_t, size_t>> stk;
    stk.reserve(64);
    stk.emplace_back(0, pts.size() - 1);
    while (!stk.empty()) {
        auto [f, l] = stk.back();
        stk.pop_back();
        if (l <= f + 1) continue;
        double max_d2 = -1.0;
        size_t split = f;
        for (size_t i = f + 1; i < l; ++i) {
            double d2 = pt_seg_d2(pts[i], pts[f], pts[l]);
            if (d2 > max_d2) { max_d2 = d2; split = i; }
        }
        if (max_d2 > eps2) {
            keep[split] = 1;
            if (l > split + 1) stk.emplace_back(split, l);
            if (split > f + 1) stk.emplace_back(f, split);
        }
    }
}

static std::vector<Vec2d> simplify_closed_dp(const std::vector<Vec2d>& loop, double eps) {
    const size_t n = loop.size();
    if (n <= 4 || eps <= 1e-6) return loop;
    size_t ia = 0, ib = n / 2;
    double best = -1.0;
    for (size_t i = 1; i < n; ++i) {
        double d2 = (loop[i].x - loop[0].x) * (loop[i].x - loop[0].x) + (loop[i].y - loop[0].y) * (loop[i].y - loop[0].y);
        if (d2 > best) { best = d2; ia = i; }
    }
    best = -1.0;
    for (size_t i = 0; i < n; ++i) {
        double d2 = (loop[i].x - loop[ia].x) * (loop[i].x - loop[ia].x) + (loop[i].y - loop[ia].y) * (loop[i].y - loop[ia].y);
        if (d2 > best) { best = d2; ib = i; }
    }
    if (ia == ib) return loop;
    auto run_arc = [&](size_t s, size_t e) {
        std::vector<Vec2d> arc;
        for (size_t i = s;; i = (i + 1) % n) { arc.push_back(loop[i]); if (i == e) break; }
        std::vector<uint8_t> keep(arc.size(), 0);
        keep.front() = 1; keep.back() = 1;
        dp_iterative(arc, eps * eps, keep);
        std::vector<Vec2d> out;
        for (size_t k = 0; k < arc.size(); ++k) if (keep[k]) out.push_back(arc[k]);
        return out;
    };
    auto a1 = run_arc(ia, ib), a2 = run_arc(ib, ia);
    std::vector<Vec2d> res;
    res.reserve(a1.size() + a2.size());
    for (size_t i = 0; i + 1 < a1.size(); ++i) res.push_back(a1[i]);
    for (size_t i = 0; i + 1 < a2.size(); ++i) res.push_back(a2[i]);
    return res.size() >= 3 ? res : loop;
}

struct Extrude3DResult {
    int quad_count = 0;
    std::vector<double> verts;
    std::vector<double> uvs;
    std::vector<double> normals;
    std::vector<double> vnormals;
    std::vector<int> order;
};

static void extrude3d_gc(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    delete static_cast<Extrude3DResult*>(p ? p->userdata : nullptr);
    AU2_ABI_END(p)
}
static void extrude3d_index(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* r = static_cast<Extrude3DResult*>(p ? p->userdata : nullptr);
    if (!r || p->get_param_num() < 2) return;
    const char* k = p->get_param_string ? p->get_param_string(1) : nullptr;
    if (!k) return;
    if (std::strcmp(k, "quad_count") == 0) p->push_result_int(r->quad_count);
    else if (std::strcmp(k, "verts") == 0) p->push_result_array_double(r->verts.empty() ? nullptr : r->verts.data(), static_cast<int>(r->verts.size()));
    else if (std::strcmp(k, "uvs") == 0) p->push_result_array_double(r->uvs.empty() ? nullptr : r->uvs.data(), static_cast<int>(r->uvs.size()));
    else if (std::strcmp(k, "normals") == 0) p->push_result_array_double(r->normals.empty() ? nullptr : r->normals.data(), static_cast<int>(r->normals.size()));
    else if (std::strcmp(k, "vnormals") == 0) p->push_result_array_double(r->vnormals.empty() ? nullptr : r->vnormals.data(), static_cast<int>(r->vnormals.size()));
    else if (std::strcmp(k, "order") == 0) p->push_result_array_int(r->order.empty() ? nullptr : r->order.data(), static_cast<int>(r->order.size()));
    AU2_ABI_END(p)
}
static META_METHOD_FUNCTION g_extrude3d_meta[] = {
    { "__index", extrude3d_index },
    { "__gc",    extrude3d_gc },
    { nullptr,   nullptr }
};

// 8. Hardened VMD Camera Resource

struct VmdCamKey {
    uint32_t frame = 0;
    float distance = -45.0f;
    float pos[3] = {0.0f, 10.0f, 0.0f};
    float rot[3] = {0.0f, 0.0f, 0.0f};
    double bz[6][4] = {};
    uint32_t view_angle = 30;
    uint8_t perspective = 0;
};

struct VmdCameraResource : IManagedResource {
    std::string header;
    std::string modelname;
    std::vector<VmdCamKey> keys;
    size_t approx_bytes() const noexcept override {
        return sizeof(*this) + keys.size() * sizeof(VmdCamKey) + header.size() + modelname.size();
    }
};

static double eval_vmd_bezier_horner(double t, double x1, double x2, double y1, double y2) noexcept {
    t = std::clamp(t, 0.0, 1.0);
    if (t <= 0.0) return 0.0;
    if (t >= 1.0) return 1.0;
    if (std::fabs(x1 - y1) < 1e-6 && std::fabs(x2 - y2) < 1e-6) return t;
    const double ax = 1.0 - 3.0 * x2 + 3.0 * x1, bx = 3.0 * x2 - 6.0 * x1, cx = 3.0 * x1;
    const double ay = 1.0 - 3.0 * y2 + 3.0 * y1, by = 3.0 * y2 - 6.0 * y1, cy = 3.0 * y1;
    double lo = 0.0, hi = 1.0, u = t;
    for (int it = 0; it < 4; ++it) {
        double fx = ((ax * u + bx) * u + cx) * u - t;
        if (std::fabs(fx) < 1e-7) break;
        if (fx < 0.0) lo = u; else hi = u;
        double dfx = (3.0 * ax * u + 2.0 * bx) * u + cx;
        if (std::fabs(dfx) > 1e-6) {
            double un = u - fx / dfx;
            if (un > lo && un < hi) { u = un; continue; }
        }
        u = 0.5 * (lo + hi);
    }
    double rem = ((ax * u + bx) * u + cx) * u - t;
    for (int it = 0; it < 12 && std::fabs(rem) > 1e-6; ++it) {
        if (rem < 0.0) lo = u; else hi = u;
        u = 0.5 * (lo + hi);
        rem = ((ax * u + bx) * u + cx) * u - t;
    }
    return std::clamp(((ay * u + by) * u + cy) * u, 0.0, 1.0);
}

static bool read_u32_le(const std::string& b, size_t& off, uint32_t& out) noexcept {
    if (off + 4 > b.size()) return false;
    std::memcpy(&out, b.data() + off, 4);
    off += 4;
    return true;
}

static bool read_f32_le(const std::string& b, size_t& off, float& out) noexcept {
    if (off + 4 > b.size()) return false;
    std::memcpy(&out, b.data() + off, 4);
    off += 4;
    return true;
}

// 9. RAII COM / WIC / Clipboard / FindFile Helpers (Zero windowscodecs.lib!)

struct ComScope {
    HRESULT hr;
    ComScope() noexcept : hr(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) {}
    ~ComScope() noexcept { if (SUCCEEDED(hr)) CoUninitialize(); }
};

template <typename T>
struct ComPtr {
    T* p = nullptr;
    ComPtr() = default;
    ~ComPtr() noexcept { reset(); }
    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;
    void reset() noexcept { if (p) { p->Release(); p = nullptr; } }
    T** put() noexcept { reset(); return &p; }
    T* operator->() const noexcept { return p; }
    explicit operator bool() const noexcept { return p != nullptr; }
};

struct ClipboardGuard {
    bool open = false;
    explicit ClipboardGuard() noexcept : open(OpenClipboard(nullptr) != FALSE) {}
    ~ClipboardGuard() noexcept { if (open) CloseClipboard(); }
};

struct GlobalLockGuard {
    HGLOBAL hg = nullptr;
    void* ptr = nullptr;
    explicit GlobalLockGuard(HGLOBAL h) noexcept : hg(h), ptr(h ? GlobalLock(h) : nullptr) {}
    ~GlobalLockGuard() noexcept { if (ptr && hg) GlobalUnlock(hg); }
};

// 10. Connected-Component Labeling Result Meta-Table

struct CclResult {
    int num_labels = 0;
    std::vector<int> labels;
    std::vector<int> areas;
    std::vector<int> bboxes;      // [x0, y0, x1, y1, ...] per label
    std::vector<double> centroids;// [cx, cy, ...] per label
};

static void ccl_gc(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    delete static_cast<CclResult*>(p ? p->userdata : nullptr);
    AU2_ABI_END(p)
}
static void ccl_index(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* r = static_cast<CclResult*>(p ? p->userdata : nullptr);
    if (!r || p->get_param_num() < 2) return;
    const char* k = p->get_param_string ? p->get_param_string(1) : nullptr;
    if (!k) return;
    if (std::strcmp(k, "num_labels") == 0) p->push_result_int(r->num_labels);
    else if (std::strcmp(k, "labels") == 0) p->push_result_array_int(r->labels.empty() ? nullptr : r->labels.data(), static_cast<int>(r->labels.size()));
    else if (std::strcmp(k, "areas") == 0) p->push_result_array_int(r->areas.empty() ? nullptr : r->areas.data(), static_cast<int>(r->areas.size()));
    else if (std::strcmp(k, "bboxes") == 0) p->push_result_array_int(r->bboxes.empty() ? nullptr : r->bboxes.data(), static_cast<int>(r->bboxes.size()));
    else if (std::strcmp(k, "centroids") == 0) p->push_result_array_double(r->centroids.empty() ? nullptr : r->centroids.data(), static_cast<int>(r->centroids.size()));
    AU2_ABI_END(p)
}
static META_METHOD_FUNCTION g_ccl_meta[] = {
    { "__index", ccl_index },
    { "__gc",    ccl_gc },
    { nullptr,   nullptr }
};

} // anonymous namespace

void register_sse2_extra_kernels(SimdKernels& k) noexcept {
    k.pixel_sort_luma_mask  = sse2_pixel_sort_luma_mask;
    k.pixel_sort_oklab_keys = sse2_pixel_sort_oklab_keys;
    k.resize_vert_accum     = sse2_resize_vert_accum;
    k.pga_batch_transform   = sse2_pga_batch_transform;
    k.mpm_polar_jelly_batch = sse2_mpm_polar_jelly_batch;
}

// Exported Group J Functions

void mod_glyph_extract(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    int n = p->get_param_num();
    if (n < 1) { p->set_error("glyph_extract(text, font, size, bold, italic [, flatness])"); return; }

    std::vector<uint32_t> cps;
    if (host_has_param_type(p) && p->get_param_type(0) == PARAM_TYPE::NUMBER) {
        int cp = param_int(p, 0, 0);
        if (cp > 0) cps.push_back(static_cast<uint32_t>(cp));
    } else {
        const char* txt = param_str(p, 0, "");
        if (txt && *txt) {
            cps = decode_utf8_codepoints(txt);
        } else {
            int cp = param_int(p, 0, 0);
            if (cp > 0) cps.push_back(static_cast<uint32_t>(cp));
        }
    }

    const char* font_utf8 = param_str(p, 1, "Meiryo");
    if (!font_utf8 || !*font_utf8) font_utf8 = "Meiryo";
    int em_size = std::clamp(param_int(p, 2, 128), 4, 8192);
    bool bold = param_bool(p, 3, false);
    bool italic = param_bool(p, 4, false);
    double flat_in = param_dbl(p, 5, 0.0);
    double flatness = (flat_in > 0.0) ? std::clamp(flat_in, 0.05, 1000.0)
                                      : std::max(0.25, static_cast<double>(em_size) / 512.0);

    std::wstring wfont = utf8_to_wide_path(font_utf8);

    struct GdiGuard {
        HDC hdc = nullptr;
        HFONT hfont = nullptr;
        HGDIOBJ old_font = nullptr;
        ~GdiGuard() noexcept {
            if (hdc && old_font && old_font != HGDI_ERROR) SelectObject(hdc, old_font);
            if (hfont) DeleteObject(hfont);
            if (hdc) DeleteDC(hdc);
        }
    } gdi;

    gdi.hdc = CreateCompatibleDC(nullptr);
    if (!gdi.hdc) { p->set_error("glyph_extract: CreateCompatibleDC failed"); return; }
    gdi.hfont = CreateFontW(-em_size, 0, 0, 0, bold ? FW_BOLD : FW_NORMAL, italic ? TRUE : FALSE,
                            FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_ONLY_PRECIS, CLIP_DEFAULT_PRECIS,
                            ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE, wfont.c_str());
    gdi.old_font = gdi.hfont ? SelectObject(gdi.hdc, gdi.hfont) : nullptr;

    auto out = std::make_shared<GlyphExtractData>();
    TEXTMETRICW tm{};
    GetTextMetricsW(gdi.hdc, &tm);
    out->height = static_cast<double>(tm.tmHeight);

    MAT2 mat{};
    mat.eM11.value = 1;
    mat.eM22.value = 1;

    double pen_x = 0.0, pen_y = 0.0, max_w = 0.0;
    std::vector<std::vector<Vec2d>> all_rings;

    for (size_t ci = 0; ci < cps.size(); ++ci) {
        uint32_t cp = cps[ci];
        if (cp == '\n') {
            max_w = std::max(max_w, pen_x);
            pen_x = 0.0;
            pen_y -= out->height;
            continue;
        }
        if (cp == '\r') continue;
        // GetGlyphOutlineW (without GGO_GLYPH_INDEX) only accepts 16-bit BMP scalar values.
        if (cp > 0xFFFFu || (cp >= 0xD800u && cp <= 0xDFFFu)) continue;

        GLYPHMETRICS gm{};
        DWORD bytes = GetGlyphOutlineW(gdi.hdc, cp, GGO_NATIVE, &gm, 0, nullptr, &mat);
        if (ci == 0) {
            out->x = static_cast<double>(gm.gmptGlyphOrigin.x);
            out->y = static_cast<double>(gm.gmptGlyphOrigin.y);
            out->boxw = static_cast<double>(gm.gmBlackBoxX);
            out->boxh = static_cast<double>(gm.gmBlackBoxY);
        }
        if (bytes != GDI_ERROR && bytes > 0 && bytes <= 16u * 1024u * 1024u) {
            std::vector<uint8_t> buf(bytes);
            DWORD got = GetGlyphOutlineW(gdi.hdc, cp, GGO_NATIVE, &gm, bytes, buf.data(), &mat);
            if (got != GDI_ERROR && got > 0) {
                std::vector<std::vector<Vec2d>> glyph_rings;
                size_t pos = 0;
                while (pos + sizeof(TTPOLYGONHEADER) <= got) {
                    const auto* hdr = reinterpret_cast<const TTPOLYGONHEADER*>(buf.data() + pos);
                    if (hdr->cb < sizeof(TTPOLYGONHEADER) || pos + hdr->cb > got) break;

                    Vec2d start{fixed_to_dbl(hdr->pfxStart.x) + pen_x, fixed_to_dbl(hdr->pfxStart.y) + pen_y};
                    std::vector<Vec2d> ring;
                    ring.push_back(start);
                    Vec2d cur = start;

                    size_t cpos = pos + sizeof(TTPOLYGONHEADER);
                    size_t cend = pos + hdr->cb;
                    while (cpos + offsetof(TTPOLYCURVE, apfx) <= cend) {
                        const auto* cv = reinterpret_cast<const TTPOLYCURVE*>(buf.data() + cpos);
                        if (cv->cpfx == 0) break;
                        size_t cv_bytes = offsetof(TTPOLYCURVE, apfx) + static_cast<size_t>(cv->cpfx) * sizeof(POINTFX);
                        if (cpos + cv_bytes > cend) break;

                        if (cv->wType == TT_PRIM_LINE) {
                            for (WORD k = 0; k < cv->cpfx; ++k) {
                                Vec2d pt{fixed_to_dbl(cv->apfx[k].x) + pen_x, fixed_to_dbl(cv->apfx[k].y) + pen_y};
                                if (std::hypot(pt.x - ring.back().x, pt.y - ring.back().y) > 1e-6) ring.push_back(pt);
                                cur = pt;
                            }
                        } else if (cv->wType == TT_PRIM_QSPLINE) {
                            WORD m = cv->cpfx;
                            if (m == 1) {
                                Vec2d pt{fixed_to_dbl(cv->apfx[0].x) + pen_x, fixed_to_dbl(cv->apfx[0].y) + pen_y};
                                if (std::hypot(pt.x - ring.back().x, pt.y - ring.back().y) > 1e-6) ring.push_back(pt);
                                cur = pt;
                            } else {
                                for (WORD k = 0; k + 1 < m; ++k) {
                                    Vec2d ctrl{fixed_to_dbl(cv->apfx[k].x) + pen_x, fixed_to_dbl(cv->apfx[k].y) + pen_y};
                                    Vec2d nextp{fixed_to_dbl(cv->apfx[k + 1].x) + pen_x, fixed_to_dbl(cv->apfx[k + 1].y) + pen_y};
                                    Vec2d endp = (k + 2 == m) ? nextp : Vec2d{0.5 * (ctrl.x + nextp.x), 0.5 * (ctrl.y + nextp.y)};
                                    wang_quad(cur, ctrl, endp, flatness, ring);
                                    cur = endp;
                                }
                            }
                        } else if (cv->wType == TT_PRIM_CSPLINE) {
                            for (WORD k = 0; k + 2 < cv->cpfx; k += 3) {
                                Vec2d p1{fixed_to_dbl(cv->apfx[k].x) + pen_x, fixed_to_dbl(cv->apfx[k].y) + pen_y};
                                Vec2d p2{fixed_to_dbl(cv->apfx[k + 1].x) + pen_x, fixed_to_dbl(cv->apfx[k + 1].y) + pen_y};
                                Vec2d p3{fixed_to_dbl(cv->apfx[k + 2].x) + pen_x, fixed_to_dbl(cv->apfx[k + 2].y) + pen_y};
                                wang_cubic(cur, p1, p2, p3, flatness, ring);
                                cur = p3;
                            }
                        }
                        cpos += cv_bytes;
                    }
                    while (ring.size() > 1 && std::hypot(ring.back().x - ring.front().x, ring.back().y - ring.front().y) < 1e-6) {
                        ring.pop_back();
                    }
                    if (ring.size() >= 3) {
                        glyph_rings.push_back(std::move(ring));
                    }
                    pos += hdr->cb;
                }
                for (auto& gr : glyph_rings) {
                    std::vector<double> cxy;
                    cxy.reserve(gr.size() * 2);
                    for (const auto& pt : gr) {
                        cxy.push_back(pt.x); cxy.push_back(pt.y);
                        out->flat_points.push_back(pt.x); out->flat_points.push_back(pt.y);
                    }
                    out->contour_sizes.push_back(static_cast<int>(gr.size()));
                    out->contours_xy.push_back(std::move(cxy));
                    all_rings.push_back(std::move(gr));
                }
            }
        }
        pen_x += static_cast<double>(gm.gmCellIncX);
    }
    out->width = std::max(max_w, pen_x);
    triangulate_rings_with_holes(all_rings, out->vertices, out->indices);

    if (host_has_meta_table(p)) {
        p->push_result_meta_table(g_glyph_extract_meta, new GlyphExtractHolder{ std::move(out) });
    } else {
        p->push_result_array_double(out->vertices.empty() ? nullptr : out->vertices.data(), static_cast<int>(out->vertices.size()));
        p->push_result_array_int(out->indices.empty() ? nullptr : out->indices.data(), static_cast<int>(out->indices.size()));
        p->push_result_double(out->width);
        p->push_result_double(out->height);
        p->push_result_int(static_cast<int>(out->contours_xy.size()));
    }
    AU2_ABI_END(p)
}

void mod_earcut_triangulate(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto pts = param_array_doubles(p, 0, 2000000);
    if (pts.size() < 6 || (pts.size() & 1u) != 0) {
        p->push_result_array_int(nullptr, 0);
        return;
    }
    int num_pts = static_cast<int>(pts.size() / 2);
    auto holes_in = param_array_ints(p, 1, 65536);

    std::vector<int> cuts;
    for (int idx : holes_in) {
        if (idx > 0 && idx < num_pts) cuts.push_back(idx);
    }
    std::sort(cuts.begin(), cuts.end());
    cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());

    std::vector<double> outer_xy;
    std::vector<std::vector<double>> holes_xy;
    std::vector<int> local_to_global;
    if (cuts.empty()) {
        outer_xy = std::move(pts);
    } else {
        if (cuts[0] < 3) {
            p->push_result_array_int(nullptr, 0);
            return;
        }
        outer_xy.assign(pts.begin(), pts.begin() + static_cast<ptrdiff_t>(cuts[0]) * 2);
        local_to_global.reserve(static_cast<size_t>(num_pts));
        for (int k = 0; k < cuts[0]; ++k) local_to_global.push_back(k);
        for (size_t i = 0; i < cuts.size(); ++i) {
            int s = cuts[i];
            int e = (i + 1 < cuts.size()) ? cuts[i + 1] : num_pts;
            if (e - s >= 3) {
                holes_xy.emplace_back(pts.begin() + static_cast<ptrdiff_t>(s) * 2,
                                      pts.begin() + static_cast<ptrdiff_t>(e) * 2);
                for (int k = s; k < e; ++k) local_to_global.push_back(k);
            }
        }
    }
    auto tris = earcut_triangulate_2d(outer_xy, holes_xy);
    if (!local_to_global.empty()) {
        for (int& id : tris) {
            if (id >= 0 && static_cast<size_t>(id) < local_to_global.size()) {
                id = local_to_global[static_cast<size_t>(id)];
            }
        }
    }
    p->push_result_array_int(tris.empty() ? nullptr : tris.data(), static_cast<int>(tris.size()));
    AU2_ABI_END(p)
}

void mod_phys2d_create(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    double sc = safe_clamp(param_dbl(p, 0, 1.0), 1e-4, 10000.0, 1.0);
    auto w = std::make_shared<Phys2DWorldResource>();
    w->scale = sc;
    w->save_snapshot(0);
    OpaqueHandle h = g_handles.insert(HandleKind::Phys2DWorld, std::move(w));
    p->push_result_double(h.to_double());
    AU2_ABI_END(p)
}

void mod_phys2d_add_body(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto w = g_handles.get<Phys2DWorldResource>(param_dbl(p, 0, -1.0), HandleKind::Phys2DWorld);
    if (!w) { p->set_error("phys2d_add_body: invalid handle"); return; }
    std::lock_guard lk(w->mtx);
    if (w->initial_bodies.size() >= 1024) { p->set_error("phys2d_add_body: body limit (1024) exceeded"); return; }

    double inv_sc = 1.0 / w->scale;
    P2Body b{};
    b.id = param_int(p, 1, static_cast<int>(w->initial_bodies.size()) + 1);
    int raw_type = param_int(p, 2, 1);
    b.body_type = (raw_type == 1) ? 1 : 2;
    b.shape = std::clamp(param_int(p, 3, 1), 1, 5);
    b.pos = {safe_clamp(param_dbl(p, 4, 0.0), -1e6, 1e6, 0.0) * inv_sc,
             safe_clamp(param_dbl(p, 5, 0.0), -1e6, 1e6, 0.0) * inv_sc};
    b.sx = safe_clamp(param_dbl(p, 6, 1.0), 1e-3, 1e5, 1.0) * inv_sc;
    b.sy = safe_clamp(param_dbl(p, 7, 1.0), 1e-3, 1e5, 1.0) * inv_sc;
    b.angle = safe_clamp(param_dbl(p, 8, 0.0), -1e6, 1e6, 0.0) * (PI_D / 180.0);
    b.vel = {safe_clamp(param_dbl(p, 9, 0.0), -1e5, 1e5, 0.0) * inv_sc,
             safe_clamp(param_dbl(p, 10, 0.0), -1e5, 1e5, 0.0) * inv_sc};
    b.angvel = safe_clamp(param_dbl(p, 11, 0.0), -1e5, 1e5, 0.0) * (PI_D / 180.0);
    double mass = safe_clamp(param_dbl(p, 12, 1.0), 1e-4, 1e6, 1.0);
    b.inv_mass = (b.body_type == 1) ? (1.0 / mass) : 0.0;
    b.friction = safe_clamp(param_dbl(p, 13, 0.5), 0.0, 2.0, 0.5);
    b.restitution = safe_clamp(param_dbl(p, 14, 0.6), 0.0, 1.0, 0.6);
    b.gravity = {safe_clamp(param_dbl(p, 15, 0.0), -1e4, 1e4, 0.0),
                 safe_clamp(param_dbl(p, 16, 9.8), -1e4, 1e4, 9.8)};
    b.build_geometry();

    w->initial_bodies.push_back(b);
    w->reset_to_zero();
    p->push_result_int(b.id);
    AU2_ABI_END(p)
}

void mod_phys2d_add_plane(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto w = g_handles.get<Phys2DWorldResource>(param_dbl(p, 0, -1.0), HandleKind::Phys2DWorld);
    if (!w) { p->set_error("phys2d_add_plane: invalid handle"); return; }
    std::lock_guard lk(w->mtx);
    if (w->planes.size() >= 64) { p->set_error("phys2d_add_plane: plane limit (64) exceeded"); return; }

    double inv_sc = 1.0 / w->scale;
    P2Plane pl{};
    const char* dir_str = (p && p->get_param_num && p->get_param_num() > 1 &&
                           host_has_param_type(p) && p->get_param_type(1) == PARAM_TYPE::STRING)
                        ? param_str(p, 1, "") : nullptr;
    if (dir_str && *dir_str) {
        double pos = safe_clamp(param_dbl(p, 2, 0.0), -1e6, 1e6, 0.0) * inv_sc;
        pl.friction = safe_clamp(param_dbl(p, 3, 0.5), 0.0, 2.0, 0.5);
        pl.restitution = safe_clamp(param_dbl(p, 4, 0.6), 0.0, 1.0, 0.6);
        if (std::strcmp(dir_str, "PX") == 0) { pl.normal = {-1.0, 0.0}; pl.point = {pos, 0.0}; }
        else if (std::strcmp(dir_str, "MX") == 0) { pl.normal = {+1.0, 0.0}; pl.point = {pos, 0.0}; }
        else if (std::strcmp(dir_str, "MY") == 0) { pl.normal = {0.0, +1.0}; pl.point = {0.0, pos}; }
        else { pl.normal = {0.0, -1.0}; pl.point = {0.0, pos}; }
    } else {
        double nx = safe_clamp(param_dbl(p, 1, 0.0), -1e4, 1e4, 0.0);
        double ny = safe_clamp(param_dbl(p, 2, -1.0), -1e4, 1e4, -1.0);
        double dist = safe_clamp(param_dbl(p, 3, 0.0), -1e6, 1e6, 0.0) * inv_sc;
        pl.normal = p2_norm(P2Vec(nx, ny));
        pl.point = pl.normal * dist;
        pl.friction = safe_clamp(param_dbl(p, 4, 0.5), 0.0, 2.0, 0.5);
        pl.restitution = safe_clamp(param_dbl(p, 5, 0.6), 0.0, 1.0, 0.6);
    }
    w->planes.push_back(pl);
    w->reset_to_zero();
    p->push_result_int(static_cast<int>(w->planes.size()));
    AU2_ABI_END(p)
}

void mod_phys2d_step(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto w = g_handles.get<Phys2DWorldResource>(param_dbl(p, 0, -1.0), HandleKind::Phys2DWorld);
    if (!w) { p->set_error("phys2d_step: invalid handle"); return; }
    std::lock_guard lk(w->mtx);
    int target_frame = std::max(0, param_int(p, 1, 0));
    double fps = safe_clamp(param_dbl(p, 2, 60.0), 1.0, 240.0, 60.0);
    int substeps = std::clamp(param_int(p, 3, 4), 1, 32);
    w->step_to(target_frame, fps, substeps);
    p->push_result_int(w->current_frame);
    AU2_ABI_END(p)
}

void mod_phys2d_get_bodies(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto w = g_handles.get<Phys2DWorldResource>(param_dbl(p, 0, -1.0), HandleKind::Phys2DWorld);
    if (!w) { p->set_error("phys2d_get_bodies: invalid handle"); return; }
    std::lock_guard lk(w->mtx);
    std::vector<double> out;
    out.reserve(w->bodies.size() * 7);
    const double sc = w->scale;
    constexpr double R2D = 180.0 / PI_D;
    for (const auto& b : w->bodies) {
        out.push_back(static_cast<double>(b.id));
        out.push_back(b.pos.x * sc);
        out.push_back(b.pos.y * sc);
        out.push_back(b.angle * R2D);
        out.push_back(b.vel.x * sc);
        out.push_back(b.vel.y * sc);
        out.push_back(b.angvel * R2D);
    }
    p->push_result_array_double(out.empty() ? nullptr : out.data(), static_cast<int>(out.size()));
    p->push_result_int(static_cast<int>(w->bodies.size()));
    AU2_ABI_END(p)
}

void mod_phys2d_destroy(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    bool ok = g_handles.destroy(param_dbl(p, 0, -1.0));
    p->push_result_boolean(ok);
    AU2_ABI_END(p)
}

void mod_pixel_sort(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* data = static_cast<PIXEL_RGBA*>(p->get_param_data(0));
    int w = param_int(p, 1, 0);
    int h = param_int(p, 2, 0);
    if (!validate_image_ptr_dims(data, w, h)) { p->set_error("pixel_sort: invalid buffer/dims"); return; }

    int mode = std::clamp(param_int(p, 3, 0), 0, 7);
    double angle = safe_finite(param_dbl(p, 4, 0.0), 0.0);
    double lo = safe_finite(param_dbl(p, 5, 0.15), 0.15);
    double hi = safe_finite(param_dbl(p, 6, 0.85), 0.85);
    if (lo > 1.0 || hi > 1.0) { lo /= 255.0; hi /= 255.0; }
    lo = std::clamp(lo, 0.0, 1.0);
    hi = std::clamp(hi, 0.0, 1.0);
    if (lo > hi) std::swap(lo, hi);
    bool reverse = param_bool(p, 7, false);

    double norm_ang = std::fmod(angle, 360.0);
    if (norm_ang < 0.0) norm_ang += 360.0;

    const size_t n = static_cast<size_t>(w) * h;
    std::vector<uint8_t> mask(n);
    std::vector<uint16_t> keys(n);
    compute_sort_mask_keys(data, n, static_cast<float>(lo), static_cast<float>(hi), mode, mask.data(), keys.data());

    const bool horiz = (std::fabs(norm_ang) < 1e-3 || std::fabs(norm_ang - 180.0) < 1e-3 || std::fabs(norm_ang - 360.0) < 1e-3);
    const bool vert  = (std::fabs(norm_ang - 90.0) < 1e-3 || std::fabs(norm_ang - 270.0) < 1e-3);
    if (std::fabs(norm_ang - 180.0) < 1e-3 || std::fabs(norm_ang - 270.0) < 1e-3) reverse = !reverse;

    if (horiz) {
        g_pool.parallel_for(h, 8, [&](int y0, int y1) {
            std::vector<SortElem> span, scratch;
            span.reserve(static_cast<size_t>(w));
            for (int y = y0; y < y1; ++y) {
                const size_t row = static_cast<size_t>(y) * w;
                int x = 0;
                while (x < w) {
                    while (x < w && !mask[row + x]) ++x;
                    int s = x;
                    while (x < w && mask[row + x]) ++x;
                    int len = x - s;
                    if (len > 1) {
                        span.resize(static_cast<size_t>(len));
                        for (int k = 0; k < len; ++k) {
                            uint32_t v; std::memcpy(&v, &data[row + s + k], 4);
                            span[static_cast<size_t>(k)] = {keys[row + s + k], 0, v};
                        }
                        sort_span_16(span.data(), static_cast<size_t>(len), scratch, reverse);
                        for (int k = 0; k < len; ++k) std::memcpy(&data[row + s + k], &span[static_cast<size_t>(k)].rgba, 4);
                    }
                }
            }
        });
    } else if (vert) {
        g_pool.parallel_for(w, 8, [&](int x0, int x1) {
            std::vector<SortElem> span, scratch;
            span.reserve(static_cast<size_t>(h));
            for (int x = x0; x < x1; ++x) {
                int y = 0;
                while (y < h) {
                    while (y < h && !mask[static_cast<size_t>(y) * w + x]) ++y;
                    int s = y;
                    while (y < h && mask[static_cast<size_t>(y) * w + x]) ++y;
                    int len = y - s;
                    if (len > 1) {
                        span.resize(static_cast<size_t>(len));
                        for (int k = 0; k < len; ++k) {
                            size_t idx = static_cast<size_t>(s + k) * w + x;
                            uint32_t v; std::memcpy(&v, &data[idx], 4);
                            span[static_cast<size_t>(k)] = {keys[idx], 0, v};
                        }
                        sort_span_16(span.data(), static_cast<size_t>(len), scratch, reverse);
                        for (int k = 0; k < len; ++k) {
                            std::memcpy(&data[static_cast<size_t>(s + k) * w + x], &span[static_cast<size_t>(k)].rgba, 4);
                        }
                    }
                }
            }
        });
    } else {
        // Arbitrary angle: lossless discrete scanline partitioning along (cos a, sin a)
        double rad = norm_ang * (PI_D / 180.0);
        double dx = std::cos(rad), dy = std::sin(rad);
        bool major_x = (std::fabs(dx) >= std::fabs(dy));
        std::vector<SortElem> span, scratch;
        std::vector<size_t> coords;
        if (major_x) {
            double slope = dy / dx;
            bool rev = (dx < 0.0) ? !reverse : reverse;
            std::vector<int> y_off(static_cast<size_t>(w));
            for (int x = 0; x < w; ++x) y_off[static_cast<size_t>(x)] = static_cast<int>(std::floor(slope * x + 0.5));
            int min_b = -static_cast<int>(std::ceil(std::fabs(slope) * w)) - 2;
            int max_b = h + static_cast<int>(std::ceil(std::fabs(slope) * w)) + 2;
            for (int b = min_b; b <= max_b; ++b) {
                coords.clear();
                for (int x = 0; x < w; ++x) {
                    int y = b + y_off[static_cast<size_t>(x)];
                    if (y >= 0 && y < h) coords.push_back(static_cast<size_t>(y) * w + x);
                }
                size_t i = 0, cn = coords.size();
                while (i < cn) {
                    while (i < cn && !mask[coords[i]]) ++i;
                    size_t s = i;
                    while (i < cn && mask[coords[i]]) ++i;
                    size_t len = i - s;
                    if (len > 1) {
                        span.resize(len);
                        for (size_t k = 0; k < len; ++k) {
                            size_t idx = coords[s + k];
                            uint32_t v; std::memcpy(&v, &data[idx], 4);
                            span[k] = {keys[idx], 0, v};
                        }
                        sort_span_16(span.data(), len, scratch, rev);
                        for (size_t k = 0; k < len; ++k) std::memcpy(&data[coords[s + k]], &span[k].rgba, 4);
                    }
                }
            }
        } else {
            double slope = dx / dy;
            bool rev = (dy < 0.0) ? !reverse : reverse;
            std::vector<int> x_off(static_cast<size_t>(h));
            for (int y = 0; y < h; ++y) x_off[static_cast<size_t>(y)] = static_cast<int>(std::floor(slope * y + 0.5));
            int min_b = -static_cast<int>(std::ceil(std::fabs(slope) * h)) - 2;
            int max_b = w + static_cast<int>(std::ceil(std::fabs(slope) * h)) + 2;
            for (int b = min_b; b <= max_b; ++b) {
                coords.clear();
                for (int y = 0; y < h; ++y) {
                    int x = b + x_off[static_cast<size_t>(y)];
                    if (x >= 0 && x < w) coords.push_back(static_cast<size_t>(y) * w + x);
                }
                size_t i = 0, cn = coords.size();
                while (i < cn) {
                    while (i < cn && !mask[coords[i]]) ++i;
                    size_t s = i;
                    while (i < cn && mask[coords[i]]) ++i;
                    size_t len = i - s;
                    if (len > 1) {
                        span.resize(len);
                        for (size_t k = 0; k < len; ++k) {
                            size_t idx = coords[s + k];
                            uint32_t v; std::memcpy(&v, &data[idx], 4);
                            span[k] = {keys[idx], 0, v};
                        }
                        sort_span_16(span.data(), len, scratch, rev);
                        for (size_t k = 0; k < len; ++k) std::memcpy(&data[coords[s + k]], &span[k].rgba, 4);
                    }
                }
            }
        }
    }
    p->push_result_boolean(true);
    AU2_ABI_END(p)
}

void mod_resize_into(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    const auto* src = static_cast<const PIXEL_RGBA*>(p->get_param_data(0));
    int sw = param_int(p, 1, 0), sh = param_int(p, 2, 0);
    auto* dst = static_cast<PIXEL_RGBA*>(p->get_param_data(3));
    int dw = param_int(p, 4, 0), dh = param_int(p, 5, 0);
    int interp = std::clamp(param_int(p, 6, 4), 0, 4);
    if (!validate_image_ptr_dims(src, sw, sh) || !validate_image_ptr_dims(dst, dw, dh)) {
        p->set_error("resize_into: invalid buffer or dimensions");
        return;
    }
    resize_rgba_polyphase(src, sw, sh, dst, dw, dh, interp);
    p->push_result_boolean(true);
    AU2_ABI_END(p)
}

void mod_morph_2d(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* data = static_cast<PIXEL_RGBA*>(p->get_param_data(0));
    int w = param_int(p, 1, 0), h = param_int(p, 2, 0);
    if (!validate_image_ptr_dims(data, w, h)) { p->set_error("morph_2d: invalid buffer/dims"); return; }
    int rx = std::clamp(param_int(p, 3, 1), 0, 128);
    int ry = std::clamp(param_int(p, 4, rx), 0, 128);
    int op = std::clamp(param_int(p, 5, 0), 0, 6);
    int shape = std::clamp(param_int(p, 6, 0), 0, 2);
    const bool legacy = param_bool(p, 9, false);
    if (legacy && shape == 2) shape = 3; // rounded ellipse spans in the v1 DLL

    const size_t n = static_cast<size_t>(w) * h;
    std::vector<PIXEL_RGBA> orig(data, data + n);
    std::vector<PIXEL_RGBA> tmp(n);

    const int iterations = std::clamp(param_int(p, 7, 1), 1, 5);
    const auto channels = param_array_ints(p, 8, 3);
    if (channels.size() == 3) {
        // Independent signed radii. A zero radius leaves that channel untouched.
        std::vector<PIXEL_RGBA> filtered(n);
        for (int c = 0; c < 3; ++c) {
            const int r = std::clamp(channels[c], -100, 100);
            if (!r) continue;
            const PIXEL_RGBA* from = orig.data();
            for (int pass = 0; pass < iterations; ++pass) {
                auto* to = pass % 2 ? tmp.data() : filtered.data();
                if (r > 0) morph_pass_rgba<true>(from, to, w, h, r, r, shape);
                else morph_pass_rgba<false>(from, to, w, h, -r, -r, shape);
                from = to;
            }
            for (size_t i = 0; i < n; ++i) {
                if (c == 0) data[i].r = from[i].r;
                if (c == 1) data[i].g = from[i].g;
                if (c == 2) data[i].b = from[i].b;
            }
        }
        p->push_result_boolean(true);
        return;
    }

    // Iterations apply to each primitive, e.g. open = min^n followed by max^n.
    auto run = [&](bool dilate, const PIXEL_RGBA* from, PIXEL_RGBA* dst) {
        for (int pass = 0; pass < iterations; ++pass) {
            auto* to = (iterations - pass) % 2 ? dst : tmp.data();
            if (dilate) morph_pass_rgba<true>(from, to, w, h, rx, ry, shape);
            else morph_pass_rgba<false>(from, to, w, h, rx, ry, shape);
            from = to;
        }
    };
    if (op <= 1) {
        run(op == 0, orig.data(), data);
    } else {
        std::vector<PIXEL_RGBA> mid(n);
        if (op == 4) {
            run(true, orig.data(), mid.data());
            run(false, orig.data(), data);
        } else {
            const bool close = op == 3 || op == 6;
            run(close, orig.data(), mid.data());
            run(!close, mid.data(), data);
        }
        if (op >= 4) {
            for (size_t i = 0; i < n; ++i) {
                const auto a = op == 4 ? mid[i] : (op == 5 ? orig[i] : data[i]);
                const auto b = op == 6 ? orig[i] : data[i];
                data[i] = {static_cast<uint8_t>(std::max(0, a.r - b.r)),
                           static_cast<uint8_t>(std::max(0, a.g - b.g)),
                           static_cast<uint8_t>(std::max(0, a.b - b.b)),
                           legacy ? static_cast<uint8_t>(std::max(0, a.a - b.a)) : orig[i].a};
            }
        }
    }
    p->push_result_boolean(true);
    AU2_ABI_END(p)
}

void mod_puppet_deform(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* data = static_cast<PIXEL_RGBA*>(p->get_param_data(0));
    int w = param_int(p, 1, 0), h = param_int(p, 2, 0);
    if (!validate_image_ptr_dims(data, w, h)) { p->set_error("puppet_deform: invalid buffer/dims"); return; }
    auto psrc = param_array_doubles(p, 3, 256);
    auto pdst = param_array_doubles(p, 4, 256);
    int density = std::clamp(param_int(p, 5, 4), 1, 16);
    int mode = std::clamp(param_int(p, 6, 0), 0, 2);
    double alpha = safe_clamp(param_dbl(p, 7, 1.0), 0.25, 4.0, 1.0);

    size_t k = std::min(psrc.size(), pdst.size()) / 2;
    if (k == 0) { p->push_result_boolean(true); return; }
    std::vector<Vec2d> rest(k), target(k);
    for (size_t i = 0; i < k; ++i) {
        rest[i]   = {psrc[i * 2], psrc[i * 2 + 1]};
        target[i] = {pdst[i * 2], pdst[i * 2 + 1]};
    }

    const size_t n = static_cast<size_t>(w) * h;
    std::vector<PIXEL_RGBA> src_copy(data, data + n);
    int step = (w <= 128 && h <= 128 && density <= 4) ? 1 : density;

    if (step == 1) {
        g_pool.parallel_for(h, 8, [&](int y0, int y1) {
            std::vector<double> w_scratch(k);
            for (int y = y0; y < y1; ++y) {
                PIXEL_RGBA* row = data + static_cast<size_t>(y) * w;
                for (int x = 0; x < w; ++x) {
                    Vec2d sp = eval_mls_2d({static_cast<double>(x), static_cast<double>(y)}, target, rest, mode, alpha, w_scratch.data());
                    row[x] = sample_catmull_rom(src_copy.data(), w, h, static_cast<float>(sp.x), static_cast<float>(sp.y));
                }
            }
        });
    } else {
        int gw = (w + step - 1) / step + 1;
        int gh = (h + step - 1) / step + 1;
        std::vector<float> mx(static_cast<size_t>(gw) * gh), my(static_cast<size_t>(gw) * gh);
        g_pool.parallel_for(gh, 4, [&](int gy0, int gy1) {
            std::vector<double> w_scratch(k);
            for (int gy = gy0; gy < gy1; ++gy) {
                int py = std::min(h, gy * step);
                for (int gx = 0; gx < gw; ++gx) {
                    int px = std::min(w, gx * step);
                    Vec2d sp = eval_mls_2d({static_cast<double>(px), static_cast<double>(py)}, target, rest, mode, alpha, w_scratch.data());
                    size_t gi = static_cast<size_t>(gy) * gw + gx;
                    mx[gi] = static_cast<float>(safe_clamp(sp.x, -1e15, 1e15, static_cast<double>(px)));
                    my[gi] = static_cast<float>(safe_clamp(sp.y, -1e15, 1e15, static_cast<double>(py)));
                }
            }
        });
        g_pool.parallel_for(h, 8, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                int gy = y / step, ya = gy * step, yb = std::min(h, ya + step);
                float ty = (yb > ya) ? float(y - ya) / float(yb - ya) : 0.0f;
                size_t r0 = static_cast<size_t>(gy) * gw, r1 = static_cast<size_t>(gy + 1) * gw;
                PIXEL_RGBA* row = data + static_cast<size_t>(y) * w;
                for (int x = 0; x < w; ++x) {
                    int gx = x / step, xa = gx * step, xb = std::min(w, xa + step);
                    float tx = (xb > xa) ? float(x - xa) / float(xb - xa) : 0.0f;
                    float sx = (mx[r0 + gx] * (1.0f - tx) + mx[r0 + gx + 1] * tx) * (1.0f - ty) +
                               (mx[r1 + gx] * (1.0f - tx) + mx[r1 + gx + 1] * tx) * ty;
                    float sy = (my[r0 + gx] * (1.0f - tx) + my[r0 + gx + 1] * tx) * (1.0f - ty) +
                               (my[r1 + gx] * (1.0f - tx) + my[r1 + gx + 1] * tx) * ty;
                    row[x] = sample_catmull_rom(src_copy.data(), w, h, sx, sy);
                }
            }
        });
    }
    p->push_result_boolean(true);
    AU2_ABI_END(p)
}

void mod_extrude_3d(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    const auto* rgba = static_cast<const PIXEL_RGBA*>(p->get_param_data(0));
    int w = param_int(p, 1, 0), h = param_int(p, 2, 0);
    if (!validate_image_ptr_dims(rgba, w, h)) { p->set_error("extrude_3d: invalid buffer/dims"); return; }

    double thickness = safe_clamp(param_dbl(p, 3, 100.0), 0.0, 4000.0, 100.0);
    double thresh    = safe_clamp(param_dbl(p, 4, 128.0), 0.5, 254.5, 128.0);
    double mode      = safe_clamp(param_dbl(p, 5, 0.0), 0.0, 2.0, 0.0);
    double zoom      = safe_clamp(param_dbl(p, 6, 100.0), 0.0, 2000.0, 100.0) * 0.01;
    double eps       = safe_clamp(param_dbl(p, 7, 0.75), 0.0, 16.0, 0.75);
    double crease    = safe_clamp(param_dbl(p, 8, 45.0), 0.0, 180.0, 45.0);
    double cam_x     = safe_finite(param_dbl(p, 9, 0.0), 0.0);
    double cam_y     = safe_finite(param_dbl(p, 10, 0.0), 0.0);
    double cam_z     = safe_finite(param_dbl(p, 11, -1024.0), -1024.0);
    double cos_cr    = std::cos(crease * (PI_D / 180.0));

    const int pw = w + 2, ph = h + 2;
    std::vector<float> field(static_cast<size_t>(pw) * ph, 0.0f);
    for (int y = 0; y < h; ++y) {
        const PIXEL_RGBA* sr = rgba + static_cast<size_t>(y) * w;
        float* dr = field.data() + static_cast<size_t>(y + 1) * pw + 1;
        for (int x = 0; x < w; ++x) dr[x] = static_cast<float>(sr[x].a);
    }

    auto interp = [thresh](double a, double b) noexcept -> double {
        double d = b - a;
        return (std::fabs(d) < 1e-9) ? 0.5 : std::clamp((thresh - a) / d, 0.0, 1.0);
    };
    auto make_e = [&](int x, int y, int eid, double a0, double a1, double a2, double a3, ExtEdgeKey& k, Vec2d& pt) {
        if (eid == 0)      { k = {x, y, 0};     pt = {x + interp(a0, a1) - 0.5, y - 0.5}; }
        else if (eid == 1) { k = {x + 1, y, 1}; pt = {x + 0.5, y + interp(a1, a2) - 0.5}; }
        else if (eid == 2) { k = {x, y + 1, 0}; pt = {x + interp(a3, a2) - 0.5, y + 0.5}; }
        else               { k = {x, y, 1};     pt = {x - 0.5, y + interp(a0, a3) - 0.5}; }
    };
    std::vector<ExtSeg> segs;
    auto emit = [&](int x, int y, int ef, int et, double a0, double a1, double a2, double a3) {
        ExtSeg s{};
        make_e(x, y, ef, a0, a1, a2, a3, s.sk, s.p0);
        make_e(x, y, et, a0, a1, a2, a3, s.ek, s.p1);
        segs.push_back(s);
    };
    for (int y = 0; y < ph - 1; ++y) {
        const float* r0 = field.data() + static_cast<size_t>(y) * pw;
        const float* r1 = r0 + pw;
        for (int x = 0; x < pw - 1; ++x) {
            double a0 = r0[x], a1 = r0[x + 1], a2 = r1[x + 1], a3 = r1[x];
            int m = ((a0 >= thresh) ? 1 : 0) | ((a1 >= thresh) ? 2 : 0) | ((a2 >= thresh) ? 4 : 0) | ((a3 >= thresh) ? 8 : 0);
            if (m == 0 || m == 15) continue;
            switch (m) {
                case 1:  emit(x,y,0,3,a0,a1,a2,a3); break;
                case 2:  emit(x,y,1,0,a0,a1,a2,a3); break;
                case 3:  emit(x,y,1,3,a0,a1,a2,a3); break;
                case 4:  emit(x,y,2,1,a0,a1,a2,a3); break;
                case 5:  if (0.25*(a0+a1+a2+a3)>=thresh) { emit(x,y,0,1,a0,a1,a2,a3); emit(x,y,2,3,a0,a1,a2,a3); }
                         else { emit(x,y,0,3,a0,a1,a2,a3); emit(x,y,2,1,a0,a1,a2,a3); } break;
                case 6:  emit(x,y,2,0,a0,a1,a2,a3); break;
                case 7:  emit(x,y,2,3,a0,a1,a2,a3); break;
                case 8:  emit(x,y,3,2,a0,a1,a2,a3); break;
                case 9:  emit(x,y,0,2,a0,a1,a2,a3); break;
                case 10: if (0.25*(a0+a1+a2+a3)>=thresh) { emit(x,y,1,2,a0,a1,a2,a3); emit(x,y,3,0,a0,a1,a2,a3); }
                         else { emit(x,y,1,0,a0,a1,a2,a3); emit(x,y,3,2,a0,a1,a2,a3); } break;
                case 11: emit(x,y,1,2,a0,a1,a2,a3); break;
                case 12: emit(x,y,3,1,a0,a1,a2,a3); break;
                case 13: emit(x,y,0,1,a0,a1,a2,a3); break;
                case 14: emit(x,y,3,0,a0,a1,a2,a3); break;
            }
        }
    }

    auto res = std::make_unique<Extrude3DResult>();
    if (!segs.empty()) {
        std::unordered_map<ExtEdgeKey, std::vector<size_t>, ExtEdgeHash> smap;
        smap.reserve(segs.size() * 2);
        for (size_t i = 0; i < segs.size(); ++i) smap[segs[i].sk].push_back(i);

        std::vector<std::vector<Vec2d>> loops;
        for (size_t i = 0; i < segs.size(); ++i) {
            if (segs[i].used) continue;
            std::vector<Vec2d> loop;
            size_t cur = i;
            while (!segs[cur].used) {
                segs[cur].used = true;
                loop.push_back(segs[cur].p0);
                auto it = smap.find(segs[cur].ek);
                if (it == smap.end()) break;
                size_t nxt = SIZE_MAX;
                for (size_t cand : it->second) { if (!segs[cand].used) { nxt = cand; break; } }
                if (nxt == SIZE_MAX) break;
                cur = nxt;
            }
            if (loop.size() >= 3) loops.push_back(simplify_closed_dp(loop, eps));
        }

        double z_front = (mode <= 1.0) ? (-0.5 * thickness * (1.0 - mode)) : (-thickness * (mode - 1.0));
        double z_back = z_front + thickness;
        double hw = w * 0.5, hh = h * 0.5;
        struct DI { double d2; int idx; };
        std::vector<DI> dlist;
        int qidx = 0;
        for (const auto& loop : loops) {
            size_t ln = loop.size();
            if (ln < 3) continue;
            std::vector<Vec2d> en(ln);
            for (size_t i = 0; i < ln; ++i) {
                double dx = loop[(i + 1) % ln].x - loop[i].x, dy = loop[(i + 1) % ln].y - loop[i].y;
                double l = std::hypot(dx, dy);
                en[i] = (l > 1e-12) ? Vec2d{dy / l, -dx / l} : Vec2d{0.0, -1.0};
            }
            for (size_t i = 0; i < ln; ++i) {
                size_t pe = (i + ln - 1) % ln, ne = (i + 1) % ln;
                Vec2d vn0 = en[i], vn1 = en[i];
                if (en[pe].x * en[i].x + en[pe].y * en[i].y >= cos_cr) {
                    double sx = en[pe].x + en[i].x, sy = en[pe].y + en[i].y, sl = std::hypot(sx, sy);
                    if (sl > 1e-12) vn0 = {sx / sl, sy / sl};
                }
                if (en[i].x * en[ne].x + en[i].y * en[ne].y >= cos_cr) {
                    double sx = en[i].x + en[ne].x, sy = en[i].y + en[ne].y, sl = std::hypot(sx, sy);
                    if (sl > 1e-12) vn1 = {sx / sl, sy / sl};
                }
                const auto& a = loop[i]; const auto& b = loop[ne];
                double ax = (a.x - hw) * zoom, ay = (a.y - hh) * zoom;
                double bx = (b.x - hw) * zoom, by = (b.y - hh) * zoom;
                double zf = z_front * zoom, zb = z_back * zoom;
                res->verts.insert(res->verts.end(), {ax, ay, zf, bx, by, zf, bx, by, zb, ax, ay, zb});
                double ua = std::clamp(a.x - en[i].x * 0.5, 0.0, double(w - 1));
                double va = std::clamp(a.y - en[i].y * 0.5, 0.0, double(h - 1));
                double ub = std::clamp(b.x - en[i].x * 0.5, 0.0, double(w - 1));
                double vb = std::clamp(b.y - en[i].y * 0.5, 0.0, double(h - 1));
                res->uvs.insert(res->uvs.end(), {ua, va, ub, vb, ub, vb, ua, va});
                res->normals.insert(res->normals.end(), {en[i].x, en[i].y, 0.0});
                res->vnormals.insert(res->vnormals.end(), {vn0.x, vn0.y, 0.0, vn1.x, vn1.y, 0.0});
                double mx = 0.5 * (ax + bx) - cam_x, my = 0.5 * (ay + by) - cam_y, mz = 0.5 * (zf + zb) - cam_z;
                dlist.push_back({mx * mx + my * my + mz * mz, qidx + 1});
                ++qidx;
            }
        }
        std::sort(dlist.begin(), dlist.end(), [](const DI& x, const DI& y) { return x.d2 > y.d2; });
        res->quad_count = qidx;
        res->order.resize(dlist.size());
        for (size_t i = 0; i < dlist.size(); ++i) res->order[i] = dlist[i].idx;
    }

    if (host_has_meta_table(p)) {
        p->push_result_meta_table(g_extrude3d_meta, res.release());
    } else {
        p->push_result_int(res->quad_count);
        p->push_result_array_double(res->verts.empty() ? nullptr : res->verts.data(), static_cast<int>(res->verts.size()));
        p->push_result_array_double(res->uvs.empty() ? nullptr : res->uvs.data(), static_cast<int>(res->uvs.size()));
        p->push_result_array_double(res->normals.empty() ? nullptr : res->normals.data(), static_cast<int>(res->normals.size()));
        p->push_result_array_int(res->order.empty() ? nullptr : res->order.data(), static_cast<int>(res->order.size()));
    }
    AU2_ABI_END(p)
}

void mod_vmd_load(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    const char* path = param_str(p, 0, "");
    std::string raw;
    if (!read_file_utf8_path(path, raw, 256ULL * 1024ULL * 1024ULL) || raw.size() <= 40) {
        p->push_result_double(-1.0);
        p->push_result_int(0);
        return;
    }
    auto res = std::make_shared<VmdCameraResource>();
    size_t off = 0;
    res->header.assign(raw.data(), 30);
    if (auto nul = res->header.find('\0'); nul != std::string::npos) res->header.resize(nul);
    off += 30;
    size_t model_len = (res->header.find("0002") != std::string::npos) ? 20 : 10;
    if (off + model_len > raw.size()) { p->push_result_double(-1.0); p->push_result_int(0); return; }
    res->modelname.assign(raw.data() + off, model_len);
    if (auto nul = res->modelname.find('\0'); nul != std::string::npos) res->modelname.resize(nul);
    off += model_len;

    uint32_t bone_cnt = 0, morph_cnt = 0, cam_cnt = 0;
    if (!read_u32_le(raw, off, bone_cnt) || uint64_t(bone_cnt) * 111ULL > raw.size() - off) {
        p->push_result_double(-1.0); p->push_result_int(0); return;
    }
    off += static_cast<size_t>(uint64_t(bone_cnt) * 111ULL);
    if (!read_u32_le(raw, off, morph_cnt) || uint64_t(morph_cnt) * 23ULL > raw.size() - off) {
        p->push_result_double(-1.0); p->push_result_int(0); return;
    }
    off += static_cast<size_t>(uint64_t(morph_cnt) * 23ULL);
    if (!read_u32_le(raw, off, cam_cnt)) {
        p->push_result_double(-1.0); p->push_result_int(0); return;
    }
    uint64_t max_cam = (raw.size() - off) / 61ULL;
    if (cam_cnt > max_cam) cam_cnt = static_cast<uint32_t>(max_cam);
    res->keys.reserve(cam_cnt);
    for (uint32_t i = 0; i < cam_cnt; ++i) {
        VmdCamKey k{};
        read_u32_le(raw, off, k.frame);
        read_f32_le(raw, off, k.distance);
        read_f32_le(raw, off, k.pos[0]);
        read_f32_le(raw, off, k.pos[1]);
        read_f32_le(raw, off, k.pos[2]);
        read_f32_le(raw, off, k.rot[0]);
        read_f32_le(raw, off, k.rot[1]);
        read_f32_le(raw, off, k.rot[2]);
        if (!std::isfinite(k.distance)) k.distance = -45.0f;
        for (int a = 0; a < 3; ++a) {
            if (!std::isfinite(k.pos[a])) k.pos[a] = 0.0f;
            if (!std::isfinite(k.rot[a])) k.rot[a] = 0.0f;
        }
        for (int c = 0; c < 6; ++c) {
            for (int j = 0; j < 4; ++j) {
                k.bz[c][j] = static_cast<uint8_t>(raw[off + c * 4 + j]) / 127.0;
            }
        }
        off += 24;
        read_u32_le(raw, off, k.view_angle);
        k.perspective = static_cast<uint8_t>(raw[off++]);
        res->keys.push_back(k);
    }
    std::stable_sort(res->keys.begin(), res->keys.end(), [](const VmdCamKey& a, const VmdCamKey& b) {
        return a.frame < b.frame;
    });
    int cnt = static_cast<int>(res->keys.size());
    OpaqueHandle h = g_handles.insert(HandleKind::VmdCamera, std::move(res));
    p->push_result_double(h.to_double());
    p->push_result_int(cnt);
    AU2_ABI_END(p)
}

void mod_vmd_get_camera(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto vmd = g_handles.get<VmdCameraResource>(param_dbl(p, 0, -1.0), HandleKind::VmdCamera);
    if (!vmd) { p->set_error("vmd_get_camera: invalid handle"); return; }
    double frame = safe_finite(param_dbl(p, 1, 0.0), 0.0);
    double scale = safe_clamp(param_dbl(p, 2, 30.0), 1e-4, 1e4, 30.0);

    double px = 0.0, py = 0.0, pz = 0.0, rx = 0.0, ry = 0.0, rz = 0.0, dist = -45.0, fov = 30.0;
    {
        std::lock_guard lk(vmd->mtx);
        const auto& keys = vmd->keys;
        if (!keys.empty()) {
            if (frame <= static_cast<double>(keys.front().frame)) {
                const auto& k = keys.front();
                px = k.pos[0]; py = k.pos[1]; pz = k.pos[2]; rx = k.rot[0]; ry = k.rot[1]; rz = k.rot[2];
                dist = k.distance; fov = k.view_angle;
            } else if (frame >= static_cast<double>(keys.back().frame)) {
                const auto& k = keys.back();
                px = k.pos[0]; py = k.pos[1]; pz = k.pos[2]; rx = k.rot[0]; ry = k.rot[1]; rz = k.rot[2];
                dist = k.distance; fov = k.view_angle;
            } else {
                auto it = std::upper_bound(keys.begin(), keys.end(), frame,
                    [](double f, const VmdCamKey& k) { return f < static_cast<double>(k.frame); });
                if (it == keys.begin()) {
                    const auto& k = keys.front();
                    px = k.pos[0]; py = k.pos[1]; pz = k.pos[2]; rx = k.rot[0]; ry = k.rot[1]; rz = k.rot[2];
                    dist = k.distance; fov = k.view_angle;
                } else if (it == keys.end()) {
                    const auto& k = keys.back();
                    px = k.pos[0]; py = k.pos[1]; pz = k.pos[2]; rx = k.rot[0]; ry = k.rot[1]; rz = k.rot[2];
                    dist = k.distance; fov = k.view_angle;
                } else {
                    const auto& k1 = *it;
                    const auto& k0 = *(it - 1);
                    double df = static_cast<double>(k1.frame - k0.frame);
                    if (df <= 1.0) {
                        const auto& k = (frame >= static_cast<double>(k1.frame)) ? k1 : k0;
                        px = k.pos[0]; py = k.pos[1]; pz = k.pos[2]; rx = k.rot[0]; ry = k.rot[1]; rz = k.rot[2];
                        dist = k.distance; fov = k.view_angle;
                    } else {
                        double t = (frame - static_cast<double>(k0.frame)) / df;
                        double tx = eval_vmd_bezier_horner(t, k1.bz[0][0], k1.bz[0][1], k1.bz[0][2], k1.bz[0][3]);
                        double ty = eval_vmd_bezier_horner(t, k1.bz[1][0], k1.bz[1][1], k1.bz[1][2], k1.bz[1][3]);
                        double tz = eval_vmd_bezier_horner(t, k1.bz[2][0], k1.bz[2][1], k1.bz[2][2], k1.bz[2][3]);
                        double tr = eval_vmd_bezier_horner(t, k1.bz[3][0], k1.bz[3][1], k1.bz[3][2], k1.bz[3][3]);
                        double td = eval_vmd_bezier_horner(t, k1.bz[4][0], k1.bz[4][1], k1.bz[4][2], k1.bz[4][3]);
                        double tf = eval_vmd_bezier_horner(t, k1.bz[5][0], k1.bz[5][1], k1.bz[5][2], k1.bz[5][3]);
                        px = double(k0.pos[0]) + (double(k1.pos[0]) - double(k0.pos[0])) * tx;
                        py = double(k0.pos[1]) + (double(k1.pos[1]) - double(k0.pos[1])) * ty;
                        pz = double(k0.pos[2]) + (double(k1.pos[2]) - double(k0.pos[2])) * tz;
                        rx = double(k0.rot[0]) + (double(k1.rot[0]) - double(k0.rot[0])) * tr;
                        ry = double(k0.rot[1]) + (double(k1.rot[1]) - double(k0.rot[1])) * tr;
                        rz = double(k0.rot[2]) + (double(k1.rot[2]) - double(k0.rot[2])) * tr;
                        dist = double(k0.distance) + (double(k1.distance) - double(k0.distance)) * td;
                        fov = double(k0.view_angle) + (double(k1.view_angle) - double(k0.view_angle)) * tf;
                    }
                }
            }
        }
    }
    double tx = px * scale, ty = -py * scale, tz = pz * scale;
    double cx = std::cos(rx), sx = std::sin(rx), cy = std::cos(ry), sy = std::sin(ry);
    double ds = dist * scale;
    double vals[9] = {
        tx - sy * cx * ds,
        ty - sx * ds,
        tz + cy * cx * ds,
        tx, ty, tz,
        rz * (180.0 / PI_D),
        cx,
        std::max(1.0, fov)
    };
    static LPCSTR names[9] = {"x", "y", "z", "tx", "ty", "tz", "rz", "srvt", "viewAngle"};
    p->push_result_table_double(names, vals, 9);
    AU2_ABI_END(p)
}

void mod_vmd_free(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    p->push_result_boolean(g_handles.destroy(param_dbl(p, 0, -1.0)));
    AU2_ABI_END(p)
}

void mod_dir_list(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    std::wstring dir = utf8_to_wide_path(param_str(p, 0, ""));
    std::wstring ext = utf8_to_wide_path(param_str(p, 1, ""));
    if (dir.empty()) { p->push_result_array_string(nullptr, 0); return; }
    while (!dir.empty() && (dir.back() == L'\\' || dir.back() == L'/')) dir.pop_back();
    std::wstring pattern = dir + L"\\*";

    for (auto& ch : ext) ch = static_cast<wchar_t>(std::towlower(ch));
    if (!ext.empty() && ext.front() != L'.') ext.insert(ext.begin(), L'.');

    WIN32_FIND_DATAW fd{};
    struct FindGuard {
        HANDLE h = INVALID_HANDLE_VALUE;
        ~FindGuard() noexcept { if (h != INVALID_HANDLE_VALUE) FindClose(h); }
    } fg{ FindFirstFileW(pattern.c_str(), &fd) };

    std::vector<std::string> files;
    if (fg.h != INVALID_HANDLE_VALUE) {
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            std::wstring name(fd.cFileName);
            if (!ext.empty()) {
                std::wstring low = name;
                for (auto& ch : low) ch = static_cast<wchar_t>(std::towlower(ch));
                if (low.size() < ext.size() || low.compare(low.size() - ext.size(), ext.size(), ext) != 0) continue;
            }
            files.push_back(wide_to_utf8_str((dir + L"\\" + name).c_str()));
            if (files.size() >= 65536) break;
        } while (FindNextFileW(fg.h, &fd));
    }
    std::sort(files.begin(), files.end());
    std::vector<LPCSTR> ptrs(files.size());
    for (size_t i = 0; i < files.size(); ++i) ptrs[i] = files[i].c_str();
    p->push_result_array_string(ptrs.empty() ? nullptr : ptrs.data(), static_cast<int>(ptrs.size()));
    AU2_ABI_END(p)
}

void mod_save_png(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    const auto* data = static_cast<const PIXEL_RGBA*>(p->get_param_data(0));
    int w = param_int(p, 1, 0), h = param_int(p, 2, 0);
    std::wstring wpath = utf8_to_wide_path(param_str(p, 3, ""));
    if (!validate_image_ptr_dims(data, w, h) || wpath.empty()) {
        p->push_result_boolean(false);
        return;
    }

    ComScope com;
    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(factory.put()))) || !factory) {
        p->push_result_boolean(false);
        return;
    }
    ComPtr<IWICStream> stream;
    if (FAILED(factory->CreateStream(stream.put())) || FAILED(stream->InitializeFromFilename(wpath.c_str(), GENERIC_WRITE))) {
        p->push_result_boolean(false);
        return;
    }
    ComPtr<IWICBitmapEncoder> enc;
    if (FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, enc.put())) ||
        FAILED(enc->Initialize(stream.p, WICBitmapEncoderNoCache))) {
        p->push_result_boolean(false);
        return;
    }
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2> props;
    if (FAILED(enc->CreateNewFrame(frame.put(), props.put())) ||
        FAILED(frame->Initialize(props.p)) ||
        FAILED(frame->SetSize(static_cast<UINT>(w), static_cast<UINT>(h)))) {
        p->push_result_boolean(false);
        return;
    }
    WICPixelFormatGUID pf = GUID_WICPixelFormat32bppBGRA;
    if (FAILED(frame->SetPixelFormat(&pf))) { p->push_result_boolean(false); return; }

    const size_t px_n = static_cast<size_t>(w) * h;
    const size_t stride = static_cast<size_t>(w) * 4u;
    const size_t total = px_n * 4u;
    if (stride > UINT32_MAX || total > UINT32_MAX) { p->push_result_boolean(false); return; }

    std::vector<uint8_t> bgra(total);
    for (size_t i = 0; i < px_n; ++i) {
        bgra[i * 4 + 0] = data[i].b;
        bgra[i * 4 + 1] = data[i].g;
        bgra[i * 4 + 2] = data[i].r;
        bgra[i * 4 + 3] = data[i].a;
    }
    bool ok = SUCCEEDED(frame->WritePixels(static_cast<UINT>(h), static_cast<UINT>(stride), static_cast<UINT>(total), bgra.data())) &&
              SUCCEEDED(frame->Commit()) && SUCCEEDED(enc->Commit());
    p->push_result_boolean(ok);
    AU2_ABI_END(p)
}

void mod_load_image_wic(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    std::wstring wpath = utf8_to_wide_path(param_str(p, 0, ""));
    if (wpath.empty()) { p->push_result_boolean(false); p->push_result_int(0); p->push_result_int(0); return; }

    ComScope com;
    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(factory.put()))) || !factory) {
        p->push_result_boolean(false); p->push_result_int(0); p->push_result_int(0); return;
    }
    ComPtr<IWICBitmapDecoder> dec;
    if (FAILED(factory->CreateDecoderFromFilename(wpath.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, dec.put())) || !dec) {
        p->push_result_boolean(false); p->push_result_int(0); p->push_result_int(0); return;
    }
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(dec->GetFrame(0, frame.put())) || !frame) {
        p->push_result_boolean(false); p->push_result_int(0); p->push_result_int(0); return;
    }
    UINT uw = 0, uh = 0;
    frame->GetSize(&uw, &uh);
    int sw = static_cast<int>(uw), sh = static_cast<int>(uh);
    if (!validate_image_dims(sw, sh)) {
        p->push_result_boolean(false); p->push_result_int(0); p->push_result_int(0); return;
    }

    auto* dst = (p->get_param_num() >= 2 && p->get_param_data) ? static_cast<PIXEL_RGBA*>(p->get_param_data(1)) : nullptr;
    if (!dst) {
        p->push_result_boolean(true);
        p->push_result_int(sw);
        p->push_result_int(sh);
        return;
    }
    int dw = param_int(p, 2, sw);
    int dh = param_int(p, 3, sh);
    if (!validate_image_dims(dw, dh)) {
        p->push_result_boolean(false); p->push_result_int(sw); p->push_result_int(sh); return;
    }

    ComPtr<IWICFormatConverter> conv;
    if (FAILED(factory->CreateFormatConverter(conv.put())) ||
        FAILED(conv->Initialize(frame.p, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
        p->push_result_boolean(false); p->push_result_int(sw); p->push_result_int(sh); return;
    }
    const size_t px_n = static_cast<size_t>(sw) * sh;
    const size_t stride = static_cast<size_t>(sw) * 4u;
    const size_t total = px_n * 4u;
    std::vector<uint8_t> bgra(total);
    if (FAILED(conv->CopyPixels(nullptr, static_cast<UINT>(stride), static_cast<UINT>(total), bgra.data()))) {
        p->push_result_boolean(false); p->push_result_int(sw); p->push_result_int(sh); return;
    }
    if (sw == dw && sh == dh) {
        for (size_t i = 0; i < px_n; ++i) {
            dst[i] = {bgra[i * 4 + 2], bgra[i * 4 + 1], bgra[i * 4 + 0], bgra[i * 4 + 3]};
        }
    } else {
        std::vector<PIXEL_RGBA> tmp(px_n);
        for (size_t i = 0; i < px_n; ++i) {
            tmp[i] = {bgra[i * 4 + 2], bgra[i * 4 + 1], bgra[i * 4 + 0], bgra[i * 4 + 3]};
        }
        resize_rgba_polyphase(tmp.data(), sw, sh, dst, dw, dh, 4);
    }
    p->push_result_boolean(true);
    p->push_result_int(sw);
    p->push_result_int(sh);
    AU2_ABI_END(p)
}

void mod_prime_sieve(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    int n = std::clamp(param_int(p, 0, 0), 0, 5000000);
    if (n < 2) { p->push_result_array_int(nullptr, 0); return; }
    std::vector<int> primes;
    primes.push_back(2);
    int half = (n - 1) / 2;
    std::vector<uint8_t> is_comp(static_cast<size_t>(half + 1), 0);
    int limit = static_cast<int>(std::sqrt(static_cast<double>(n)));
    for (int i = 1; 2 * i + 1 <= limit; ++i) {
        if (!is_comp[static_cast<size_t>(i)]) {
            int pval = 2 * i + 1;
            for (int j = (pval * pval - 1) / 2; j <= half; j += pval) {
                is_comp[static_cast<size_t>(j)] = 1;
            }
        }
    }
    for (int i = 1; i <= half; ++i) {
        if (!is_comp[static_cast<size_t>(i)]) primes.push_back(2 * i + 1);
    }
    p->push_result_array_int(primes.data(), static_cast<int>(primes.size()));
    AU2_ABI_END(p)
}

void mod_clipboard_get(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    ClipboardGuard cb;
    if (!cb.open) { p->push_result_string(""); return; }
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    if (!h) { p->push_result_string(""); return; }
    GlobalLockGuard gl(static_cast<HGLOBAL>(h));
    if (!gl.ptr) { p->push_result_string(""); return; }
    std::string utf8 = wide_to_utf8_str(static_cast<const wchar_t*>(gl.ptr));
    p->push_result_string(utf8.c_str());
    AU2_ABI_END(p)
}

void mod_clipboard_set(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    std::wstring wtxt = utf8_to_wide_path(param_str(p, 0, ""));
    ClipboardGuard cb;
    if (!cb.open || !EmptyClipboard()) { p->push_result_boolean(false); return; }
    size_t bytes = (wtxt.size() + 1) * sizeof(wchar_t);
    HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!hg) { p->push_result_boolean(false); return; }
    {
        GlobalLockGuard gl(hg);
        if (!gl.ptr) { GlobalFree(hg); p->push_result_boolean(false); return; }
        std::memcpy(gl.ptr, wtxt.c_str(), bytes);
    }
    if (!SetClipboardData(CF_UNICODETEXT, hg)) {
        GlobalFree(hg);
        p->push_result_boolean(false);
        return;
    }
    p->push_result_boolean(true);
    AU2_ABI_END(p)
}

void mod_ccl_label(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    const auto* data = static_cast<const PIXEL_RGBA*>(p->get_param_data(0));
    int w = param_int(p, 1, 0), h = param_int(p, 2, 0);
    if (!validate_image_ptr_dims(data, w, h)) { p->set_error("ccl_label: invalid buffer/dims"); return; }
    int thresh = std::clamp(param_int(p, 3, 128), 1, 255);
    int conn = (param_int(p, 4, 8) == 4) ? 4 : 8;

    const size_t n = static_cast<size_t>(w) * h;
    auto res = std::make_unique<CclResult>();
    res->labels.assign(n, 0);

    std::vector<int> parent;
    parent.reserve(1024);
    parent.push_back(0);
    auto find_root = [&](int x) noexcept {
        while (parent[static_cast<size_t>(x)] != x) {
            parent[static_cast<size_t>(x)] = parent[static_cast<size_t>(parent[static_cast<size_t>(x)])];
            x = parent[static_cast<size_t>(x)];
        }
        return x;
    };
    auto unite = [&](int a, int b) noexcept {
        a = find_root(a); b = find_root(b);
        if (a == b) return a;
        if (a < b) { parent[static_cast<size_t>(b)] = a; return a; }
        parent[static_cast<size_t>(a)] = b; return b;
    };

    for (int y = 0; y < h; ++y) {
        size_t row = static_cast<size_t>(y) * w;
        for (int x = 0; x < w; ++x) {
            if (data[row + x].a < thresh) continue;
            int best = 0;
            auto chk = [&](int lbl) {
                if (lbl > 0) best = (best == 0) ? find_root(lbl) : unite(best, lbl);
            };
            if (x > 0) chk(res->labels[row + x - 1]);
            if (y > 0) {
                chk(res->labels[row - w + x]);
                if (conn == 8) {
                    if (x > 0) chk(res->labels[row - w + x - 1]);
                    if (x + 1 < w) chk(res->labels[row - w + x + 1]);
                }
            }
            if (best == 0) {
                best = static_cast<int>(parent.size());
                parent.push_back(best);
            }
            res->labels[row + x] = best;
        }
    }

    std::vector<int> remap(parent.size(), 0);
    int next_id = 0;
    for (size_t i = 1; i < parent.size(); ++i) {
        int r = find_root(static_cast<int>(i));
        if (remap[static_cast<size_t>(r)] == 0) remap[static_cast<size_t>(r)] = ++next_id;
        remap[i] = remap[static_cast<size_t>(r)];
    }

    res->num_labels = next_id;
    res->areas.assign(static_cast<size_t>(next_id), 0);
    res->bboxes.assign(static_cast<size_t>(next_id) * 4u, 0);
    std::vector<double> sx(static_cast<size_t>(next_id), 0.0), sy(static_cast<size_t>(next_id), 0.0);
    for (int i = 0; i < next_id; ++i) {
        res->bboxes[static_cast<size_t>(i) * 4 + 0] = w;
        res->bboxes[static_cast<size_t>(i) * 4 + 1] = h;
        res->bboxes[static_cast<size_t>(i) * 4 + 2] = -1;
        res->bboxes[static_cast<size_t>(i) * 4 + 3] = -1;
    }

    for (int y = 0; y < h; ++y) {
        size_t row = static_cast<size_t>(y) * w;
        for (int x = 0; x < w; ++x) {
            int lbl = res->labels[row + x];
            if (lbl > 0) {
                int id = remap[static_cast<size_t>(lbl)];
                res->labels[row + x] = id;
                size_t k = static_cast<size_t>(id - 1);
                res->areas[k]++;
                sx[k] += x; sy[k] += y;
                res->bboxes[k * 4 + 0] = std::min(res->bboxes[k * 4 + 0], x);
                res->bboxes[k * 4 + 1] = std::min(res->bboxes[k * 4 + 1], y);
                res->bboxes[k * 4 + 2] = std::max(res->bboxes[k * 4 + 2], x);
                res->bboxes[k * 4 + 3] = std::max(res->bboxes[k * 4 + 3], y);
            }
        }
    }
    res->centroids.resize(static_cast<size_t>(next_id) * 2u);
    for (int i = 0; i < next_id; ++i) {
        double a = std::max(1, res->areas[static_cast<size_t>(i)]);
        res->centroids[static_cast<size_t>(i) * 2 + 0] = sx[static_cast<size_t>(i)] / a;
        res->centroids[static_cast<size_t>(i) * 2 + 1] = sy[static_cast<size_t>(i)] / a;
    }

    if (host_has_meta_table(p)) {
        p->push_result_meta_table(g_ccl_meta, res.release());
    } else {
        p->push_result_int(res->num_labels);
        p->push_result_array_int(res->areas.empty() ? nullptr : res->areas.data(), static_cast<int>(res->areas.size()));
        p->push_result_array_int(res->bboxes.empty() ? nullptr : res->bboxes.data(), static_cast<int>(res->bboxes.size()));
    }
    AU2_ABI_END(p)
}

void mod_kmeans_oklab(SCRIPT_MODULE_PARAM* p) {
    AU2_ABI_BEGIN
    auto* data = static_cast<PIXEL_RGBA*>(p->get_param_data(0));
    int w = param_int(p, 1, 0), h = param_int(p, 2, 0);
    if (!validate_image_ptr_dims(data, w, h)) { p->set_error("kmeans_oklab: invalid buffer/dims"); return; }
    int K = std::clamp(param_int(p, 3, 8), 1, 64);
    int max_iter = std::clamp(param_int(p, 4, 15), 1, 50);
    bool apply = param_bool(p, 5, false);

    const size_t n = static_cast<size_t>(w) * h;
    std::vector<float> L(n), A(n), B(n);
    active_simd().rgba_to_oklab_batch(data, static_cast<int>(n), L.data(), A.data(), B.data());

    int low = std::clamp(param_int(p, 6, 0), 0, 255);
    int high = std::clamp(param_int(p, 7, 255), 0, 255);
    if (low > high) std::swap(low, high);
    auto eligible = [low, high](PIXEL_RGBA px) {
        const int y = (54*px.r + 183*px.g + 19*px.b + 128) >> 8;
        return px.a && y >= low && y <= high;
    };
    // Deterministic subsampling for clustering (up to 16384 visible pixels)
    std::vector<size_t> samples;
    size_t step = std::max<size_t>(1, n / 16384u);
    samples.reserve(std::min<size_t>(n, 16384u));
    for (size_t i = 0; i < n; i += step) {
        if (eligible(data[i])) samples.push_back(i);
    }
    if (samples.empty()) {
        for (size_t i = 0; i < n && samples.size() < 16384; ++i)
            if (eligible(data[i])) samples.push_back(i);
        if (samples.empty()) samples.push_back(0);
    }
    int ns = static_cast<int>(samples.size());
    K = std::min(K, std::max(1, ns));

    // Deterministic K-Means++ initialization
    std::vector<float> cL(static_cast<size_t>(K)), cA(static_cast<size_t>(K)), cB(static_cast<size_t>(K));
    cL[0] = L[samples[0]]; cA[0] = A[samples[0]]; cB[0] = B[samples[0]];
    std::vector<float> min_d2(static_cast<size_t>(ns), 1e30f);
    for (int k = 1; k < K; ++k) {
        int best_i = 0;
        float best_d = -1.0f;
        for (int i = 0; i < ns; ++i) {
            size_t idx = samples[static_cast<size_t>(i)];
            float dL = L[idx] - cL[static_cast<size_t>(k - 1)];
            float dA = A[idx] - cA[static_cast<size_t>(k - 1)];
            float dB = B[idx] - cB[static_cast<size_t>(k - 1)];
            float d2 = dL * dL + dA * dA + dB * dB;
            if (d2 < min_d2[static_cast<size_t>(i)]) min_d2[static_cast<size_t>(i)] = d2;
            if (min_d2[static_cast<size_t>(i)] > best_d) { best_d = min_d2[static_cast<size_t>(i)]; best_i = i; }
        }
        size_t idx = samples[static_cast<size_t>(best_i)];
        cL[static_cast<size_t>(k)] = L[idx];
        cA[static_cast<size_t>(k)] = A[idx];
        cB[static_cast<size_t>(k)] = B[idx];
    }

    std::vector<int> counts(static_cast<size_t>(K), 0);
    for (int it = 0; it < max_iter; ++it) {
        std::vector<double> sL(static_cast<size_t>(K), 0.0), sA(static_cast<size_t>(K), 0.0), sB(static_cast<size_t>(K), 0.0);
        std::fill(counts.begin(), counts.end(), 0);
        for (int i = 0; i < ns; ++i) {
            size_t idx = samples[static_cast<size_t>(i)];
            int best = 0; float bd = 1e30f;
            for (int k = 0; k < K; ++k) {
                float dL = L[idx] - cL[static_cast<size_t>(k)];
                float dA = A[idx] - cA[static_cast<size_t>(k)];
                float dB = B[idx] - cB[static_cast<size_t>(k)];
                float d2 = dL * dL + dA * dA + dB * dB;
                if (d2 < bd) { bd = d2; best = k; }
            }
            sL[static_cast<size_t>(best)] += L[idx];
            sA[static_cast<size_t>(best)] += A[idx];
            sB[static_cast<size_t>(best)] += B[idx];
            counts[static_cast<size_t>(best)]++;
        }
        double move = 0.0;
        for (int k = 0; k < K; ++k) {
            if (counts[static_cast<size_t>(k)] > 0) {
                float nL = static_cast<float>(sL[static_cast<size_t>(k)] / counts[static_cast<size_t>(k)]);
                float nA = static_cast<float>(sA[static_cast<size_t>(k)] / counts[static_cast<size_t>(k)]);
                float nB = static_cast<float>(sB[static_cast<size_t>(k)] / counts[static_cast<size_t>(k)]);
                move += std::fabs(nL - cL[static_cast<size_t>(k)]) + std::fabs(nA - cA[static_cast<size_t>(k)]) + std::fabs(nB - cB[static_cast<size_t>(k)]);
                cL[static_cast<size_t>(k)] = nL; cA[static_cast<size_t>(k)] = nA; cB[static_cast<size_t>(k)] = nB;
            }
        }
        if (move < 1e-4) break;
    }

    std::vector<PIXEL_RGBA> pal(static_cast<size_t>(K));
    active_simd().oklab_to_rgba_batch(cL.data(), cA.data(), cB.data(), nullptr, K, pal.data());

    if (apply) {
        g_pool.parallel_for(h, 8, [&](int y0, int y1) {
            for (int y = y0; y < y1; ++y) {
                size_t row = static_cast<size_t>(y) * w;
                for (int x = 0; x < w; ++x) {
                    size_t idx = row + x;
                    int best = 0; float bd = 1e30f;
                    for (int k = 0; k < K; ++k) {
                        float dL = L[idx] - cL[static_cast<size_t>(k)];
                        float dA = A[idx] - cA[static_cast<size_t>(k)];
                        float dB = B[idx] - cB[static_cast<size_t>(k)];
                        float d2 = dL * dL + dA * dA + dB * dB;
                        if (d2 < bd) { bd = d2; best = k; }
                    }
                    uint8_t orig_a = data[idx].a;
                    if (!eligible(data[idx])) continue;
                    data[idx] = pal[static_cast<size_t>(best)];
                    data[idx].a = orig_a;
                }
            }
        });
    }

    std::vector<int> pal_rgb(static_cast<size_t>(K) * 3u);
    for (int k = 0; k < K; ++k) {
        pal_rgb[static_cast<size_t>(k) * 3 + 0] = pal[static_cast<size_t>(k)].r;
        pal_rgb[static_cast<size_t>(k) * 3 + 1] = pal[static_cast<size_t>(k)].g;
        pal_rgb[static_cast<size_t>(k) * 3 + 2] = pal[static_cast<size_t>(k)].b;
    }
    p->push_result_array_int(pal_rgb.data(), static_cast<int>(pal_rgb.size()));
    p->push_result_array_int(counts.data(), K);
    AU2_ABI_END(p)
}

} // namespace sgfx
