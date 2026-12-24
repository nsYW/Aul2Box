#pragma once

#include "common_textvec.hpp"

namespace textvec {

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;

    Vec2() = default;
    Vec2(float xx, float yy) noexcept : x(xx), y(yy) {}

    Vec2 operator+(const Vec2& o) const noexcept { return { x + o.x, y + o.y }; }
    Vec2 operator-(const Vec2& o) const noexcept { return { x - o.x, y - o.y }; }
    Vec2 operator*(float s) const noexcept { return { x * s, y * s }; }
    Vec2 operator/(float s) const noexcept { return { x / s, y / s }; }
    Vec2& operator+=(const Vec2& o) noexcept { x += o.x; y += o.y; return *this; }
    Vec2& operator-=(const Vec2& o) noexcept { x -= o.x; y -= o.y; return *this; }
};

inline float dot2(Vec2 a, Vec2 b) noexcept { return a.x * b.x + a.y * b.y; }
inline float cross2(Vec2 a, Vec2 b) noexcept { return a.x * b.y - a.y * b.x; }
inline float len2_sq(Vec2 a) noexcept { return a.x * a.x + a.y * a.y; }
inline float len2(Vec2 a) noexcept { return std::sqrt(len2_sq(a)); }
inline Vec2  norm2(Vec2 a) noexcept {
    float l = len2(a);
    return (l > 1e-7f) ? Vec2(a.x / l, a.y / l) : Vec2(1.0f, 0.0f);
}

struct Mat2D {
    float a = 1.0f, b = 0.0f, c = 0.0f, d = 1.0f, e = 0.0f, f = 0.0f;

    static Mat2D identity() noexcept { return {}; }
    static Mat2D translate(float tx, float ty) noexcept { return { 1, 0, 0, 1, tx, ty }; }
    static Mat2D scale(float sx, float sy) noexcept { return { sx, 0, 0, sy, 0, 0 }; }
    static Mat2D rotate_deg(float deg) noexcept {
        float r = deg * kDegToRad;
        float cs = std::cos(r), sn = std::sin(r);
        return { cs, sn, -sn, cs, 0, 0 };
    }
    static Mat2D skew_x_deg(float deg) noexcept {
        return { 1.0f, 0.0f, std::tan(deg * kDegToRad), 1.0f, 0.0f, 0.0f };
    }
    static Mat2D skew_y_deg(float deg) noexcept {
        return { 1.0f, std::tan(deg * kDegToRad), 0.0f, 1.0f, 0.0f, 0.0f };
    }

    Mat2D operator*(const Mat2D& rhs) const noexcept {
        return {
            a * rhs.a + c * rhs.b,
            b * rhs.a + d * rhs.b,
            a * rhs.c + c * rhs.d,
            b * rhs.c + d * rhs.d,
            a * rhs.e + c * rhs.f + e,
            b * rhs.e + d * rhs.f + f
        };
    }

    Vec2 apply(Vec2 p) const noexcept {
        return { a * p.x + c * p.y + e, b * p.x + d * p.y + f };
    }

    float avg_scale() const noexcept {
        float sx = std::sqrt(a * a + b * b);
        float sy = std::sqrt(c * c + d * d);
        return 0.5f * (sx + sy);
    }
};

struct ColorRGBA {
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
    float a = 1.0f;

    static ColorRGBA from_srgb_u8(uint8_t rr, uint8_t gg, uint8_t bb, uint8_t aa = 255) noexcept {
        return {
            srgb_to_linear_scalar(static_cast<float>(rr) / 255.0f),
            srgb_to_linear_scalar(static_cast<float>(gg) / 255.0f),
            srgb_to_linear_scalar(static_cast<float>(bb) / 255.0f),
            static_cast<float>(aa) / 255.0f
        };
    }

    static ColorRGBA from_srgb_f(float rr, float gg, float bb, float aa = 1.0f) noexcept {
        return {
            srgb_to_linear_scalar(rr),
            srgb_to_linear_scalar(gg),
            srgb_to_linear_scalar(bb),
            clamp_f(aa, 0.0f, 1.0f)
        };
    }
};

enum class PaintKind : uint8_t {
    None           = 0,
    Solid          = 1,
    LinearGradient = 2,
    RadialGradient = 3
};

struct GradientStop {
    float     offset = 0.0f;
    ColorRGBA color{};
};

struct PaintDef {
    PaintKind kind = PaintKind::None;
    ColorRGBA solid{};
    float     x0 = 0.0f, y0 = 0.0f, x1 = 1.0f, y1 = 0.0f;
    float     radius = 1.0f;
    bool      object_bbox_units = true;
    int       spread_mode = 0;
    std::vector<GradientStop> stops;
};

enum class FillRule : uint8_t {
    NonZero = 0,
    EvenOdd = 1
};

enum class LineCap : uint8_t {
    Butt   = 0,
    Round  = 1,
    Square = 2
};

enum class LineJoin : uint8_t {
    Miter = 0,
    Round = 1,
    Bevel = 2
};

enum class SegKind : uint8_t {
    Line  = 1,
    Quad  = 2,
    Cubic = 3
};

struct BezierSeg {
    SegKind kind = SegKind::Line;
    Vec2    p0{}, p1{}, p2{}, p3{};
};

struct PathSubContour {
    std::vector<BezierSeg> segs;
    bool                   closed = false;
};

enum class MaskMode : uint8_t {
    None     = 0,
    Alpha    = 1,
    InvAlpha = 2,
    Luma     = 3,
    InvLuma  = 4
};

enum class ClipCombineOp : uint8_t {
    Add       = 0,
    Subtract  = 1,
    Intersect = 2
};

enum class ShapeNodeKind : uint8_t {
    Path             = 0,
    MaskedGroupBegin = 1,
    MaskedGroupMatte = 2,
    MaskedGroupEnd   = 3
};

struct ClipContourRef {
    std::vector<PathSubContour> contours;
    Mat2D                       transform         = Mat2D::identity();
    FillRule                    fill_rule         = FillRule::NonZero;
    ClipCombineOp               op                = ClipCombineOp::Add;
    bool                        inverted          = false;
    bool                        object_bbox_units = false;
};

struct VectorShape {
    ShapeNodeKind               node_kind = ShapeNodeKind::Path;
    MaskMode                    mask_mode = MaskMode::None;
    std::vector<ClipContourRef> clips;

    std::vector<PathSubContour> contours;
    Mat2D      transform = Mat2D::identity();

    PaintDef   fill{};
    FillRule   fill_rule    = FillRule::NonZero;
    float      fill_opacity = 1.0f;

    PaintDef   stroke{};
    float      stroke_width   = 0.0f;
    float      stroke_opacity = 1.0f;
    LineCap    line_cap       = LineCap::Butt;
    LineJoin   line_join      = LineJoin::Miter;
    float      miter_limit    = 4.0f;
    std::vector<float> dash_array;
    float      dash_offset    = 0.0f;

    bool       has_trim       = false;
    float      trim_start     = 0.0f;
    float      trim_end       = 100.0f;
    float      trim_offset    = 0.0f;
    bool       trim_indiv     = false;

    float      opacity        = 1.0f;
    float      hdr_boost      = 1.0f;
};

struct VectorScene {
    float view_x = 0.0f;
    float view_y = 0.0f;
    float view_w = 512.0f;
    float view_h = 512.0f;
    float fps    = 30.0f;
    float duration_sec = 0.0f;
    int   layer_count  = 0;
    bool  valid        = false;
    std::vector<VectorShape> shapes;
};

struct VecVertexGPU {
    float pos[2];
    float local[2];
    float color[4];
};
static_assert(sizeof(VecVertexGPU) == 32);

enum class BatchCmd : uint8_t {
    Draw               = 0,
    ClipClear          = 1,
    ClipWriteAdd       = 2,
    ClipWriteSub       = 3,
    ClipWriteIntersect = 4,
    ClipEnable         = 5,
    ClipDisable        = 6,
    MaskBeginContent   = 7,
    MaskBeginMatte     = 8,
    MaskComposite      = 9
};

struct DrawBatchGPU {
    BatchCmd  cmd           = BatchCmd::Draw;
    MaskMode  mask_mode     = MaskMode::None;
    uint8_t   clip_init_val = 0;
    uint8_t   clip_ref_val  = 1;
    uint32_t  index_offset  = 0;
    uint32_t  index_count   = 0;
    PaintDef  paint{};
    float     opacity       = 1.0f;
    float     hdr_boost     = 1.0f;
};

struct TessellatedMesh2D {
    std::vector<VecVertexGPU> vertices;
    std::vector<uint32_t>     indices;
    std::vector<DrawBatchGPU> batches;
};

// GPU MTSDF Segment matching HLSL MtsdfSegment (48 bytes)
struct MtsdfSegmentGPU {
    float    p0[2];
    float    p1[2];
    float    p2[2];
    float    p3[2];
    uint32_t type;
    uint32_t color_mask;
    uint32_t contour_id;
    uint32_t pad0;
};
static_assert(sizeof(MtsdfSegmentGPU) == 48);

// GPU MTSDF Glyph Quad Vertex (40 bytes)
struct GlyphVertexGPU {
    float pos[2];
    float uv[2];
    float glyph_uv[2];
    float tint[4];
    float use_tint;
};
static_assert(sizeof(GlyphVertexGPU) == 44);

struct PathModifierParams {
    float trim_start   = 0.0f;
    float trim_end     = 100.0f;
    float trim_offset  = 0.0f;
    float stroke_scale = 1.0f;
    float dash_len     = 0.0f;
    float dash_gap     = 0.0f;
    float dash_offset  = 0.0f;
    float path_offset  = 0.0f;
    float wiggle_amp   = 0.0f;
    float wiggle_freq  = 3.0f;
    float wiggle_phase = 0.0f;
};

enum class VectorOp : uint8_t {
    SvgOrLottie     = 0,
    MtsdfText       = 1,
    ParametricShape = 2
};

struct SvgLottieRequest {
    std::wstring file_path;
    std::string  svg_text;
    int          preset        = 0;
    PathModifierParams mods{};
    float        speed         = 1.0f;
    int          loop_mode     = 0;
    float        manual_time   = 0.0f;
    bool         use_manual_t  = false;
    float        pos_x         = 0.0f;
    float        pos_y         = 0.0f;
    float        scale         = 1.0f;
    float        rotate_deg    = 0.0f;
    float        hdr_boost     = 1.0f;
    float        opacity       = 1.0f;
};

struct MtsdfTextRequest {
    std::wstring text          = L"AviUtl2 TextVec\nMTSDF Typography";
    std::wstring font_family   = L"Segoe UI";
    int          align         = 1;
    float        weight        = 400.0f;
    float        width_axis    = 100.0f;
    float        slant         = 0.0f;
    float        tracking      = 0.0f;
    float        line_spacing  = 1.2f;
    float        font_size     = 72.0f;
    float        zoom          = 1.0f;
    float        pos_x         = 0.0f;
    float        pos_y         = 0.0f;
    float        rotate_deg    = 0.0f;

    float        fill_rgb[3]   = { 1.0f, 1.0f, 1.0f };
    float        fill_opacity  = 1.0f;
    float        hdr_boost     = 1.0f;

    float        outline_width = 2.0f;
    float        outline_rgb1[3] = { 0.09f, 0.14f, 0.22f };
    float        outline_rgb2[3] = { 0.22f, 0.80f, 1.00f };
    float        bevel_strength  = 0.25f;

    float        glow_radius     = 4.0f;
    float        glow_intensity  = 0.8f;
    float        glow_rgb[3]     = { 0.27f, 0.67f, 1.0f };

    float        shadow_opacity  = 0.55f;
    float        shadow_blur     = 6.0f;
    float        shadow_dx       = 6.0f;
    float        shadow_dy       = 8.0f;
    float        shadow_rgb[3]   = { 0.0f, 0.0f, 0.0f };

    // Vertical CJK (Tategaki) & Word Wrap layout controls
    bool         vertical        = false;
    bool         word_wrap       = false;
    float        box_width       = 0.0f;
    float        box_height      = 0.0f;

    // Per-character Range-Selector animator offsets
    float        anim_progress   = 1.0f; // 1.0 = settled/identity, 0.0 = full offset
    float        anim_stagger    = 0.0f; // 0..1 per-character stagger ramp
    float        anim_offset_x   = 0.0f;
    float        anim_offset_y   = 0.0f;
    float        anim_scale      = 1.0f;
    float        anim_rotate_deg = 0.0f;
    float        anim_alpha      = 1.0f;
};

struct ShapeLayerRequest {
    int   shape_type    = 0;
    float size_w        = 320.0f;
    float size_h        = 320.0f;
    float corner_radius = 36.0f;
    int   points        = 5;
    float inner_ratio   = 0.45f;

    PathModifierParams mods{};

    int   fill_mode     = 1;
    float fill_rgb1[3]  = { 0.18f, 0.65f, 1.0f };
    float fill_rgb2[3]  = { 0.95f, 0.24f, 0.62f };
    float grad_angle    = 45.0f;
    float fill_opacity  = 0.85f;

    float stroke_width  = 12.0f;
    float stroke_rgb[3] = { 1.0f, 0.96f, 0.82f };
    float stroke_hdr    = 2.0f;
    int   line_cap      = 1;
    int   line_join     = 1;

    float pos_x         = 0.0f;
    float pos_y         = 0.0f;
    float scale         = 1.0f;
    float rotate_deg    = 0.0f;
    float wiggle_speed  = 1.5f;
};

struct VectorRequest {
    VectorOp         op          = VectorOp::SvgOrLottie;
    int              width       = 1280;
    int              height      = 720;
    double           object_time = 0.0;
    int              frame_index = 0;

    SvgLottieRequest  svg_lottie{};
    MtsdfTextRequest  text{};
    ShapeLayerRequest shape{};
};

struct FileInfoSummary {
    int valid       = 0;
    int format      = 0;
    int width       = 0;
    int height      = 0;
    int fps         = 0;
    int duration_ms = 0;
    int shapes      = 0;
    int layers      = 0;
};

class RenderCommandQueue {
public:
    static constexpr size_t kMaxPending = 256;

    int32_t enqueue(VectorRequest&& req) {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_queue.size() >= kMaxPending) {
            auto oldest = m_queue.begin();
            for (auto it = m_queue.begin(); it != m_queue.end(); ++it) {
                if (it->first < oldest->first) oldest = it;
            }
            m_queue.erase(oldest);
        }
        int32_t tok = ++m_next_token;
        if (tok <= 0 || tok >= 0x7FFFFFF0) {
            m_next_token = 1;
            tok = 1;
        }
        m_queue.emplace(tok, std::move(req));
        return tok;
    }

    bool consume(int32_t token, VectorRequest& out) {
        if (token <= 0) return false;
        std::lock_guard<std::mutex> lk(m_mtx);
        auto it = m_queue.find(token);
        if (it == m_queue.end()) return false;
        out = std::move(it->second);
        m_queue.erase(it);
        return true;
    }

    void clear() {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_queue.clear();
    }

    int pending_count() const {
        std::lock_guard<std::mutex> lk(m_mtx);
        return static_cast<int>(m_queue.size());
    }

private:
    mutable std::mutex                      m_mtx;
    int32_t                                 m_next_token = 0;
    std::unordered_map<int32_t, VectorRequest> m_queue;
};

}
