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
    return h;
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

std::shared_ptr<MtsdfGlyphGeometry> build_mtsdf_geometry(uint64_t key, const std::vector<PathSubContour>& contours) {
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
    if (max_x <= min_x || max_y <= min_y) return g;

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

    const float tile_f = static_cast<float>(kMtsdfTileSize);
    const float inner  = tile_f - 2.0f * kMtsdfPxRange;
    const float gw     = max_x - min_x;
    const float gh     = max_y - min_y;
    const float span   = (std::max)((std::max)(gw, gh), kRefEmSize * 0.72f);
    const float unit_per_tex = (std::max)(span / inner, 1e-4f);
    const float pad_u  = kMtsdfPxRange * unit_per_tex;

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
    int              slant_q) noexcept
{
    uint64_t h = 14695981039346656037ULL;
    h = fnv1a_val(h, glyph_id);
    h = fnv1a_val(h, weight_q);
    h = fnv1a_val(h, width_q);
    h = fnv1a_val(h, slant_q);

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
    return h;
}

class MtsdfTextRenderer final : public IDWriteTextRenderer {
public:
    IDWriteFactory2*                                                  factory2   = nullptr;
    IDWriteFactory4*                                                  factory4   = nullptr;
    const MtsdfTextRequest*                                           req        = nullptr;
    std::unordered_map<uint64_t, std::shared_ptr<MtsdfGlyphGeometry>>* geom_cache = nullptr;
    ShapedTextLayout*                                                 out_layout = nullptr;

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

    HRESULT STDMETHODCALLTYPE DrawGlyphRun(
        void*                          ,
        FLOAT                          baselineOriginX,
        FLOAT                          baselineOriginY,
        DWRITE_MEASURING_MODE          measuringMode,
        DWRITE_GLYPH_RUN const*        glyphRun,
        DWRITE_GLYPH_RUN_DESCRIPTION const* glyphRunDescription,
        IUnknown*                      ) override
    {
        try {
            if (!glyphRun || !glyphRun->fontFace || glyphRun->glyphCount == 0 || !req || !out_layout || !geom_cache) {
                return S_OK;
            }

            if (factory4) {
                ComPtr<IDWriteColorGlyphRunEnumerator1> color_enum;
                const DWRITE_GLYPH_IMAGE_FORMATS fmts =
                    DWRITE_GLYPH_IMAGE_FORMATS_TRUETYPE |
                    DWRITE_GLYPH_IMAGE_FORMATS_CFF |
                    DWRITE_GLYPH_IMAGE_FORMATS_COLR;
                HRESULT hr = factory4->TranslateColorGlyphRun(
                    D2D1_POINT_2F{ baselineOriginX, baselineOriginY },
                    glyphRun,
                    glyphRunDescription,
                    fmts,
                    measuringMode,
                    nullptr,
                    0,
                    color_enum.GetAddressOf());
                if (SUCCEEDED(hr) && color_enum) {
                    BOOL has_run = FALSE;
                    while (SUCCEEDED(color_enum->MoveNext(&has_run)) && has_run) {
                        DWRITE_COLOR_GLYPH_RUN1 const* crun = nullptr;
                        if (SUCCEEDED(color_enum->GetCurrentRun(&crun)) && crun) {
                            bool use_col = (crun->paletteIndex != 0xFFFFu);
                            float tint[4] = {
                                srgb_to_linear_scalar(crun->runColor.r),
                                srgb_to_linear_scalar(crun->runColor.g),
                                srgb_to_linear_scalar(crun->runColor.b),
                                clamp_f(crun->runColor.a, 0.0f, 1.0f)
                            };
                            emit_monochrome_run(crun->baselineOriginX, crun->baselineOriginY, &crun->glyphRun, use_col, tint);
                        }
                    }
                    return S_OK;
                }
            } else if (factory2) {
                ComPtr<IDWriteColorGlyphRunEnumerator> color_enum;
                HRESULT hr = factory2->TranslateColorGlyphRun(
                    baselineOriginX,
                    baselineOriginY,
                    glyphRun,
                    glyphRunDescription,
                    measuringMode,
                    nullptr,
                    0,
                    color_enum.GetAddressOf());
                if (SUCCEEDED(hr) && color_enum) {
                    BOOL has_run = FALSE;
                    while (SUCCEEDED(color_enum->MoveNext(&has_run)) && has_run) {
                        DWRITE_COLOR_GLYPH_RUN const* crun = nullptr;
                        if (SUCCEEDED(color_enum->GetCurrentRun(&crun)) && crun) {
                            bool use_col = (crun->paletteIndex != 0xFFFFu);
                            float tint[4] = {
                                srgb_to_linear_scalar(crun->runColor.r),
                                srgb_to_linear_scalar(crun->runColor.g),
                                srgb_to_linear_scalar(crun->runColor.b),
                                clamp_f(crun->runColor.a, 0.0f, 1.0f)
                            };
                            emit_monochrome_run(crun->baselineOriginX, crun->baselineOriginY, &crun->glyphRun, use_col, tint);
                        }
                    }
                    return S_OK;
                }
            }

            const float white[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
            emit_monochrome_run(baselineOriginX, baselineOriginY, glyphRun, false, white);
            return S_OK;
        } catch (const std::bad_alloc&) {
            return E_OUTOFMEMORY;
        } catch (...) {
            return E_FAIL;
        }
    }

private:
    void emit_monochrome_run(
        float                   origin_x,
        float                   origin_y,
        DWRITE_GLYPH_RUN const* run,
        bool                    is_color_layer,
        const float             tint[4])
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

        // Compute subtle continuous SDF weight delta if static font cannot represent exact continuous wght
        float extra_bias = 0.0f;
        if (!is_color_layer && !has_var_weight) {
            float dw = clamp_f(req->weight, 100.0f, 900.0f) - resolved_weight;
            extra_bias = clamp_f(dw * 0.00018f, -0.08f, 0.12f);
        }

        const int wq  = static_cast<int>(std::llround(clamp_f(req->weight, 100.0f, 900.0f)));
        const int wdq = static_cast<int>(std::llround(clamp_f(req->width_axis, 50.0f, 200.0f)));
        const int slq = static_cast<int>(std::llround(clamp_f(req->slant, -20.0f, 20.0f) * 2.0f));
        const float em_scale = run->fontEmSize / kRefEmSize;
        const bool is_rtl = ((run->bidiLevel & 1u) != 0u);

        float pen_x = origin_x;
        float pen_y = origin_y;

        for (UINT32 i = 0; i < run->glyphCount; ++i) {
            uint16_t gid = run->glyphIndices[i];
            float adv = run->glyphAdvances ? run->glyphAdvances[i] : 0.0f;
            float ox = run->glyphOffsets ? run->glyphOffsets[i].advanceOffset  : 0.0f;
            float oy = run->glyphOffsets ? run->glyphOffsets[i].ascenderOffset : 0.0f;

            float gx = pen_x + (is_rtl ? -ox : ox);
            float gy = pen_y - oy;

            uint64_t key = compute_glyph_key(active_face.Get(), gid, wq, wdq, slq);
            std::shared_ptr<MtsdfGlyphGeometry> geom;
            auto it = geom_cache->find(key);
            if (it != geom_cache->end()) {
                geom = it->second;
            } else {
                OutlineGeometrySink sink;
                HRESULT hr = active_face->GetGlyphRunOutline(
                    kRefEmSize,
                    &gid,
                    nullptr,
                    nullptr,
                    1,
                    run->isSideways,
                    is_rtl ? TRUE : FALSE,
                    &sink);
                if (SUCCEEDED(hr) && !sink.oom && !sink.contours.empty()) {
                    geom = build_mtsdf_geometry(key, sink.contours);
                } else {
                    geom = std::make_shared<MtsdfGlyphGeometry>();
                    geom->key = key;
                }
                if (geom_cache->size() >= 4096) {
                    geom_cache->clear();
                }
                (*geom_cache)[key] = geom;
            }

            if (geom && !geom->segments.empty()) {
                PlacedMtsdfGlyph pg{};
                pg.glyph_key         = key;
                pg.origin_x          = gx;
                pg.origin_y          = gy;
                pg.em_scale          = em_scale;
                pg.tint[0]           = tint[0];
                pg.tint[1]           = tint[1];
                pg.tint[2]           = tint[2];
                pg.tint[3]           = tint[3];
                pg.is_color_layer    = is_color_layer;
                pg.extra_weight_bias = extra_bias;
                pg.geom              = geom;

                float qx0 = gx + geom->bbox_min_x * em_scale;
                float qy0 = gy + geom->bbox_min_y * em_scale;
                float qx1 = gx + geom->bbox_max_x * em_scale;
                float qy1 = gy + geom->bbox_max_y * em_scale;
                out_layout->bounds_min_x = (std::min)(out_layout->bounds_min_x, qx0);
                out_layout->bounds_min_y = (std::min)(out_layout->bounds_min_y, qy0);
                out_layout->bounds_max_x = (std::max)(out_layout->bounds_max_x, qx1);
                out_layout->bounds_max_y = (std::max)(out_layout->bounds_max_y, qy1);

                out_layout->glyphs.push_back(std::move(pg));
            }

            pen_x += is_rtl ? -adv : adv;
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
        return true;
    } catch (...) {
        m_dwrite_ok = false;
        return false;
    }
}

void TypographyEngine::shutdown() noexcept {
    std::lock_guard<std::mutex> lk(m_mtx);
    m_geom_cache.clear();
    if (m_impl) {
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
}

void TypographyEngine::clear_cache() {
    std::lock_guard<std::mutex> lk(m_mtx);
    m_geom_cache.clear();
}

bool TypographyEngine::shape_text(const MtsdfTextRequest& req, float max_width_px, ShapedTextLayout& out_layout) {
    out_layout = ShapedTextLayout{};
    out_layout.bounds_min_x =  1e30f;
    out_layout.bounds_min_y =  1e30f;
    out_layout.bounds_max_x = -1e30f;
    out_layout.bounds_max_y = -1e30f;

    if (req.text.empty()) return true;

    if (!ensure_initialized()) {
        shape_fallback_vector_text(req, out_layout);
        return !out_layout.glyphs.empty();
    }

    std::lock_guard<std::mutex> lk(m_mtx);
    if (!m_impl || !m_impl->factory) {
        shape_fallback_vector_text(req, out_layout);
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
                shape_fallback_vector_text(req, out_layout);
                return !out_layout.glyphs.empty();
            }
        }
    }

    DWRITE_TEXT_ALIGNMENT ta = (req.align == 0) ? DWRITE_TEXT_ALIGNMENT_LEADING
                             : ((req.align == 2) ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_CENTER);
    fmt->SetTextAlignment(ta);
    fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);

    const float ls = clamp_f(req.line_spacing, 0.5f, 4.0f);
    fmt->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, font_size * ls, font_size * 0.8f);

    ComPtr<IDWriteTextLayout> layout;
    const float box_w = (std::max)(max_width_px, 64.0f);
    const float box_h = (std::max)(font_size * 2.0f, 64.0f);
    HRESULT hr = m_impl->factory->CreateTextLayout(
        req.text.c_str(),
        static_cast<UINT32>(req.text.size()),
        fmt.Get(),
        box_w,
        box_h,
        layout.GetAddressOf());
    if (FAILED(hr) || !layout) {
        shape_fallback_vector_text(req, out_layout);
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
        DWRITE_TEXT_RANGE rng{ 0, static_cast<UINT32>(req.text.size()) };
        layout->SetTypography(typo.Get(), rng);
    }

    DWRITE_TEXT_METRICS metrics{};
    if (SUCCEEDED(layout->GetMetrics(&metrics))) {
        out_layout.layout_w = metrics.widthIncludingTrailingWhitespace;
        out_layout.layout_h = metrics.height;
    }

    MtsdfTextRenderer renderer;
    renderer.factory2   = m_impl->factory2.Get();
    renderer.factory4   = m_impl->factory4.Get();
    renderer.req        = &req;
    renderer.geom_cache = &m_geom_cache;
    renderer.out_layout = &out_layout;

    layout->Draw(nullptr, &renderer, 0.0f, 0.0f);
    out_layout.used_dwrite = true;

    if (out_layout.glyphs.empty()) {
        out_layout.bounds_min_x = out_layout.bounds_min_y = 0.0f;
        out_layout.bounds_max_x = out_layout.bounds_max_y = 0.0f;
    }
    return true;
}

void TypographyEngine::shape_fallback_vector_text(const MtsdfTextRequest& req, ShapedTextLayout& out_layout) {
    const float sz = clamp_f(req.font_size, 12.0f, 512.0f);
    const float em_scale = sz / kRefEmSize;
    float pen_x = 0.0f;
    float pen_y = 0.0f;

    // Synthesize clean geometric rounded-block glyphs so output is still valid MTSDF
    for (wchar_t ch : req.text) {
        if (ch == L'\n') {
            pen_x = 0.0f;
            pen_y += sz * clamp_f(req.line_spacing, 0.5f, 3.0f);
            continue;
        }
        if (ch == L' ' || ch == L'\t') {
            pen_x += sz * 0.45f;
            continue;
        }
        uint64_t key = 0xFB00000000000000ULL ^ static_cast<uint64_t>(ch);
        auto it = m_geom_cache.find(key);
        std::shared_ptr<MtsdfGlyphGeometry> geom;
        if (it != m_geom_cache.end()) {
            geom = it->second;
        } else {
            PathSubContour c;
            c.closed = true;
            float w = 58.0f, h = 76.0f;
            c.segs.push_back({ SegKind::Line, { 6.0f, -h }, { 6.0f + w, -h }, {}, {} });
            c.segs.push_back({ SegKind::Line, { 6.0f + w, -h }, { 6.0f + w, 0.0f }, {}, {} });
            c.segs.push_back({ SegKind::Line, { 6.0f + w, 0.0f }, { 6.0f, 0.0f }, {}, {} });
            c.segs.push_back({ SegKind::Line, { 6.0f, 0.0f }, { 6.0f, -h }, {}, {} });
            geom = build_mtsdf_geometry(key, { c });
            m_geom_cache[key] = geom;
        }
        PlacedMtsdfGlyph pg{};
        pg.glyph_key = key;
        pg.origin_x  = pen_x;
        pg.origin_y  = pen_y;
        pg.em_scale  = em_scale;
        pg.geom      = geom;

        out_layout.bounds_min_x = (std::min)(out_layout.bounds_min_x, pen_x + geom->bbox_min_x * em_scale);
        out_layout.bounds_min_y = (std::min)(out_layout.bounds_min_y, pen_y + geom->bbox_min_y * em_scale);
        out_layout.bounds_max_x = (std::max)(out_layout.bounds_max_x, pen_x + geom->bbox_max_x * em_scale);
        out_layout.bounds_max_y = (std::max)(out_layout.bounds_max_y, pen_y + geom->bbox_max_y * em_scale);
        out_layout.glyphs.push_back(std::move(pg));
        pen_x += sz * 0.72f + req.tracking;
    }
}

}
