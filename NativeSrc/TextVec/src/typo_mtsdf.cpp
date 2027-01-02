#include "typo_mtsdf.hpp"

#include <d2d1.h>
#include <dwrite_3.h>

namespace textvec {

using Microsoft::WRL::ComPtr;

namespace {

constexpr float kRefEmSize = 100.0f;

using FnDWriteCreateFactory = HRESULT (WINAPI*)(DWRITE_FACTORY_TYPE, REFIID, IUnknown**);

uint64_t fnv1a_bytes(uint64_t h, const void* data, size_t len) noexcept {
    const auto* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < len; ++i) {
        h ^= static_cast<uint64_t>(p[i]);
        h *= 1099511628211ULL;
    }
    return (h == 0ULL) ? 1ULL : h;
}

template <typename T>
uint64_t fnv1a_val(uint64_t h, const T& v) noexcept {
    return fnv1a_bytes(h, &v, sizeof(T));
}

class OutlineGeometrySink final : public IDWriteGeometrySink {
public:
    std::vector<PathSubContour> contours;
    bool                        oom = false;

    // IUnknown (stack-allocated non-heap sink, refcount inert)
    ULONG STDMETHODCALLTYPE AddRef() noexcept override { return 1; }
    ULONG STDMETHODCALLTYPE Release() noexcept override { return 1; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) noexcept override {
        if (!ppv) return E_POINTER;
        if (riid == __uuidof(IUnknown) ||
            riid == __uuidof(ID2D1SimplifiedGeometrySink) ||
            riid == __uuidof(IDWriteGeometrySink)) {
            *ppv = static_cast<IDWriteGeometrySink*>(this);
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }

    void STDMETHODCALLTYPE SetFillMode(D2D1_FILL_MODE ) noexcept override {}
    void STDMETHODCALLTYPE SetSegmentFlags(D2D1_PATH_SEGMENT ) noexcept override {}

    void STDMETHODCALLTYPE BeginFigure(D2D1_POINT_2F startPoint, D2D1_FIGURE_BEGIN ) override {
        try {
            if (!std::isfinite(startPoint.x) || !std::isfinite(startPoint.y)) {
                m_in_figure = false;
                return;
            }
            m_cur_contour = PathSubContour{};
            m_start = { startPoint.x, startPoint.y };
            m_cur   = m_start;
            m_in_figure = true;
        } catch (...) {
            oom = true;
            m_in_figure = false;
        }
    }

    void STDMETHODCALLTYPE AddLines(const D2D1_POINT_2F* points, UINT32 pointsCount) override {
        if (oom || !m_in_figure || !points) return;
        try {
            for (UINT32 i = 0; i < pointsCount; ++i) {
                if (!std::isfinite(points[i].x) || !std::isfinite(points[i].y)) continue;
                Vec2 nxt{ points[i].x, points[i].y };
                if (len2_sq(nxt - m_cur) > 1e-6f) {
                    m_cur_contour.segs.push_back({ SegKind::Line, m_cur, nxt, {}, {} });
                    m_cur = nxt;
                }
            }
        } catch (...) {
            oom = true;
        }
    }

    void STDMETHODCALLTYPE AddBeziers(const D2D1_BEZIER_SEGMENT* beziers, UINT32 beziersCount) override {
        if (oom || !m_in_figure || !beziers) return;
        try {
            for (UINT32 i = 0; i < beziersCount; ++i) {
                if (!std::isfinite(beziers[i].point1.x) || !std::isfinite(beziers[i].point1.y) ||
                    !std::isfinite(beziers[i].point2.x) || !std::isfinite(beziers[i].point2.y) ||
                    !std::isfinite(beziers[i].point3.x) || !std::isfinite(beziers[i].point3.y)) {
                    continue;
                }
                Vec2 c1{ beziers[i].point1.x, beziers[i].point1.y };
                Vec2 c2{ beziers[i].point2.x, beziers[i].point2.y };
                Vec2 p3{ beziers[i].point3.x, beziers[i].point3.y };
                if (len2_sq(p3 - m_cur) > 1e-6f || len2_sq(c1 - m_cur) > 1e-6f || len2_sq(c2 - m_cur) > 1e-6f) {
                    m_cur_contour.segs.push_back({ SegKind::Cubic, m_cur, c1, c2, p3 });
                    m_cur = p3;
                }
            }
        } catch (...) {
            oom = true;
        }
    }

    void STDMETHODCALLTYPE EndFigure(D2D1_FIGURE_END figureEnd) override {
        if (!m_in_figure) return;
        try {
            if (!oom) {
                m_cur_contour.closed = (figureEnd == D2D1_FIGURE_END_CLOSED);
                if (m_cur_contour.closed && len2_sq(m_start - m_cur) > 1e-6f) {
                    m_cur_contour.segs.push_back({ SegKind::Line, m_cur, m_start, {}, {} });
                }
                if (!m_cur_contour.segs.empty()) {
                    contours.push_back(std::move(m_cur_contour));
                }
            }
        } catch (...) {
            oom = true;
        }
        m_in_figure = false;
    }

    HRESULT STDMETHODCALLTYPE Close() noexcept override { return oom ? E_OUTOFMEMORY : S_OK; }

private:
    PathSubContour m_cur_contour;
    Vec2           m_start{};
    Vec2           m_cur{};
    bool           m_in_figure = false;
};

Vec2 seg_start_dir(const BezierSeg& s) noexcept {
    if (s.kind == SegKind::Line) return norm2(s.p1 - s.p0);
    if (s.kind == SegKind::Quad) {
        Vec2 d = s.p1 - s.p0;
        return (len2_sq(d) > 1e-8f) ? norm2(d) : norm2(s.p2 - s.p0);
    }
    Vec2 d = s.p1 - s.p0;
    if (len2_sq(d) > 1e-8f) return norm2(d);
    d = s.p2 - s.p0;
    if (len2_sq(d) > 1e-8f) return norm2(d);
    return norm2(s.p3 - s.p0);
}

Vec2 seg_end_dir(const BezierSeg& s) noexcept {
    if (s.kind == SegKind::Line) return norm2(s.p1 - s.p0);
    if (s.kind == SegKind::Quad) {
        Vec2 d = s.p2 - s.p1;
        return (len2_sq(d) > 1e-8f) ? norm2(d) : norm2(s.p2 - s.p0);
    }
    Vec2 d = s.p3 - s.p2;
    if (len2_sq(d) > 1e-8f) return norm2(d);
    d = s.p3 - s.p1;
    if (len2_sq(d) > 1e-8f) return norm2(d);
    return norm2(s.p3 - s.p0);
}

void split_seg_thirds(const BezierSeg& s, BezierSeg out3[3]) noexcept {
    auto split_at = [](const BezierSeg& seg, float t, BezierSeg& left, BezierSeg& right) {
        left.kind  = seg.kind;
        right.kind = seg.kind;
        if (seg.kind == SegKind::Line) {
            Vec2 m = seg.p0 + (seg.p1 - seg.p0) * t;
            left.p0  = seg.p0; left.p1  = m;
            right.p0 = m;      right.p1 = seg.p1;
        } else if (seg.kind == SegKind::Quad) {
            Vec2 a = seg.p0 + (seg.p1 - seg.p0) * t;
            Vec2 b = seg.p1 + (seg.p2 - seg.p1) * t;
            Vec2 c = a + (b - a) * t;
            left.p0  = seg.p0; left.p1  = a; left.p2  = c;
            right.p0 = c;      right.p1 = b; right.p2 = seg.p2;
        } else {
            Vec2 p01   = seg.p0 + (seg.p1 - seg.p0) * t;
            Vec2 p12   = seg.p1 + (seg.p2 - seg.p1) * t;
            Vec2 p23   = seg.p2 + (seg.p3 - seg.p2) * t;
            Vec2 p012  = p01 + (p12 - p01) * t;
            Vec2 p123  = p12 + (p23 - p12) * t;
            Vec2 p0123 = p012 + (p123 - p012) * t;
            left.p0  = seg.p0;  left.p1  = p01;  left.p2  = p012; left.p3  = p0123;
            right.p0 = p0123;   right.p1 = p123; right.p2 = p23;  right.p3 = seg.p3;
        }
    };
    BezierSeg rem{};
    split_at(s, 1.0f / 3.0f, out3[0], rem);
    split_at(rem, 0.5f, out3[1], out3[2]);
}

bool is_sharp_corner(Vec2 a, Vec2 b) noexcept {
    constexpr float kSinThresh = 0.17364818f;
    return (dot2(a, b) <= 0.0f) || (std::abs(cross2(a, b)) > kSinThresh);
}

void expand_seg_bbox(const BezierSeg& s, float& x0, float& y0, float& x1, float& y1) noexcept {
    auto acc = [&](Vec2 p) {
        x0 = (std::min)(x0, p.x); y0 = (std::min)(y0, p.y);
        x1 = (std::max)(x1, p.x); y1 = (std::max)(y1, p.y);
    };
    acc(s.p0);
    acc(s.p1);
    if (s.kind == SegKind::Quad) {
        acc(s.p2);
    } else if (s.kind == SegKind::Cubic) {
        acc(s.p2);
        acc(s.p3);
    }
}

double contour_signed_area_approx(const PathSubContour& c) noexcept {
    double a = 0.0;
    for (const auto& s : c.segs) {
        if (s.kind == SegKind::Line) {
            a += static_cast<double>(s.p0.x) * s.p1.y - static_cast<double>(s.p1.x) * s.p0.y;
        } else if (s.kind == SegKind::Quad) {
            Vec2 prev = s.p0;
            for (int k = 1; k <= 4; ++k) {
                float t = static_cast<float>(k) * 0.25f;
                float u = 1.0f - t;
                Vec2 cur = s.p0 * (u * u) + s.p1 * (2.0f * u * t) + s.p2 * (t * t);
                a += static_cast<double>(prev.x) * cur.y - static_cast<double>(cur.x) * prev.y;
                prev = cur;
            }
        } else {
            Vec2 prev = s.p0;
            for (int k = 1; k <= 6; ++k) {
                float t = static_cast<float>(k) / 6.0f;
                float u = 1.0f - t;
                Vec2 cur = s.p0 * (u * u * u) + s.p1 * (3.0f * u * u * t) +
                           s.p2 * (3.0f * u * t * t) + s.p3 * (t * t * t);
                a += static_cast<double>(prev.x) * cur.y - static_cast<double>(cur.x) * prev.y;
                prev = cur;
            }
        }
    }
    return 0.5 * a;
}

std::shared_ptr<MtsdfGlyphGeometry> build_mtsdf_geometry(
    uint64_t key, const std::vector<PathSubContour>& contours, uint32_t tile_size) {
    auto g = std::make_shared<MtsdfGlyphGeometry>();
    g->key = key;
    if (contours.empty()) return g;

    float min_x = 1e30f, min_y = 1e30f, max_x = -1e30f, max_y = -1e30f;
    double total_area = 0.0;
    for (const auto& c : contours) {
        total_area += contour_signed_area_approx(c);
        for (const auto& s : c.segs) {
            expand_seg_bbox(s, min_x, min_y, max_x, max_y);
        }
    }
    if (!std::isfinite(min_x) || !std::isfinite(min_y) || !std::isfinite(max_x) || !std::isfinite(max_y) ||
        max_x <= min_x || max_y <= min_y) {
        return g;
    }

    g->winding_sign = (total_area >= 0.0) ? 1.0f : -1.0f;

    constexpr uint32_t kYellow  = 3u;
    constexpr uint32_t kMagenta = 5u;
    constexpr uint32_t kCyan    = 6u;
    constexpr uint32_t kPalette[3] = { kMagenta, kYellow, kCyan };

    auto emit_gpu_seg = [&](const BezierSeg& s, uint32_t mask, uint32_t cid) {
        MtsdfSegmentGPU gs{};
        gs.p0[0] = s.p0.x; gs.p0[1] = s.p0.y;
        gs.p1[0] = s.p1.x; gs.p1[1] = s.p1.y;
        gs.p2[0] = s.p2.x; gs.p2[1] = s.p2.y;
        gs.p3[0] = s.p3.x; gs.p3[1] = s.p3.y;
        gs.type       = static_cast<uint32_t>(s.kind);
        gs.color_mask = mask;
        gs.contour_id = cid;
        g->segments.push_back(gs);
    };

    uint32_t cid = 0;
    for (const auto& c : contours) {
        if (c.segs.empty()) continue;
        const size_t n = c.segs.size();

        std::vector<size_t> corners;
        for (size_t i = 0; i < n; ++i) {
            Vec2 d_prev = seg_end_dir(c.segs[(i + n - 1) % n]);
            Vec2 d_next = seg_start_dir(c.segs[i]);
            if (is_sharp_corner(d_prev, d_next)) {
                corners.push_back(i);
            }
        }

        if (corners.empty()) {
            if (n == 1) {
                BezierSeg parts[3];
                split_seg_thirds(c.segs[0], parts);
                emit_gpu_seg(parts[0], kYellow,  cid);
                emit_gpu_seg(parts[1], kCyan,    cid);
                emit_gpu_seg(parts[2], kMagenta, cid);
            } else {
                for (size_t i = 0; i < n; ++i) {
                    emit_gpu_seg(c.segs[i], kPalette[i % 3], cid);
                }
            }
        } else if (corners.size() == 1) {
            size_t c0 = corners[0];
            if (n == 1) {
                BezierSeg parts[3];
                split_seg_thirds(c.segs[0], parts);
                emit_gpu_seg(parts[0], kMagenta, cid);
                emit_gpu_seg(parts[1], kYellow,  cid);
                emit_gpu_seg(parts[2], kCyan,    cid);
            } else {
                for (size_t k = 0; k < n; ++k) {
                    size_t idx = (c0 + k) % n;
                    uint32_t col = (k == 0) ? kMagenta : ((k + 1 == n) ? kCyan : kYellow);
                    emit_gpu_seg(c.segs[idx], col, cid);
                }
            }
        } else {
            const size_t nc = corners.size();
            uint32_t first_col = kMagenta;
            uint32_t cur_col   = first_col;
            for (size_t ci = 0; ci < nc; ++ci) {
                if (ci > 0) {
                    if (ci + 1 == nc) {
                        uint32_t cand = kCyan;
                        if (cand == cur_col || cand == first_col) cand = kYellow;
                        if (cand == cur_col || cand == first_col) cand = kMagenta;
                        cur_col = cand;
                    } else {
                        cur_col = (cur_col == kMagenta) ? kYellow : ((cur_col == kYellow) ? kCyan : kMagenta);
                    }
                }
                size_t seg_start = corners[ci];
                size_t seg_end   = corners[(ci + 1) % nc];
                size_t step_cnt  = (seg_end > seg_start) ? (seg_end - seg_start) : (n - seg_start + seg_end);
                for (size_t s = 0; s < step_cnt; ++s) {
                    emit_gpu_seg(c.segs[(seg_start + s) % n], cur_col, cid);
                }
            }
        }
        ++cid;
    }

    const float tile_f   = static_cast<float>((std::max)(tile_size, 8u));
    const float px_range = active_mtsdf_px_range(tile_size);
    const float inner    = (std::max)(tile_f - 2.0f * px_range, 4.0f);
    const float gw       = max_x - min_x;
    const float gh       = max_y - min_y;
    const float span     = (std::max)((std::max)(gw, gh), kRefEmSize * 0.72f);
    const float unit_per_tex = (std::max)(span / inner, 1e-4f);
    const float pad_u    = px_range * unit_per_tex;

    const float cx = 0.5f * (min_x + max_x);
    const float cy = 0.5f * (min_y + max_y);
    const float half_tile_u = 0.5f * span + pad_u;

    g->bbox_min_x = cx - half_tile_u;
    g->bbox_min_y = cy - half_tile_u;
    g->bbox_max_x = cx + half_tile_u;
    g->bbox_max_y = cy + half_tile_u;
    g->scale_x    = (g->bbox_max_x - g->bbox_min_x) / tile_f;
    g->scale_y    = (g->bbox_max_y - g->bbox_min_y) / tile_f;
    return g;
}

uint64_t compute_glyph_key(
    IDWriteFontFace* face,
    uint16_t         glyph_id,
    int              weight_q,
    int              width_q,
    int              slant_q,
    bool             is_sideways,
    bool             is_rtl) noexcept
{
    uint64_t h = 14695981039346656037ULL;
    h = fnv1a_val(h, glyph_id);
    h = fnv1a_val(h, weight_q);
    h = fnv1a_val(h, width_q);
    h = fnv1a_val(h, slant_q);
    uint8_t flags = static_cast<uint8_t>((is_sideways ? 1u : 0u) | (is_rtl ? 2u : 0u));
    h = fnv1a_val(h, flags);

    if (face) {
        UINT32 face_idx = face->GetIndex();
        DWRITE_FONT_SIMULATIONS sims = face->GetSimulations();
        h = fnv1a_val(h, face_idx);
        h = fnv1a_val(h, sims);

        UINT32 file_cnt = 1;
        ComPtr<IDWriteFontFile> file;
        if (SUCCEEDED(face->GetFiles(&file_cnt, file.GetAddressOf())) && file) {
            const void* ref_key = nullptr;
            UINT32      ref_sz  = 0;
            if (SUCCEEDED(file->GetReferenceKey(&ref_key, &ref_sz)) && ref_key && ref_sz > 0) {
                h = fnv1a_bytes(h, ref_key, ref_sz);
            }
        }
    }
    return (h == 0ULL) ? 1ULL : h;
}

void eval_d2d_stops_linear(const std::vector<D2D1_GRADIENT_STOP>& stops, float t, uint32_t extend_mode, float out_rgba[4]) noexcept {
    if (stops.empty()) {
        out_rgba[0] = out_rgba[1] = out_rgba[2] = out_rgba[3] = 1.0f;
        return;
    }
    if (extend_mode == 1u) { // Wrap
        t = t - std::floor(t);
    } else if (extend_mode == 2u) { // Mirror
        float m = std::fmod(std::abs(t), 2.0f);
        t = (m > 1.0f) ? (2.0f - m) : m;
    } else {
        t = clamp_f(t, 0.0f, 1.0f);
    }
    if (stops.size() == 1 || t <= stops.front().position) {
        const auto& c = stops.front().color;
        out_rgba[0] = srgb_to_linear_scalar(c.r);
        out_rgba[1] = srgb_to_linear_scalar(c.g);
        out_rgba[2] = srgb_to_linear_scalar(c.b);
        out_rgba[3] = clamp_f(c.a, 0.0f, 1.0f);
        return;
    }
    for (size_t i = 1; i < stops.size(); ++i) {
        if (t <= stops[i].position) {
            const auto& a = stops[i - 1];
            const auto& b = stops[i];
            float span = (std::max)(b.position - a.position, 1e-6f);
            float f = clamp_f((t - a.position) / span, 0.0f, 1.0f);
            float ra = srgb_to_linear_scalar(a.color.r), rb = srgb_to_linear_scalar(b.color.r);
            float ga = srgb_to_linear_scalar(a.color.g), gb = srgb_to_linear_scalar(b.color.g);
            float ba = srgb_to_linear_scalar(a.color.b), bb = srgb_to_linear_scalar(b.color.b);
            float aa = clamp_f(a.color.a, 0.0f, 1.0f),   ab = clamp_f(b.color.a, 0.0f, 1.0f);
            out_rgba[0] = ra + (rb - ra) * f;
            out_rgba[1] = ga + (gb - ga) * f;
            out_rgba[2] = ba + (bb - ba) * f;
            out_rgba[3] = aa + (ab - aa) * f;
            return;
        }
    }
    const auto& c = stops.back().color;
    out_rgba[0] = srgb_to_linear_scalar(c.r);
    out_rgba[1] = srgb_to_linear_scalar(c.g);
    out_rgba[2] = srgb_to_linear_scalar(c.b);
    out_rgba[3] = clamp_f(c.a, 0.0f, 1.0f);
}

void apply_per_char_animators(const MtsdfTextRequest& req, ShapedTextLayout& layout) noexcept {
    if (layout.glyphs.empty()) return;

    uint32_t max_ci = 0;
    for (const auto& pg : layout.glyphs) {
        if (pg.char_index > max_ci) max_ci = pg.char_index;
    }
    layout.char_count = max_ci + 1u;

    const bool active =
        std::abs(req.anim_offset_x)   > 1e-4f ||
        std::abs(req.anim_offset_y)   > 1e-4f ||
        std::abs(req.anim_scale - 1.0f) > 1e-4f ||
        std::abs(req.anim_rotate_deg) > 1e-4f ||
        std::abs(req.anim_alpha - 1.0f) > 1e-4f;
    if (!active) return;

    const float prog    = clamp_f(req.anim_progress, 0.0f, 1.0f);
    const float stagger = clamp_f(req.anim_stagger,  0.0f, 1.0f);
    const float denom_n = (layout.char_count > 1u) ? static_cast<float>(layout.char_count - 1u) : 1.0f;

    for (auto& pg : layout.glyphs) {
        float u = (layout.char_count > 1u) ? (static_cast<float>(pg.char_index) / denom_n) : 0.0f;
        float t = 0.0f;
        if (stagger <= 1e-4f) {
            t = prog;
        } else {
            // Smooth staggered wave: at prog=0 -> t=0 (full offset); at prog=1 -> t=1 (all settled)
            float ramp = (std::max)(stagger, 0.001f);
            t = clamp_f((prog * (1.0f + ramp) - u) / ramp, 0.0f, 1.0f);
        }
        // Smoothstep easing on settlement
        float s = t * t * (3.0f - 2.0f * t);
        float w = 1.0f - s; // 1.0 = full animator offset, 0.0 = settled

        pg.anim_dx      = req.anim_offset_x * w;
        pg.anim_dy      = req.anim_offset_y * w;
        pg.anim_scale   = 1.0f + (clamp_f(req.anim_scale, 0.01f, 20.0f) - 1.0f) * w;
        pg.anim_rot_deg = req.anim_rotate_deg * w;
        pg.anim_alpha   = clamp_f(1.0f + (clamp_f(req.anim_alpha, 0.0f, 1.0f) - 1.0f) * w, 0.0f, 1.0f);
    }
}

class MtsdfTextRenderer final : public IDWriteTextRenderer1 {
public:
    using GeomCacheMap = std::unordered_map<uint64_t, TypographyEngine::GeomCacheEntry>;

    IDWriteFactory2*            factory2   = nullptr;
    IDWriteFactory4*            factory4   = nullptr;
    IDWriteFactory8*            factory8   = nullptr;
    const MtsdfTextRequest*     req        = nullptr;
    std::list<uint64_t>*        geom_lru   = nullptr;
    GeomCacheMap*               geom_cache = nullptr;
    uint32_t                    tile_size  = 48u;
    size_t                      cache_max  = 2048u;
    ShapedTextLayout*           out_layout = nullptr;
    uint32_t                    next_char_cursor = 0;
    DWRITE_GLYPH_ORIENTATION_ANGLE cur_orient = DWRITE_GLYPH_ORIENTATION_ANGLE_0_DEGREES;

    ULONG STDMETHODCALLTYPE AddRef() noexcept override { return 1; }
    ULONG STDMETHODCALLTYPE Release() noexcept override { return 1; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) noexcept override {
        if (!ppv) return E_POINTER;
        if (riid == __uuidof(IUnknown) ||
            riid == __uuidof(IDWritePixelSnapping) ||
            riid == __uuidof(IDWriteTextRenderer) ||
            riid == __uuidof(IDWriteTextRenderer1)) {
            *ppv = static_cast<IDWriteTextRenderer1*>(this);
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }

    HRESULT STDMETHODCALLTYPE IsPixelSnappingDisabled(void*, BOOL* isDisabled) noexcept override {
        if (isDisabled) *isDisabled = TRUE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetCurrentTransform(void*, DWRITE_MATRIX* transform) noexcept override {
        if (transform) {
            transform->m11 = 1.0f; transform->m12 = 0.0f;
            transform->m21 = 0.0f; transform->m22 = 1.0f;
            transform->dx  = 0.0f; transform->dy  = 0.0f;
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPixelsPerDip(void*, FLOAT* pixelsPerDip) noexcept override {
        if (pixelsPerDip) *pixelsPerDip = 1.0f;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DrawUnderline(void*, FLOAT, FLOAT, DWRITE_UNDERLINE const*, IUnknown*) noexcept override { return S_OK; }
    HRESULT STDMETHODCALLTYPE DrawStrikethrough(void*, FLOAT, FLOAT, DWRITE_STRIKETHROUGH const*, IUnknown*) noexcept override { return S_OK; }
    HRESULT STDMETHODCALLTYPE DrawInlineObject(void*, FLOAT, FLOAT, IDWriteInlineObject*, BOOL, BOOL, IUnknown*) noexcept override { return S_OK; }

    HRESULT STDMETHODCALLTYPE DrawUnderline(void*, FLOAT, FLOAT, DWRITE_GLYPH_ORIENTATION_ANGLE, DWRITE_UNDERLINE const*, IUnknown*) noexcept override { return S_OK; }
    HRESULT STDMETHODCALLTYPE DrawStrikethrough(void*, FLOAT, FLOAT, DWRITE_GLYPH_ORIENTATION_ANGLE, DWRITE_STRIKETHROUGH const*, IUnknown*) noexcept override { return S_OK; }
    HRESULT STDMETHODCALLTYPE DrawInlineObject(void*, FLOAT, FLOAT, DWRITE_GLYPH_ORIENTATION_ANGLE, IDWriteInlineObject*, BOOL, BOOL, IUnknown*) noexcept override { return S_OK; }

    HRESULT STDMETHODCALLTYPE DrawGlyphRun(
        void*                               clientDrawingContext,
        FLOAT                               baselineOriginX,
        FLOAT                               baselineOriginY,
        DWRITE_GLYPH_ORIENTATION_ANGLE      orientationAngle,
        DWRITE_MEASURING_MODE               measuringMode,
        DWRITE_GLYPH_RUN const*             glyphRun,
        DWRITE_GLYPH_RUN_DESCRIPTION const* glyphRunDescription,
        IUnknown*                           clientDrawingEffect) override
    {
        cur_orient = orientationAngle;
        HRESULT hr = DrawGlyphRun(clientDrawingContext, baselineOriginX, baselineOriginY,
                                  measuringMode, glyphRun, glyphRunDescription, clientDrawingEffect);
        cur_orient = DWRITE_GLYPH_ORIENTATION_ANGLE_0_DEGREES;
        return hr;
    }

    HRESULT STDMETHODCALLTYPE DrawGlyphRun(
        void*                               ,
        FLOAT                               baselineOriginX,
        FLOAT                               baselineOriginY,
        DWRITE_MEASURING_MODE               measuringMode,
        DWRITE_GLYPH_RUN const*             glyphRun,
        DWRITE_GLYPH_RUN_DESCRIPTION const* glyphRunDescription,
        IUnknown*                           ) override
    {
        try {
            if (!glyphRun || !glyphRun->fontFace || glyphRun->glyphCount == 0 || !req || !out_layout || !geom_cache) {
                return S_OK;
            }

            const uint32_t run_char_base = glyphRunDescription ? glyphRunDescription->textPosition : next_char_cursor;
            const uint32_t run_char_span = (glyphRunDescription && glyphRunDescription->stringLength > 0)
                                               ? glyphRunDescription->stringLength
                                               : glyphRun->glyphCount;
            next_char_cursor = (std::max)(next_char_cursor, run_char_base + run_char_span);

            // 1. Prefer COLRv1 paint-tree color glyphs via IDWriteFactory8 or IDWriteFactory4, falling back to COLRv0
            ComPtr<IDWriteColorGlyphRunEnumerator1> color_enum;
            HRESULT hr_col = E_NOTIMPL;

            if (factory8) {
                const DWRITE_GLYPH_IMAGE_FORMATS fmts_v1 =
                    DWRITE_GLYPH_IMAGE_FORMATS_TRUETYPE |
                    DWRITE_GLYPH_IMAGE_FORMATS_CFF |
                    DWRITE_GLYPH_IMAGE_FORMATS_COLR |
                    DWRITE_GLYPH_IMAGE_FORMATS_COLR_PAINT_TREE;
                hr_col = factory8->TranslateColorGlyphRun(
                    D2D1_POINT_2F{ baselineOriginX, baselineOriginY },
                    glyphRun,
                    glyphRunDescription,
                    fmts_v1,
                    DWRITE_PAINT_FEATURE_LEVEL_COLR_V1,
                    measuringMode,
                    nullptr,
                    0,
                    color_enum.GetAddressOf());
            }

            if ((FAILED(hr_col) || !color_enum) && factory4) {
                const DWRITE_GLYPH_IMAGE_FORMATS fmts_v1 =
                    DWRITE_GLYPH_IMAGE_FORMATS_TRUETYPE |
                    DWRITE_GLYPH_IMAGE_FORMATS_CFF |
                    DWRITE_GLYPH_IMAGE_FORMATS_COLR |
                    DWRITE_GLYPH_IMAGE_FORMATS_COLR_PAINT_TREE;
                hr_col = factory4->TranslateColorGlyphRun(
                    D2D1_POINT_2F{ baselineOriginX, baselineOriginY },
                    glyphRun,
                    glyphRunDescription,
                    fmts_v1,
                    measuringMode,
                    nullptr,
                    0,
                    color_enum.GetAddressOf());
                if (FAILED(hr_col) || !color_enum) {
                    const DWRITE_GLYPH_IMAGE_FORMATS fmts_v0 =
                        DWRITE_GLYPH_IMAGE_FORMATS_TRUETYPE |
                        DWRITE_GLYPH_IMAGE_FORMATS_CFF |
                        DWRITE_GLYPH_IMAGE_FORMATS_COLR;
                    hr_col = factory4->TranslateColorGlyphRun(
                        D2D1_POINT_2F{ baselineOriginX, baselineOriginY },
                        glyphRun,
                        glyphRunDescription,
                        fmts_v0,
                        measuringMode,
                        nullptr,
                        0,
                        color_enum.GetAddressOf());
                }
            }

            if (SUCCEEDED(hr_col) && color_enum) {
                BOOL has_run = FALSE;
                while (SUCCEEDED(color_enum->MoveNext(&has_run)) && has_run) {
                    DWRITE_COLOR_GLYPH_RUN1 const* crun = nullptr;
                    if (SUCCEEDED(color_enum->GetCurrentRun(&crun)) && crun) {
                        if (crun->glyphImageFormat == DWRITE_GLYPH_IMAGE_FORMATS_COLR_PAINT_TREE) {
                            if (emit_colrv1_run(crun->baselineOriginX, crun->baselineOriginY, &crun->glyphRun, run_char_base)) {
                                out_layout->used_colrv1 = true;
                                continue;
                            }
                        }
                        bool use_col = (crun->paletteIndex != 0xFFFFu);
                        float tint[4] = {
                            srgb_to_linear_scalar(crun->runColor.r),
                            srgb_to_linear_scalar(crun->runColor.g),
                            srgb_to_linear_scalar(crun->runColor.b),
                            clamp_f(crun->runColor.a, 0.0f, 1.0f)
                        };
                        emit_monochrome_run(crun->baselineOriginX, crun->baselineOriginY, &crun->glyphRun, use_col, tint, run_char_base);
                    }
                }
                return S_OK;
            }

            if (factory2) {
                ComPtr<IDWriteColorGlyphRunEnumerator> color_enum0;
                HRESULT hr = factory2->TranslateColorGlyphRun(
                    baselineOriginX,
                    baselineOriginY,
                    glyphRun,
                    glyphRunDescription,
                    measuringMode,
                    nullptr,
                    0,
                    color_enum0.GetAddressOf());
                if (SUCCEEDED(hr) && color_enum0) {
                    BOOL has_run = FALSE;
                    while (SUCCEEDED(color_enum0->MoveNext(&has_run)) && has_run) {
                        DWRITE_COLOR_GLYPH_RUN const* crun = nullptr;
                        if (SUCCEEDED(color_enum0->GetCurrentRun(&crun)) && crun) {
                            bool use_col = (crun->paletteIndex != 0xFFFFu);
                            float tint[4] = {
                                srgb_to_linear_scalar(crun->runColor.r),
                                srgb_to_linear_scalar(crun->runColor.g),
                                srgb_to_linear_scalar(crun->runColor.b),
                                clamp_f(crun->runColor.a, 0.0f, 1.0f)
                            };
                            emit_monochrome_run(crun->baselineOriginX, crun->baselineOriginY, &crun->glyphRun, use_col, tint, run_char_base);
                        }
                    }
                    return S_OK;
                }
            }

            const float white[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
            emit_monochrome_run(baselineOriginX, baselineOriginY, glyphRun, false, white, run_char_base);
            return S_OK;
        } catch (const std::bad_alloc&) {
            return E_OUTOFMEMORY;
        } catch (...) {
            return E_FAIL;
        }
    }

private:
    std::shared_ptr<MtsdfGlyphGeometry> get_or_build_glyph_geom(
        IDWriteFontFace* face,
        uint16_t         gid,
        int              wq,
        int              wdq,
        int              slq,
        BOOL             is_sideways,
        bool             is_rtl)
    {
        uint64_t key = compute_glyph_key(face, gid, wq, wdq, slq, is_sideways != FALSE, is_rtl);
        auto it = geom_cache->find(key);
        if (it != geom_cache->end()) {
            if (geom_lru) {
                geom_lru->splice(geom_lru->begin(), *geom_lru, it->second.lru_it);
            }
            return it->second.geom;
        }
        OutlineGeometrySink sink;
        HRESULT hr = face->GetGlyphRunOutline(
            kRefEmSize,
            &gid,
            nullptr,
            nullptr,
            1,
            is_sideways,
            is_rtl ? TRUE : FALSE,
            &sink);
        std::shared_ptr<MtsdfGlyphGeometry> geom;
        if (SUCCEEDED(hr) && !sink.oom && !sink.contours.empty()) {
            geom = build_mtsdf_geometry(key, sink.contours, tile_size);
        } else {
            geom = std::make_shared<MtsdfGlyphGeometry>();
            geom->key = key;
        }
        if (geom_lru) {
            while (geom_cache->size() >= cache_max && !geom_lru->empty()) {
                const uint64_t old_k = geom_lru->back();
                geom_lru->pop_back();
                geom_cache->erase(old_k);
            }
            geom_lru->push_front(key);
            (*geom_cache)[key] = TypographyEngine::GeomCacheEntry{ geom, geom_lru->begin() };
        }
        return geom;
    }

    void compute_vertical_upright_offset(
        IDWriteFontFace* face,
        uint16_t         gid,
        float            font_em_size,
        float&           out_dx,
        float&           out_dy) const noexcept
    {
        out_dx = 0.0f;
        out_dy = 0.0f;
        if (!face) return;
        DWRITE_FONT_METRICS fm{};
        face->GetMetrics(&fm);
        if (fm.designUnitsPerEm == 0) return;
        DWRITE_GLYPH_METRICS gm{};
        if (SUCCEEDED(face->GetDesignGlyphMetrics(&gid, 1, &gm, FALSE))) {
            const float scale = font_em_size / static_cast<float>(fm.designUnitsPerEm);
            out_dx = -0.5f * static_cast<float>(gm.advanceWidth) * scale;
            out_dy = static_cast<float>(gm.verticalOriginY) * scale;
        } else {
            out_dx = -0.5f * font_em_size;
            out_dy =  0.85f * font_em_size;
        }
    }

    void append_placed_glyph(
        const std::shared_ptr<MtsdfGlyphGeometry>& geom,
        float       gx,
        float       gy,
        float       em_scale,
        bool        is_color_layer,
        const float tint[4],
        bool        has_corners,
        const float c00[4],
        const float c10[4],
        const float c11[4],
        const float c01[4],
        bool        has_xform,
        const Mat2D& local_xform,
        float       extra_bias,
        uint32_t    char_idx)
    {
        if (!geom || geom->segments.empty()) return;

        PlacedMtsdfGlyph pg{};
        pg.glyph_key         = geom->key;
        pg.origin_x          = gx;
        pg.origin_y          = gy;
        pg.em_scale          = em_scale;
        std::memcpy(pg.tint, tint, sizeof(pg.tint));
        if (has_corners) {
            pg.has_corner_tints = true;
            std::memcpy(pg.tint00, c00, sizeof(pg.tint00));
            std::memcpy(pg.tint10, c10, sizeof(pg.tint10));
            std::memcpy(pg.tint11, c11, sizeof(pg.tint11));
            std::memcpy(pg.tint01, c01, sizeof(pg.tint01));
        }
        pg.is_color_layer    = is_color_layer;
        pg.has_local_xform   = has_xform;
        pg.local_xform       = local_xform;
        pg.extra_weight_bias = extra_bias;
        pg.char_index        = char_idx;
        pg.geom              = geom;

        auto xform_pt = [&](float lx, float ly) -> Vec2 {
            Vec2 p{ lx, ly };
            if (has_xform) p = local_xform.apply(p);
            return { gx + p.x, gy + p.y };
        };
        Vec2 q00 = xform_pt(geom->bbox_min_x * em_scale, geom->bbox_min_y * em_scale);
        Vec2 q10 = xform_pt(geom->bbox_max_x * em_scale, geom->bbox_min_y * em_scale);
        Vec2 q11 = xform_pt(geom->bbox_max_x * em_scale, geom->bbox_max_y * em_scale);
        Vec2 q01 = xform_pt(geom->bbox_min_x * em_scale, geom->bbox_max_y * em_scale);
        out_layout->bounds_min_x = (std::min)(out_layout->bounds_min_x, (std::min)((std::min)(q00.x, q10.x), (std::min)(q11.x, q01.x)));
        out_layout->bounds_min_y = (std::min)(out_layout->bounds_min_y, (std::min)((std::min)(q00.y, q10.y), (std::min)(q11.y, q01.y)));
        out_layout->bounds_max_x = (std::max)(out_layout->bounds_max_x, (std::max)((std::max)(q00.x, q10.x), (std::max)(q11.x, q01.x)));
        out_layout->bounds_max_y = (std::max)(out_layout->bounds_max_y, (std::max)((std::max)(q00.y, q10.y), (std::max)(q11.y, q01.y)));

        out_layout->glyphs.push_back(std::move(pg));
    }

    bool resolve_colrv1_paint_fill(
        IDWritePaintReader* reader,
        const DWRITE_PAINT_ELEMENT& elem,
        const MtsdfGlyphGeometry&   geom,
        float                       em_scale,
        const Mat2D&                paint_xform,
        float                       out_solid[4],
        bool&                       out_has_corners,
        float                       c00[4],
        float                       c10[4],
        float                       c11[4],
        float                       c01[4],
        int                         depth)
    {
        if (depth > 16) return false;
        out_has_corners = false;

        if (elem.paintType == DWRITE_PAINT_TYPE_SOLID) {
            const auto& c = elem.paint.solid.value;
            out_solid[0] = srgb_to_linear_scalar(c.r);
            out_solid[1] = srgb_to_linear_scalar(c.g);
            out_solid[2] = srgb_to_linear_scalar(c.b);
            out_solid[3] = clamp_f(c.a, 0.0f, 1.0f);
            return true;
        }
        if (elem.paintType == DWRITE_PAINT_TYPE_LINEAR_GRADIENT) {
            const auto& lg = elem.paint.linearGradient;
            if (lg.gradientStopCount == 0 || lg.gradientStopCount > 1024) return false;
            std::vector<D2D1_GRADIENT_STOP> stops(lg.gradientStopCount);
            if (FAILED(reader->GetGradientStops(0, lg.gradientStopCount, stops.data()))) return false;

            Vec2 p0{ lg.x0, lg.y0 };
            Vec2 p1{ lg.x1, lg.y1 };
            Vec2 d = p1 - p0;
            float d2 = (std::max)(len2_sq(d), 1e-6f);

            auto eval_at = [&](float lx, float ly, float dst[4]) {
                Vec2 p = paint_xform.apply({ lx, ly });
                float t = dot2(p - p0, d) / d2;
                eval_d2d_stops_linear(stops, t, lg.extendMode, dst);
            };
            float x0 = geom.bbox_min_x * em_scale, y0 = geom.bbox_min_y * em_scale;
            float x1 = geom.bbox_max_x * em_scale, y1 = geom.bbox_max_y * em_scale;
            eval_at(x0, y0, c00);
            eval_at(x1, y0, c10);
            eval_at(x1, y1, c11);
            eval_at(x0, y1, c01);
            for (int k = 0; k < 4; ++k) out_solid[k] = 0.25f * (c00[k] + c10[k] + c11[k] + c01[k]);
            out_has_corners = true;
            return true;
        }
        if (elem.paintType == DWRITE_PAINT_TYPE_RADIAL_GRADIENT) {
            const auto& rg = elem.paint.radialGradient;
            if (rg.gradientStopCount == 0 || rg.gradientStopCount > 1024) return false;
            std::vector<D2D1_GRADIENT_STOP> stops(rg.gradientStopCount);
            if (FAILED(reader->GetGradientStops(0, rg.gradientStopCount, stops.data()))) return false;

            Vec2 ctr{ rg.x1, rg.y1 };
            float r_span = (std::max)(std::abs(rg.radius1 - rg.radius0), 1e-4f);
            auto eval_at = [&](float lx, float ly, float dst[4]) {
                Vec2 p = paint_xform.apply({ lx, ly });
                float t = (len2(p - ctr) - rg.radius0) / r_span;
                eval_d2d_stops_linear(stops, t, rg.extendMode, dst);
            };
            float x0 = geom.bbox_min_x * em_scale, y0 = geom.bbox_min_y * em_scale;
            float x1 = geom.bbox_max_x * em_scale, y1 = geom.bbox_max_y * em_scale;
            eval_at(x0, y0, c00);
            eval_at(x1, y0, c10);
            eval_at(x1, y1, c11);
            eval_at(x0, y1, c01);
            eval_at(0.5f * (x0 + x1), 0.5f * (y0 + y1), out_solid);
            out_has_corners = true;
            return true;
        }
        if (elem.paintType == DWRITE_PAINT_TYPE_SWEEP_GRADIENT) {
            const auto& sg = elem.paint.sweepGradient;
            if (sg.gradientStopCount == 0 || sg.gradientStopCount > 1024) return false;
            std::vector<D2D1_GRADIENT_STOP> stops(sg.gradientStopCount);
            if (FAILED(reader->GetGradientStops(0, sg.gradientStopCount, stops.data()))) return false;
            Vec2 ctr{ sg.centerX, sg.centerY };
            float a0 = sg.startAngle, span = (std::max)(std::abs(sg.endAngle - sg.startAngle), 1.0f);
            auto eval_at = [&](float lx, float ly, float dst[4]) {
                Vec2 p = paint_xform.apply({ lx, ly }) - ctr;
                float deg = std::atan2(p.y, p.x) * (180.0f / kPi);
                if (deg < 0.0f) deg += 360.0f;
                float t = (deg - a0) / span;
                eval_d2d_stops_linear(stops, t, sg.extendMode, dst);
            };
            float x0 = geom.bbox_min_x * em_scale, y0 = geom.bbox_min_y * em_scale;
            float x1 = geom.bbox_max_x * em_scale, y1 = geom.bbox_max_y * em_scale;
            eval_at(x0, y0, c00);
            eval_at(x1, y0, c10);
            eval_at(x1, y1, c11);
            eval_at(x0, y1, c01);
            eval_d2d_stops_linear(stops, 0.5f, sg.extendMode, out_solid);
            out_has_corners = true;
            return true;
        }
        if (elem.paintType == DWRITE_PAINT_TYPE_TRANSFORM) {
            DWRITE_PAINT_ELEMENT child{};
            if (SUCCEEDED(reader->MoveToFirstChild(&child, sizeof(child)))) {
                const auto& m = elem.paint.transform;
                Mat2D sub = paint_xform * Mat2D{ m.m11, m.m12, m.m21, m.m22, m.dx, m.dy };
                bool ok = resolve_colrv1_paint_fill(reader, child, geom, em_scale, sub, out_solid, out_has_corners, c00, c10, c11, c01, depth + 1);
                reader->MoveToParent();
                return ok;
            }
        }
        return false;
    }

    void walk_colrv1_tree(
        IDWritePaintReader*         reader,
        const DWRITE_PAINT_ELEMENT& elem,
        IDWriteFontFace*            face,
        float                       gx,
        float                       gy,
        float                       em_scale,
        const Mat2D&                cur_xform,
        bool                        has_xform,
        BOOL                        is_sideways,
        bool                        is_rtl,
        uint32_t                    char_idx,
        int                         depth)
    {
        if (depth > 24) return;
        switch (elem.paintType) {
            case DWRITE_PAINT_TYPE_LAYERS: {
                DWRITE_PAINT_ELEMENT child{};
                if (SUCCEEDED(reader->MoveToFirstChild(&child, sizeof(child)))) {
                    do {
                        walk_colrv1_tree(reader, child, face, gx, gy, em_scale, cur_xform, has_xform, is_sideways, is_rtl, char_idx, depth + 1);
                    } while (SUCCEEDED(reader->MoveToNextSibling(&child, sizeof(child))));
                    reader->MoveToParent();
                }
                break;
            }
            case DWRITE_PAINT_TYPE_SOLID_GLYPH: {
                uint16_t sgid = static_cast<uint16_t>(elem.paint.solidGlyph.glyphIndex);
                auto geom = get_or_build_glyph_geom(face, sgid, 400, 100, 0, is_sideways, is_rtl);
                const auto& c = elem.paint.solidGlyph.color.value;
                float tint[4] = {
                    srgb_to_linear_scalar(c.r),
                    srgb_to_linear_scalar(c.g),
                    srgb_to_linear_scalar(c.b),
                    clamp_f(c.a, 0.0f, 1.0f)
                };
                append_placed_glyph(geom, gx, gy, em_scale, true, tint, false, tint, tint, tint, tint, has_xform, cur_xform, 0.0f, char_idx);
                break;
            }
            case DWRITE_PAINT_TYPE_GLYPH: {
                uint16_t ggid = static_cast<uint16_t>(elem.paint.glyph.glyphIndex);
                auto geom = get_or_build_glyph_geom(face, ggid, 400, 100, 0, is_sideways, is_rtl);
                DWRITE_PAINT_ELEMENT child{};
                if (SUCCEEDED(reader->MoveToFirstChild(&child, sizeof(child)))) {
                    float solid[4] = { 1, 1, 1, 1 };
                    float c00[4], c10[4], c11[4], c01[4];
                    bool has_corners = false;
                    if (geom && !geom->segments.empty() &&
                        resolve_colrv1_paint_fill(reader, child, *geom, em_scale, cur_xform, solid, has_corners, c00, c10, c11, c01, 0)) {
                        append_placed_glyph(geom, gx, gy, em_scale, true, solid, has_corners, c00, c10, c11, c01, has_xform, cur_xform, 0.0f, char_idx);
                    } else {
                        walk_colrv1_tree(reader, child, face, gx, gy, em_scale, cur_xform, has_xform, is_sideways, is_rtl, char_idx, depth + 1);
                    }
                    reader->MoveToParent();
                }
                break;
            }
            case DWRITE_PAINT_TYPE_TRANSFORM: {
                DWRITE_PAINT_ELEMENT child{};
                if (SUCCEEDED(reader->MoveToFirstChild(&child, sizeof(child)))) {
                    const auto& m = elem.paint.transform;
                    Mat2D sub = cur_xform * Mat2D{ m.m11, m.m12, m.m21, m.m22, m.dx, m.dy };
                    walk_colrv1_tree(reader, child, face, gx, gy, em_scale, sub, true, is_sideways, is_rtl, char_idx, depth + 1);
                    reader->MoveToParent();
                }
                break;
            }
            case DWRITE_PAINT_TYPE_COLOR_GLYPH:
            case DWRITE_PAINT_TYPE_COMPOSITE: {
                DWRITE_PAINT_ELEMENT child{};
                if (SUCCEEDED(reader->MoveToFirstChild(&child, sizeof(child)))) {
                    do {
                        walk_colrv1_tree(reader, child, face, gx, gy, em_scale, cur_xform, has_xform, is_sideways, is_rtl, char_idx, depth + 1);
                    } while (SUCCEEDED(reader->MoveToNextSibling(&child, sizeof(child))));
                    reader->MoveToParent();
                }
                break;
            }
            default:
                break;
        }
    }

    bool emit_colrv1_run(
        float                   origin_x,
        float                   origin_y,
        DWRITE_GLYPH_RUN const* run,
        uint32_t                char_base)
    {
        if (!run || !run->fontFace || run->glyphCount == 0) return false;

        ComPtr<IDWriteFontFace7> face7;
        if (FAILED(run->fontFace->QueryInterface(IID_PPV_ARGS(face7.GetAddressOf()))) || !face7) {
            return false;
        }
        ComPtr<IDWritePaintReader> reader;
        if (FAILED(face7->CreatePaintReader(
                DWRITE_GLYPH_IMAGE_FORMATS_COLR_PAINT_TREE,
                DWRITE_PAINT_FEATURE_LEVEL_COLR_V1,
                reader.GetAddressOf())) || !reader) {
            return false;
        }

        DWRITE_COLOR_F txt_col{ req->fill_rgb[0], req->fill_rgb[1], req->fill_rgb[2], req->fill_opacity };
        reader->SetTextColor(txt_col);
        reader->SetColorPaletteIndex(0);

        const float em_scale = run->fontEmSize / kRefEmSize;
        const bool is_rtl    = ((run->bidiLevel & 1u) != 0u);
        const float base_deg = (cur_orient == DWRITE_GLYPH_ORIENTATION_ANGLE_90_DEGREES)  ?  90.0f
                             : ((cur_orient == DWRITE_GLYPH_ORIENTATION_ANGLE_180_DEGREES) ? 180.0f
                             : ((cur_orient == DWRITE_GLYPH_ORIENTATION_ANGLE_270_DEGREES) ? 270.0f : 0.0f));
        // DirectWrite vertical orientation contract (IDWriteTextAnalyzer1::GetGlyphOrientationTransform):
        // when isSideways==TRUE, GetGlyphRunOutline emits glyphs rotated -90 deg CCW along +X,
        // so the run transform adds +90 deg CW (making upright CJK stand 0 deg upright & advance along +Y!).
        const float total_deg  = std::fmod(base_deg + (run->isSideways ? 90.0f : 0.0f), 360.0f);
        const bool has_orient  = (std::abs(total_deg) > 1e-3f);
        const Mat2D orient_mat = has_orient ? Mat2D::rotate_deg(total_deg) : Mat2D::identity();

        float pen_x = 0.0f;
        bool emitted_any = false;

        for (UINT32 i = 0; i < run->glyphCount; ++i) {
            uint16_t gid = run->glyphIndices[i];
            float adv = run->glyphAdvances ? run->glyphAdvances[i] : 0.0f;
            float ox  = run->glyphOffsets ? run->glyphOffsets[i].advanceOffset  : 0.0f;
            float oy  = run->glyphOffsets ? run->glyphOffsets[i].ascenderOffset : 0.0f;

            float lx = pen_x + (is_rtl ? -ox : ox);
            float ly = -oy;
            Vec2 rot_pos = has_orient ? orient_mat.apply({ lx, ly }) : Vec2{ lx, ly };
            float gx = origin_x + rot_pos.x;
            float gy = origin_y + rot_pos.y;

            DWRITE_PAINT_ELEMENT root_elem{};
            D2D_RECT_F clip_box{};
            if (SUCCEEDED(reader->SetCurrentGlyph(gid, &root_elem, sizeof(root_elem), &clip_box, nullptr)) &&
                root_elem.paintType != DWRITE_PAINT_TYPE_NONE) {
                const size_t before = out_layout->glyphs.size();
                walk_colrv1_tree(reader.Get(), root_elem, run->fontFace, gx, gy, em_scale,
                                 orient_mat, has_orient, run->isSideways, is_rtl, char_base + i, 0);
                if (out_layout->glyphs.size() > before) emitted_any = true;
            }

            pen_x += is_rtl ? -adv : adv;
        }
        return emitted_any;
    }

    void emit_monochrome_run(
        float                   origin_x,
        float                   origin_y,
        DWRITE_GLYPH_RUN const* run,
        bool                    is_color_layer,
        const float             tint[4],
        uint32_t                char_base)
    {
        if (!run || !run->fontFace || run->glyphCount == 0) return;

        ComPtr<IDWriteFontFace> active_face = run->fontFace;
        float resolved_weight = 400.0f;
        bool  has_var_weight  = false;

        ComPtr<IDWriteFontFace3> face3;
        if (SUCCEEDED(run->fontFace->QueryInterface(IID_PPV_ARGS(face3.GetAddressOf()))) && face3) {
            resolved_weight = static_cast<float>(face3->GetWeight());
        }

        ComPtr<IDWriteFontFace5> face5;
        if (!is_color_layer && SUCCEEDED(run->fontFace->QueryInterface(IID_PPV_ARGS(face5.GetAddressOf()))) && face5) {
            if (face5->HasVariations()) {
                ComPtr<IDWriteFontResource> font_res;
                if (SUCCEEDED(face5->GetFontResource(font_res.GetAddressOf())) && font_res) {
                    DWRITE_FONT_AXIS_VALUE axes[4] = {
                        { DWRITE_FONT_AXIS_TAG_WEIGHT, clamp_f(req->weight, 100.0f, 900.0f) },
                        { DWRITE_FONT_AXIS_TAG_WIDTH,  clamp_f(req->width_axis, 50.0f, 200.0f) },
                        { DWRITE_FONT_AXIS_TAG_SLANT,  clamp_f(req->slant, -20.0f, 20.0f) },
                        { DWRITE_FONT_AXIS_TAG_ITALIC, (std::abs(req->slant) > 8.0f) ? 1.0f : 0.0f }
                    };
                    ComPtr<IDWriteFontFace5> varied;
                    if (SUCCEEDED(font_res->CreateFontFace(run->fontFace->GetSimulations(), axes, 4, varied.GetAddressOf())) && varied) {
                        active_face     = varied;
                        resolved_weight = clamp_f(req->weight, 100.0f, 900.0f);
                        has_var_weight  = true;
                    }
                }
            }
        }

        float extra_bias = 0.0f;
        if (!is_color_layer && !has_var_weight) {
            float dw = clamp_f(req->weight, 100.0f, 900.0f) - resolved_weight;
            extra_bias = clamp_f(dw * 0.00018f, -0.08f, 0.12f);
        }

        const int wq  = static_cast<int>(std::llround(clamp_f(req->weight, 100.0f, 900.0f)));
        const int wdq = static_cast<int>(std::llround(clamp_f(req->width_axis, 50.0f, 200.0f)));
        const int slq = static_cast<int>(std::llround(clamp_f(req->slant, -20.0f, 20.0f) * 2.0f));
        const float em_scale = run->fontEmSize / kRefEmSize;
        const bool is_rtl    = ((run->bidiLevel & 1u) != 0u);
        const float base_deg = (cur_orient == DWRITE_GLYPH_ORIENTATION_ANGLE_90_DEGREES)  ?  90.0f
                             : ((cur_orient == DWRITE_GLYPH_ORIENTATION_ANGLE_180_DEGREES) ? 180.0f
                             : ((cur_orient == DWRITE_GLYPH_ORIENTATION_ANGLE_270_DEGREES) ? 270.0f : 0.0f));
        // DirectWrite vertical orientation contract (IDWriteTextAnalyzer1::GetGlyphOrientationTransform):
        // when isSideways==TRUE, GetGlyphRunOutline emits glyphs rotated -90 deg CCW along +X,
        // so the run transform adds +90 deg CW (making upright CJK stand 0 deg upright & advance along +Y!).
        const float total_deg  = std::fmod(base_deg + (run->isSideways ? 90.0f : 0.0f), 360.0f);
        const bool has_orient  = (std::abs(total_deg) > 1e-3f);
        const Mat2D orient_mat = has_orient ? Mat2D::rotate_deg(total_deg) : Mat2D::identity();

        float pen_x = 0.0f;

        for (UINT32 i = 0; i < run->glyphCount; ++i) {
            uint16_t gid = run->glyphIndices[i];
            float adv = run->glyphAdvances ? run->glyphAdvances[i] : 0.0f;
            float ox  = run->glyphOffsets ? run->glyphOffsets[i].advanceOffset  : 0.0f;
            float oy  = run->glyphOffsets ? run->glyphOffsets[i].ascenderOffset : 0.0f;

            float lx = pen_x + (is_rtl ? -ox : ox);
            float ly = -oy;
            Vec2 rot_pos = has_orient ? orient_mat.apply({ lx, ly }) : Vec2{ lx, ly };
            float gx = origin_x + rot_pos.x;
            float gy = origin_y + rot_pos.y;

            auto geom = get_or_build_glyph_geom(active_face.Get(), gid, wq, wdq, slq, run->isSideways, is_rtl);
            append_placed_glyph(geom, gx, gy, em_scale, is_color_layer, tint, false, tint, tint, tint, tint,
                                has_orient, orient_mat, extra_bias, char_base + i);

            pen_x += is_rtl ? -adv : adv;
        }
    }
};

// Simple DirectWrite renderer for SVG <text> outline extraction
class SvgOutlineTextRenderer final : public IDWriteTextRenderer {
public:
    std::vector<PathSubContour>* out_contours = nullptr;
    float                        max_advance  = 0.0f;

    ULONG STDMETHODCALLTYPE AddRef() noexcept override { return 1; }
    ULONG STDMETHODCALLTYPE Release() noexcept override { return 1; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) noexcept override {
        if (!ppv) return E_POINTER;
        if (riid == __uuidof(IUnknown) ||
            riid == __uuidof(IDWritePixelSnapping) ||
            riid == __uuidof(IDWriteTextRenderer)) {
            *ppv = static_cast<IDWriteTextRenderer*>(this);
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    HRESULT STDMETHODCALLTYPE IsPixelSnappingDisabled(void*, BOOL* d) noexcept override { if (d) *d = TRUE; return S_OK; }
    HRESULT STDMETHODCALLTYPE GetCurrentTransform(void*, DWRITE_MATRIX* m) noexcept override {
        if (m) { m->m11 = 1; m->m12 = 0; m->m21 = 0; m->m22 = 1; m->dx = 0; m->dy = 0; }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPixelsPerDip(void*, FLOAT* p) noexcept override { if (p) *p = 1.0f; return S_OK; }
    HRESULT STDMETHODCALLTYPE DrawUnderline(void*, FLOAT, FLOAT, DWRITE_UNDERLINE const*, IUnknown*) noexcept override { return S_OK; }
    HRESULT STDMETHODCALLTYPE DrawStrikethrough(void*, FLOAT, FLOAT, DWRITE_STRIKETHROUGH const*, IUnknown*) noexcept override { return S_OK; }
    HRESULT STDMETHODCALLTYPE DrawInlineObject(void*, FLOAT, FLOAT, IDWriteInlineObject*, BOOL, BOOL, IUnknown*) noexcept override { return S_OK; }

    HRESULT STDMETHODCALLTYPE DrawGlyphRun(
        void*, FLOAT baselineOriginX, FLOAT baselineOriginY, DWRITE_MEASURING_MODE,
        DWRITE_GLYPH_RUN const* run, DWRITE_GLYPH_RUN_DESCRIPTION const*, IUnknown*) override
    {
        try {
            if (!run || !run->fontFace || run->glyphCount == 0 || !out_contours) return S_OK;
            OutlineGeometrySink sink;
            HRESULT hr = run->fontFace->GetGlyphRunOutline(
                run->fontEmSize,
                run->glyphIndices,
                run->glyphAdvances,
                run->glyphOffsets,
                run->glyphCount,
                run->isSideways,
                (run->bidiLevel & 1u) ? TRUE : FALSE,
                &sink);
            if (SUCCEEDED(hr) && !sink.oom) {
                for (auto& c : sink.contours) {
                    for (auto& s : c.segs) {
                        s.p0.x += baselineOriginX; s.p0.y += baselineOriginY;
                        s.p1.x += baselineOriginX; s.p1.y += baselineOriginY;
                        if (s.kind == SegKind::Quad || s.kind == SegKind::Cubic) {
                            s.p2.x += baselineOriginX; s.p2.y += baselineOriginY;
                        }
                        if (s.kind == SegKind::Cubic) {
                            s.p3.x += baselineOriginX; s.p3.y += baselineOriginY;
                        }
                    }
                    out_contours->push_back(std::move(c));
                }
            }
            float adv = baselineOriginX;
            if (run->glyphAdvances) {
                for (UINT32 i = 0; i < run->glyphCount; ++i) adv += run->glyphAdvances[i];
            }
            max_advance = (std::max)(max_advance, adv);
            return S_OK;
        } catch (...) {
            return E_FAIL;
        }
    }
};

// Per-glyph DirectWrite Bezier outline extractor preserving 1-based logical character index
class StrokeOutlineTextRenderer final : public IDWriteTextRenderer {
public:
    std::vector<ExtractedGlyphContours>* out_glyphs      = nullptr;
    const std::vector<uint32_t>*         utf16_to_cp_idx = nullptr;
    float                                req_weight      = 400.0f;
    bool                                 req_italic      = false;

    ULONG STDMETHODCALLTYPE AddRef() noexcept override { return 1; }
    ULONG STDMETHODCALLTYPE Release() noexcept override { return 1; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) noexcept override {
        if (!ppv) return E_POINTER;
        if (riid == __uuidof(IUnknown) ||
            riid == __uuidof(IDWritePixelSnapping) ||
            riid == __uuidof(IDWriteTextRenderer)) {
            *ppv = static_cast<IDWriteTextRenderer*>(this);
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    HRESULT STDMETHODCALLTYPE IsPixelSnappingDisabled(void*, BOOL* d) noexcept override { if (d) *d = TRUE; return S_OK; }
    HRESULT STDMETHODCALLTYPE GetCurrentTransform(void*, DWRITE_MATRIX* m) noexcept override {
        if (m) { m->m11 = 1; m->m12 = 0; m->m21 = 0; m->m22 = 1; m->dx = 0; m->dy = 0; }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPixelsPerDip(void*, FLOAT* p) noexcept override { if (p) *p = 1.0f; return S_OK; }
    HRESULT STDMETHODCALLTYPE DrawUnderline(void*, FLOAT, FLOAT, DWRITE_UNDERLINE const*, IUnknown*) noexcept override { return S_OK; }
    HRESULT STDMETHODCALLTYPE DrawStrikethrough(void*, FLOAT, FLOAT, DWRITE_STRIKETHROUGH const*, IUnknown*) noexcept override { return S_OK; }
    HRESULT STDMETHODCALLTYPE DrawInlineObject(void*, FLOAT, FLOAT, IDWriteInlineObject*, BOOL, BOOL, IUnknown*) noexcept override { return S_OK; }

    HRESULT STDMETHODCALLTYPE DrawGlyphRun(
        void*, FLOAT baselineOriginX, FLOAT baselineOriginY, DWRITE_MEASURING_MODE,
        DWRITE_GLYPH_RUN const* run, DWRITE_GLYPH_RUN_DESCRIPTION const* desc, IUnknown*) override
    {
        try {
            if (!run || !run->fontFace || run->glyphCount == 0 || !out_glyphs) return S_OK;

            ComPtr<IDWriteFontFace> active_face = run->fontFace;
            ComPtr<IDWriteFontFace5> face5;
            if (SUCCEEDED(run->fontFace->QueryInterface(IID_PPV_ARGS(face5.GetAddressOf()))) && face5 && face5->HasVariations()) {
                ComPtr<IDWriteFontResource> font_res;
                if (SUCCEEDED(face5->GetFontResource(font_res.GetAddressOf())) && font_res) {
                    DWRITE_FONT_AXIS_VALUE axes[3] = {
                        { DWRITE_FONT_AXIS_TAG_WEIGHT, clamp_f(req_weight, 100.0f, 950.0f) },
                        { DWRITE_FONT_AXIS_TAG_ITALIC, req_italic ? 1.0f : 0.0f },
                        { DWRITE_FONT_AXIS_TAG_SLANT,  req_italic ? -12.0f : 0.0f }
                    };
                    ComPtr<IDWriteFontFace5> varied;
                    if (SUCCEEDED(font_res->CreateFontFace(run->fontFace->GetSimulations(), axes, 3, varied.GetAddressOf())) && varied) {
                        active_face = varied;
                    }
                }
            }

            const bool is_rtl = ((run->bidiLevel & 1u) != 0u);
            float pen_x = 0.0f;

            for (UINT32 i = 0; i < run->glyphCount; ++i) {
                const uint16_t gid = run->glyphIndices[i];
                const float adv = run->glyphAdvances ? run->glyphAdvances[i] : 0.0f;
                const float ox  = run->glyphOffsets ? run->glyphOffsets[i].advanceOffset  : 0.0f;
                const float oy  = run->glyphOffsets ? run->glyphOffsets[i].ascenderOffset : 0.0f;

                const float gx = baselineOriginX + pen_x + (is_rtl ? -ox : ox);
                const float gy = baselineOriginY - oy;

                uint32_t char_idx = i + 1u;
                if (desc && utf16_to_cp_idx && !utf16_to_cp_idx->empty()) {
                    UINT32 utf16_pos = desc->textPosition;
                    if (desc->clusterMap && desc->stringLength > 0) {
                        bool found = false;
                        for (UINT32 u = 0; u < desc->stringLength; ++u) {
                            if (desc->clusterMap[u] == i) {
                                utf16_pos = desc->textPosition + u;
                                found = true;
                                break;
                            }
                        }
                        if (!found) {
                            utf16_pos = desc->textPosition + (std::min)(i, desc->stringLength - 1u);
                        }
                    } else {
                        utf16_pos = desc->textPosition + i;
                    }
                    if (utf16_pos < utf16_to_cp_idx->size()) {
                        char_idx = (*utf16_to_cp_idx)[utf16_pos];
                    } else {
                        char_idx = utf16_to_cp_idx->back();
                    }
                }

                OutlineGeometrySink sink;
                HRESULT hr = active_face->GetGlyphRunOutline(
                    run->fontEmSize,
                    &gid,
                    nullptr,
                    nullptr,
                    1,
                    run->isSideways,
                    is_rtl ? TRUE : FALSE,
                    &sink);
                if (SUCCEEDED(hr) && !sink.oom && !sink.contours.empty()) {
                    ExtractedGlyphContours eg{};
                    eg.char_index = char_idx;
                    eg.contours.reserve(sink.contours.size());
                    for (auto& c : sink.contours) {
                        for (auto& s : c.segs) {
                            s.p0.x += gx; s.p0.y += gy;
                            s.p1.x += gx; s.p1.y += gy;
                            if (s.kind == SegKind::Quad || s.kind == SegKind::Cubic) {
                                s.p2.x += gx; s.p2.y += gy;
                            }
                            if (s.kind == SegKind::Cubic) {
                                s.p3.x += gx; s.p3.y += gy;
                            }
                        }
                        eg.contours.push_back(std::move(c));
                    }
                    out_glyphs->push_back(std::move(eg));
                }

                pen_x += is_rtl ? -adv : adv;
            }
            return S_OK;
        } catch (const std::bad_alloc&) {
            return E_OUTOFMEMORY;
        } catch (...) {
            return E_FAIL;
        }
    }
};

}

struct TypographyEngine::Impl {
    HMODULE                 dwrite_dll = nullptr;
    ComPtr<IDWriteFactory>  factory;
    ComPtr<IDWriteFactory2> factory2;
    ComPtr<IDWriteFactory4> factory4;
    ComPtr<IDWriteFactory5> factory5;
    ComPtr<IDWriteFactory6> factory6;
    ComPtr<IDWriteFactory8> factory8;
};

TypographyEngine::TypographyEngine() = default;

TypographyEngine::~TypographyEngine() {
    shutdown();
}

bool TypographyEngine::ensure_initialized() noexcept {
    std::lock_guard<std::mutex> lk(m_mtx);
    if (m_tried_init) return m_dwrite_ok;
    m_tried_init = true;

    try {
        m_impl = std::make_unique<Impl>();
        m_impl->dwrite_dll = LoadLibraryExW(L"dwrite.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!m_impl->dwrite_dll) {
            log_warn(L"TextVec: dwrite.dll unavailable, falling back to procedural vector glyphs");
            return false;
        }

        auto fn_create = reinterpret_cast<FnDWriteCreateFactory>(
            GetProcAddress(m_impl->dwrite_dll, "DWriteCreateFactory"));
        if (!fn_create) {
            FreeLibrary(m_impl->dwrite_dll);
            m_impl->dwrite_dll = nullptr;
            return false;
        }

        ComPtr<IUnknown> unk;
        HRESULT hr = fn_create(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), unk.GetAddressOf());
        if (FAILED(hr) || !unk || FAILED(unk.As(&m_impl->factory))) {
            FreeLibrary(m_impl->dwrite_dll);
            m_impl->dwrite_dll = nullptr;
            return false;
        }

        m_dwrite_ok = true;
        if (SUCCEEDED(m_impl->factory.As(&m_impl->factory2)) && m_impl->factory2) {
            m_colr_ok = true;
        }
        m_impl->factory.As(&m_impl->factory4);
        if (SUCCEEDED(m_impl->factory.As(&m_impl->factory5)) && m_impl->factory5) {
            m_varfont_ok = true;
        }
        m_impl->factory.As(&m_impl->factory6);
        m_impl->factory.As(&m_impl->factory8);
        m_colrv1_ok = (m_impl->factory8 != nullptr || m_impl->factory4 != nullptr);
        return true;
    } catch (...) {
        if (m_impl) {
            m_impl->factory8.Reset();
            m_impl->factory6.Reset();
            m_impl->factory5.Reset();
            m_impl->factory4.Reset();
            m_impl->factory2.Reset();
            m_impl->factory.Reset();
            if (m_impl->dwrite_dll) {
                FreeLibrary(m_impl->dwrite_dll);
                m_impl->dwrite_dll = nullptr;
            }
        }
        m_dwrite_ok = false;
        return false;
    }
}

void TypographyEngine::shutdown() noexcept {
    std::lock_guard<std::mutex> lk(m_mtx);
    m_geom_cache.clear();
    m_geom_lru.clear();
    m_cached_tile_size = 0;
    if (m_impl) {
        m_impl->factory8.Reset();
        m_impl->factory6.Reset();
        m_impl->factory5.Reset();
        m_impl->factory4.Reset();
        m_impl->factory2.Reset();
        m_impl->factory.Reset();
        if (m_impl->dwrite_dll) {
            FreeLibrary(m_impl->dwrite_dll);
            m_impl->dwrite_dll = nullptr;
        }
        m_impl.reset();
    }
    m_tried_init = false;
    m_dwrite_ok  = false;
    m_varfont_ok = false;
    m_colr_ok    = false;
    m_colrv1_ok  = false;
}

void TypographyEngine::clear_cache() {
    std::lock_guard<std::mutex> lk(m_mtx);
    m_geom_cache.clear();
    m_geom_lru.clear();
}

void TypographyEngine::enforce_cache_limit_locked(uint32_t tile_size) {
    if (m_cached_tile_size != tile_size) {
        m_geom_cache.clear();
        m_geom_lru.clear();
        m_cached_tile_size = tile_size;
    }
    const size_t cap = active_glyph_cache_max();
    while (m_geom_cache.size() > cap && !m_geom_lru.empty()) {
        const uint64_t old_k = m_geom_lru.back();
        m_geom_lru.pop_back();
        m_geom_cache.erase(old_k);
    }
}

void TypographyEngine::enforce_cache_limit() {
    std::lock_guard<std::mutex> lk(m_mtx);
    enforce_cache_limit_locked(active_mtsdf_tile_size());
}

size_t TypographyEngine::cached_geom_count() const noexcept {
    std::lock_guard<std::mutex> lk(m_mtx);
    return m_geom_cache.size();
}

bool TypographyEngine::shape_text(
    const MtsdfTextRequest& req,
    float                   max_width_px,
    ShapedTextLayout&       out_layout,
    float                   max_height_px)
{
    out_layout = ShapedTextLayout{};
    out_layout.bounds_min_x =  1e30f;
    out_layout.bounds_min_y =  1e30f;
    out_layout.bounds_max_x = -1e30f;
    out_layout.bounds_max_y = -1e30f;

    if (req.text.empty()) return true;

    if (!ensure_initialized()) {
        shape_fallback_vector_text(req, max_width_px, out_layout);
        apply_per_char_animators(req, out_layout);
        return !out_layout.glyphs.empty();
    }

    std::lock_guard<std::mutex> lk(m_mtx);
    if (!m_impl || !m_impl->factory) {
        shape_fallback_vector_text(req, max_width_px, out_layout);
        apply_per_char_animators(req, out_layout);
        return !out_layout.glyphs.empty();
    }

    const wchar_t* family = req.font_family.empty() ? L"Segoe UI" : req.font_family.c_str();
    const float font_size = clamp_f(req.font_size, 8.0f, 1024.0f);
    const float weight_f  = clamp_f(req.weight, 100.0f, 900.0f);
    const float width_f   = clamp_f(req.width_axis, 50.0f, 200.0f);
    const float slant_f   = clamp_f(req.slant, -20.0f, 20.0f);

    ComPtr<IDWriteTextFormat> fmt;

    if (m_impl->factory6) {
        DWRITE_FONT_AXIS_VALUE axes[4] = {
            { DWRITE_FONT_AXIS_TAG_WEIGHT, weight_f },
            { DWRITE_FONT_AXIS_TAG_WIDTH,  width_f },
            { DWRITE_FONT_AXIS_TAG_SLANT,  slant_f },
            { DWRITE_FONT_AXIS_TAG_ITALIC, (std::abs(slant_f) > 8.0f) ? 1.0f : 0.0f }
        };
        ComPtr<IDWriteTextFormat3> fmt3;
        if (SUCCEEDED(m_impl->factory6->CreateTextFormat(family, nullptr, axes, 4, font_size, L"ja-jp", fmt3.GetAddressOf())) && fmt3) {
            fmt = fmt3;
        }
    }

    if (!fmt) {
        auto dw_weight = static_cast<DWRITE_FONT_WEIGHT>(clamp_i(static_cast<int>(std::llround(weight_f)), 100, 950));
        auto dw_style  = (std::abs(slant_f) > 8.0f) ? DWRITE_FONT_STYLE_ITALIC
                       : ((std::abs(slant_f) > 1.5f) ? DWRITE_FONT_STYLE_OBLIQUE : DWRITE_FONT_STYLE_NORMAL);
        auto dw_stretch = (width_f < 82.0f) ? DWRITE_FONT_STRETCH_CONDENSED
                        : ((width_f > 118.0f) ? DWRITE_FONT_STRETCH_EXPANDED : DWRITE_FONT_STRETCH_NORMAL);
        HRESULT hr = m_impl->factory->CreateTextFormat(
            family, nullptr, dw_weight, dw_style, dw_stretch, font_size, L"ja-jp", fmt.GetAddressOf());
        if (FAILED(hr) || !fmt) {
            hr = m_impl->factory->CreateTextFormat(
                L"Segoe UI", nullptr, dw_weight, dw_style, dw_stretch, font_size, L"en-us", fmt.GetAddressOf());
            if (FAILED(hr) || !fmt) {
                shape_fallback_vector_text(req, max_width_px, out_layout);
                apply_per_char_animators(req, out_layout);
                return !out_layout.glyphs.empty();
            }
        }
    }

    // Configure Horizontal vs Vertical CJK (Tategaki: Top-to-Bottom, Right-to-Left columns)
    if (req.vertical) {
        fmt->SetReadingDirection(DWRITE_READING_DIRECTION_TOP_TO_BOTTOM);
        fmt->SetFlowDirection(DWRITE_FLOW_DIRECTION_RIGHT_TO_LEFT);
    } else {
        fmt->SetReadingDirection(DWRITE_READING_DIRECTION_LEFT_TO_RIGHT);
        fmt->SetFlowDirection(DWRITE_FLOW_DIRECTION_TOP_TO_BOTTOM);
    }

    DWRITE_TEXT_ALIGNMENT ta = (req.align == 0) ? DWRITE_TEXT_ALIGNMENT_LEADING
                             : ((req.align == 2) ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_CENTER);
    fmt->SetTextAlignment(ta);
    fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    fmt->SetWordWrapping(req.word_wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);

    const float ls = clamp_f(req.line_spacing, 0.5f, 4.0f);
    if (!req.vertical) {
        fmt->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, font_size * ls, font_size * 0.8f);
    } else {
        fmt->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, font_size * ls, font_size * 0.5f);
    }

    ComPtr<IDWriteTextLayout> layout;
    const float box_w = (req.box_width > 16.0f) ? clamp_f(req.box_width, 16.0f, 8192.0f) : (std::max)(max_width_px, 64.0f);
    const float box_h = (req.box_height > 16.0f) ? clamp_f(req.box_height, 16.0f, 8192.0f)
                      : (req.vertical ? (std::max)(max_height_px, font_size * 4.0f) : (std::max)(font_size * 2.0f, 64.0f));
    HRESULT hr = m_impl->factory->CreateTextLayout(
        req.text.c_str(),
        static_cast<UINT32>(req.text.size()),
        fmt.Get(),
        box_w,
        box_h,
        layout.GetAddressOf());
    if (FAILED(hr) || !layout) {
        shape_fallback_vector_text(req, max_width_px, out_layout);
        apply_per_char_animators(req, out_layout);
        return !out_layout.glyphs.empty();
    }

    if (std::abs(req.tracking) > 1e-3f) {
        ComPtr<IDWriteTextLayout1> layout1;
        if (SUCCEEDED(layout.As(&layout1)) && layout1) {
            DWRITE_TEXT_RANGE rng{ 0, static_cast<UINT32>(req.text.size()) };
            layout1->SetCharacterSpacing(0.0f, req.tracking, 0.0f, rng);
        }
    }

    ComPtr<IDWriteTypography> typo;
    if (SUCCEEDED(m_impl->factory->CreateTypography(typo.GetAddressOf())) && typo) {
        typo->AddFontFeature({ DWRITE_FONT_FEATURE_TAG_KERNING, 1 });
        typo->AddFontFeature({ DWRITE_FONT_FEATURE_TAG_STANDARD_LIGATURES, 1 });
        typo->AddFontFeature({ DWRITE_FONT_FEATURE_TAG_CONTEXTUAL_ALTERNATES, 1 });
        if (req.vertical) {
            typo->AddFontFeature({ static_cast<DWRITE_FONT_FEATURE_TAG>(DWRITE_MAKE_OPENTYPE_TAG('v','e','r','t')), 1 });
            typo->AddFontFeature({ static_cast<DWRITE_FONT_FEATURE_TAG>(DWRITE_MAKE_OPENTYPE_TAG('v','r','t','2')), 1 });
        }
        DWRITE_TEXT_RANGE rng{ 0, static_cast<UINT32>(req.text.size()) };
        layout->SetTypography(typo.Get(), rng);
    }

    DWRITE_TEXT_METRICS metrics{};
    if (SUCCEEDED(layout->GetMetrics(&metrics))) {
        out_layout.layout_w   = metrics.widthIncludingTrailingWhitespace;
        out_layout.layout_h   = metrics.height;
        out_layout.line_count = (std::max)(metrics.lineCount, 1u);
    }

    const uint32_t cur_tile_sz = active_mtsdf_tile_size();
    enforce_cache_limit_locked(cur_tile_sz);

    MtsdfTextRenderer renderer;
    renderer.factory2   = m_impl->factory2.Get();
    renderer.factory4   = m_impl->factory4.Get();
    renderer.factory8   = m_impl->factory8.Get();
    renderer.req        = &req;
    renderer.geom_lru   = &m_geom_lru;
    renderer.geom_cache = &m_geom_cache;
    renderer.tile_size  = cur_tile_sz;
    renderer.cache_max  = active_glyph_cache_max();
    renderer.out_layout = &out_layout;

    layout->Draw(nullptr, &renderer, 0.0f, 0.0f);
    out_layout.used_dwrite = true;

    if (out_layout.glyphs.empty()) {
        out_layout.bounds_min_x = out_layout.bounds_min_y = 0.0f;
        out_layout.bounds_max_x = out_layout.bounds_max_y = 0.0f;
    } else {
        apply_per_char_animators(req, out_layout);
    }
    return true;
}

void TypographyEngine::shape_fallback_vector_text(const MtsdfTextRequest& req, float max_width_px, ShapedTextLayout& out_layout) {
    const uint32_t cur_tile_sz = active_mtsdf_tile_size();
    const size_t   cache_max   = active_glyph_cache_max();
    enforce_cache_limit_locked(cur_tile_sz);

    const float sz = clamp_f(req.font_size, 12.0f, 512.0f);
    const float em_scale = sz / kRefEmSize;
    const float step_adv = (std::max)(sz * 0.15f, sz * 0.72f + clamp_f(req.tracking, -100.0f, 300.0f));
    const float line_adv = sz * clamp_f(req.line_spacing, 0.5f, 3.0f);
    const float wrap_lim = req.word_wrap ? ((req.box_width > 16.0f) ? req.box_width : safe_finite_f(max_width_px, 1280.0f)) : 1e9f;

    float pen_x = 0.0f;
    float pen_y = 0.0f;
    uint32_t ci = 0;

    for (size_t idx = 0; idx < req.text.size(); ++idx) {
        const wchar_t ch = req.text[idx];
        if (ch >= 0xDC00 && ch <= 0xDFFF && idx > 0 && req.text[idx - 1] >= 0xD800 && req.text[idx - 1] <= 0xDBFF) {
            continue;
        }
        if (ch == L'\n') {
            if (req.vertical) { pen_y = 0.0f; pen_x -= line_adv; }
            else              { pen_x = 0.0f; pen_y += line_adv; }
            ++ci;
            continue;
        }
        if (ch == L' ' || ch == L'\t') {
            if (req.vertical) pen_y += sz * 0.45f;
            else              pen_x += sz * 0.45f;
            ++ci;
            continue;
        }
        if (req.word_wrap && !req.vertical && pen_x + step_adv > wrap_lim && pen_x > 0.0f) {
            pen_x = 0.0f;
            pen_y += line_adv;
        }
        uint64_t key = 0xFB00000000000000ULL ^ static_cast<uint64_t>(ch);
        auto it = m_geom_cache.find(key);
        std::shared_ptr<MtsdfGlyphGeometry> geom;
        if (it != m_geom_cache.end()) {
            m_geom_lru.splice(m_geom_lru.begin(), m_geom_lru, it->second.lru_it);
            geom = it->second.geom;
        } else {
            PathSubContour c;
            c.closed = true;
            float w = 58.0f, h = 76.0f;
            c.segs.push_back({ SegKind::Line, { 6.0f, -h }, { 6.0f + w, -h }, {}, {} });
            c.segs.push_back({ SegKind::Line, { 6.0f + w, -h }, { 6.0f + w, 0.0f }, {}, {} });
            c.segs.push_back({ SegKind::Line, { 6.0f + w, 0.0f }, { 6.0f, 0.0f }, {}, {} });
            c.segs.push_back({ SegKind::Line, { 6.0f, 0.0f }, { 6.0f, -h }, {}, {} });
            geom = build_mtsdf_geometry(key, { c }, cur_tile_sz);
            while (m_geom_cache.size() >= cache_max && !m_geom_lru.empty()) {
                const uint64_t old_k = m_geom_lru.back();
                m_geom_lru.pop_back();
                m_geom_cache.erase(old_k);
            }
            m_geom_lru.push_front(key);
            m_geom_cache[key] = GeomCacheEntry{ geom, m_geom_lru.begin() };
        }
        PlacedMtsdfGlyph pg{};
        pg.glyph_key  = key;
        pg.origin_x   = pen_x;
        pg.origin_y   = pen_y;
        pg.em_scale   = em_scale;
        pg.char_index = ci++;
        pg.geom       = geom;

        out_layout.bounds_min_x = (std::min)(out_layout.bounds_min_x, pen_x + geom->bbox_min_x * em_scale);
        out_layout.bounds_min_y = (std::min)(out_layout.bounds_min_y, pen_y + geom->bbox_min_y * em_scale);
        out_layout.bounds_max_x = (std::max)(out_layout.bounds_max_x, pen_x + geom->bbox_max_x * em_scale);
        out_layout.bounds_max_y = (std::max)(out_layout.bounds_max_y, pen_y + geom->bbox_max_y * em_scale);
        out_layout.glyphs.push_back(std::move(pg));
        if (req.vertical) pen_y += step_adv;
        else              pen_x += step_adv;
    }
    if (out_layout.glyphs.empty()) {
        out_layout.bounds_min_x = out_layout.bounds_min_y = 0.0f;
        out_layout.bounds_max_x = out_layout.bounds_max_y = 0.0f;
    }
}

bool TypographyEngine::extract_text_glyph_contours(
    const std::wstring&                  text,
    const std::wstring&                  font_family,
    float                                font_size,
    float                                weight,
    bool                                 italic,
    std::vector<ExtractedGlyphContours>& out_glyphs,
    float&                               out_layout_w,
    float&                               out_layout_h)
{
    out_glyphs.clear();
    out_layout_w = 0.0f;
    out_layout_h = 0.0f;
    if (text.empty()) return true;

    const float sz = clamp_f(font_size, 8.0f, 1024.0f);
    const float wght = clamp_f(weight, 100.0f, 950.0f);

    // Map each UTF-16 code unit offset to a 1-based Unicode codepoint index
    std::vector<uint32_t> utf16_to_cp(text.size(), 1u);
    uint32_t cp_idx = 0u;
    for (size_t i = 0; i < text.size(); ++i) {
        const wchar_t wc = text[i];
        const bool is_low_surr = (wc >= 0xDC00 && wc <= 0xDFFF && i > 0 && text[i - 1] >= 0xD800 && text[i - 1] <= 0xDBFF);
        if (!is_low_surr) ++cp_idx;
        utf16_to_cp[i] = cp_idx;
    }

    if (ensure_initialized()) {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_impl && m_impl->factory) {
            const wchar_t* fam = font_family.empty() ? L"Microsoft YaHei" : font_family.c_str();
            ComPtr<IDWriteTextFormat> fmt;

            if (m_impl->factory6) {
                DWRITE_FONT_AXIS_VALUE axes[3] = {
                    { DWRITE_FONT_AXIS_TAG_WEIGHT, wght },
                    { DWRITE_FONT_AXIS_TAG_ITALIC, italic ? 1.0f : 0.0f },
                    { DWRITE_FONT_AXIS_TAG_SLANT,  italic ? -12.0f : 0.0f }
                };
                ComPtr<IDWriteTextFormat3> fmt3;
                if (SUCCEEDED(m_impl->factory6->CreateTextFormat(fam, nullptr, axes, 3, sz, L"zh-cn", fmt3.GetAddressOf())) && fmt3) {
                    fmt = fmt3;
                }
            }
            if (!fmt) {
                auto dw_w = static_cast<DWRITE_FONT_WEIGHT>(clamp_i(static_cast<int>(std::llround(wght)), 100, 950));
                auto dw_s = italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL;
                if (FAILED(m_impl->factory->CreateTextFormat(fam, nullptr, dw_w, dw_s, DWRITE_FONT_STRETCH_NORMAL, sz, L"zh-cn", fmt.GetAddressOf())) || !fmt) {
                    if (FAILED(m_impl->factory->CreateTextFormat(L"Microsoft YaHei", nullptr, dw_w, dw_s, DWRITE_FONT_STRETCH_NORMAL, sz, L"zh-cn", fmt.GetAddressOf())) || !fmt) {
                        m_impl->factory->CreateTextFormat(L"Segoe UI", nullptr, dw_w, dw_s, DWRITE_FONT_STRETCH_NORMAL, sz, L"en-us", fmt.GetAddressOf());
                    }
                }
            }

            if (fmt) {
                fmt->SetReadingDirection(DWRITE_READING_DIRECTION_LEFT_TO_RIGHT);
                fmt->SetFlowDirection(DWRITE_FLOW_DIRECTION_TOP_TO_BOTTOM);
                fmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
                fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
                fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);

                ComPtr<IDWriteTextLayout> layout;
                if (SUCCEEDED(m_impl->factory->CreateTextLayout(
                        text.c_str(), static_cast<UINT32>(text.size()),
                        fmt.Get(), 16384.0f, 8192.0f, layout.GetAddressOf())) && layout) {
                    DWRITE_TEXT_METRICS tm{};
                    if (SUCCEEDED(layout->GetMetrics(&tm))) {
                        out_layout_w = tm.widthIncludingTrailingWhitespace;
                        out_layout_h = tm.height;
                    }

                    StrokeOutlineTextRenderer rend;
                    rend.out_glyphs      = &out_glyphs;
                    rend.utf16_to_cp_idx = &utf16_to_cp;
                    rend.req_weight      = wght;
                    rend.req_italic      = italic;
                    layout->Draw(nullptr, &rend, 0.0f, 0.0f);
                    return true;
                }
            }
        }
    }

    // Fallback geometric block contours if DirectWrite is unavailable
    float pen_x = 0.0f;
    float pen_y = 0.0f;
    const float line_h = sz * 1.2f;
    for (size_t i = 0; i < text.size(); ++i) {
        const wchar_t ch = text[i];
        if (ch >= 0xDC00 && ch <= 0xDFFF && i > 0 && text[i - 1] >= 0xD800 && text[i - 1] <= 0xDBFF) continue;
        if (ch == L'\n') { pen_x = 0.0f; pen_y += line_h; continue; }
        if (ch == L' ' || ch == L'\t') { pen_x += sz * 0.45f; continue; }
        PathSubContour c;
        c.closed = true;
        const float gw = sz * 0.65f, gh = sz * 0.78f;
        const float x0 = pen_x + sz * 0.06f, y0 = pen_y;
        c.segs.push_back({ SegKind::Line, { x0, y0 }, { x0 + gw, y0 }, {}, {} });
        c.segs.push_back({ SegKind::Line, { x0 + gw, y0 }, { x0 + gw, y0 + gh }, {}, {} });
        c.segs.push_back({ SegKind::Line, { x0 + gw, y0 + gh }, { x0, y0 + gh }, {}, {} });
        c.segs.push_back({ SegKind::Line, { x0, y0 + gh }, { x0, y0 }, {}, {} });
        ExtractedGlyphContours eg{};
        eg.char_index = utf16_to_cp[i];
        eg.contours.push_back(std::move(c));
        out_glyphs.push_back(std::move(eg));
        pen_x += sz * 0.78f;
    }
    out_layout_w = pen_x;
    out_layout_h = pen_y + line_h;
    return !out_glyphs.empty();
}

bool extract_svg_text_contours(
    const std::wstring&          text,
    const std::wstring&          font_family,
    float                        font_size,
    float                        weight,
    bool                         italic,
    int                          anchor,
    std::vector<PathSubContour>& out_contours,
    float*                       out_advance_x)
{
    out_contours.clear();
    if (out_advance_x) *out_advance_x = 0.0f;
    if (text.empty()) return false;

    const float sz = clamp_f(font_size, 4.0f, 2048.0f);

    // Dynamic DirectWrite extraction with zero dwrite.dll IAT and deterministic RAII handle cleanup
    struct ScopedModule {
        HMODULE mod = nullptr;
        ~ScopedModule() { if (mod) FreeLibrary(mod); }
    };
    {
        ScopedModule dw_dll{ LoadLibraryExW(L"dwrite.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32) };
        if (dw_dll.mod) {
            bool ok = false;
            {
                auto fn_create = reinterpret_cast<FnDWriteCreateFactory>(GetProcAddress(dw_dll.mod, "DWriteCreateFactory"));
                ComPtr<IUnknown> unk;
                ComPtr<IDWriteFactory> factory;
                if (fn_create && SUCCEEDED(fn_create(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), unk.GetAddressOf())) &&
                    unk && SUCCEEDED(unk.As(&factory)) && factory) {
                    auto dw_w = static_cast<DWRITE_FONT_WEIGHT>(clamp_i(static_cast<int>(std::llround(clamp_f(weight, 100.0f, 950.0f))), 100, 950));
                    auto dw_s = italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL;
                    const wchar_t* fam = font_family.empty() ? L"Segoe UI" : font_family.c_str();
                    ComPtr<IDWriteTextFormat> fmt;
                    if (FAILED(factory->CreateTextFormat(fam, nullptr, dw_w, dw_s, DWRITE_FONT_STRETCH_NORMAL, sz, L"ja-jp", fmt.GetAddressOf())) || !fmt) {
                        factory->CreateTextFormat(L"Segoe UI", nullptr, dw_w, dw_s, DWRITE_FONT_STRETCH_NORMAL, sz, L"en-us", fmt.GetAddressOf());
                    }
                    if (fmt) {
                        fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                        ComPtr<IDWriteTextLayout> layout;
                        if (SUCCEEDED(factory->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()),
                                                                fmt.Get(), 16384.0f, 4096.0f, layout.GetAddressOf())) && layout) {
                            DWRITE_LINE_METRICS lm{};
                            UINT32 actual_lines = 0;
                            float baseline_y = sz * 0.8f;
                            if (SUCCEEDED(layout->GetLineMetrics(&lm, 1, &actual_lines)) && actual_lines >= 1) {
                                baseline_y = lm.baseline;
                            }
                            DWRITE_TEXT_METRICS tm{};
                            float text_w = 0.0f;
                            if (SUCCEEDED(layout->GetMetrics(&tm))) {
                                text_w = tm.widthIncludingTrailingWhitespace;
                            }

                            SvgOutlineTextRenderer rend;
                            rend.out_contours = &out_contours;
                            layout->Draw(nullptr, &rend, 0.0f, -baseline_y);

                            float adv = (text_w > 1e-3f) ? text_w : rend.max_advance;
                            if (out_advance_x) *out_advance_x = adv;

                            // SVG text-anchor: 0=start, 1=middle, 2=end
                            float shift_x = (anchor == 1) ? (-0.5f * adv) : ((anchor == 2) ? -adv : 0.0f);
                            if (std::abs(shift_x) > 1e-4f) {
                                for (auto& c : out_contours) {
                                    for (auto& s : c.segs) {
                                        s.p0.x += shift_x; s.p1.x += shift_x;
                                        if (s.kind == SegKind::Quad || s.kind == SegKind::Cubic) s.p2.x += shift_x;
                                        if (s.kind == SegKind::Cubic) s.p3.x += shift_x;
                                    }
                                }
                            }
                            ok = !out_contours.empty();
                        }
                    }
                }
            }
            if (ok) return true;
        }
    }

    // Fallback geometric block glyph contours if DirectWrite is unavailable
    float pen_x = 0.0f;
    for (size_t i = 0; i < text.size(); ++i) {
        const wchar_t ch = text[i];
        if (ch >= 0xDC00 && ch <= 0xDFFF && i > 0 && text[i - 1] >= 0xD800 && text[i - 1] <= 0xDBFF) continue;
        if (ch == L' ' || ch == L'\t') {
            pen_x += sz * 0.45f;
            continue;
        }
        PathSubContour c;
        c.closed = true;
        float w = sz * 0.56f, h = sz * 0.72f;
        float x0 = pen_x + sz * 0.06f, y0 = -h;
        c.segs.push_back({ SegKind::Line, { x0, y0 }, { x0 + w, y0 }, {}, {} });
        c.segs.push_back({ SegKind::Line, { x0 + w, y0 }, { x0 + w, 0.0f }, {}, {} });
        c.segs.push_back({ SegKind::Line, { x0 + w, 0.0f }, { x0, 0.0f }, {}, {} });
        c.segs.push_back({ SegKind::Line, { x0, 0.0f }, { x0, y0 }, {}, {} });
        out_contours.push_back(std::move(c));
        pen_x += sz * 0.68f;
    }
    if (out_advance_x) *out_advance_x = pen_x;
    float shift_x = (anchor == 1) ? (-0.5f * pen_x) : ((anchor == 2) ? -pen_x : 0.0f);
    if (std::abs(shift_x) > 1e-4f) {
        for (auto& c : out_contours) {
            for (auto& s : c.segs) { s.p0.x += shift_x; s.p1.x += shift_x; }
        }
    }
    return !out_contours.empty();
}

}
