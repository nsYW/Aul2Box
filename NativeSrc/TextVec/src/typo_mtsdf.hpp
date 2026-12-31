#pragma once

#include "vector_types.hpp"

#include <list>

namespace textvec {

// Analytical glyph contour package ready for GPU MTSDF Compute baking
struct MtsdfGlyphGeometry {
    uint64_t                     key          = 0;
    float                        bbox_min_x   = 0.0f;
    float                        bbox_min_y   = 0.0f;
    float                        bbox_max_x   = 0.0f;
    float                        bbox_max_y   = 0.0f;
    float                        scale_x      = 1.0f;
    float                        scale_y      = 1.0f;
    float                        winding_sign = 1.0f;
    std::vector<MtsdfSegmentGPU> segments;
};

struct PlacedMtsdfGlyph {
    uint64_t  glyph_key         = 0;
    float     origin_x          = 0.0f;
    float     origin_y          = 0.0f;
    float     em_scale          = 1.0f;
    float     tint[4]           = { 1.0f, 1.0f, 1.0f, 1.0f };
    float     tint00[4]         = { 1.0f, 1.0f, 1.0f, 1.0f };
    float     tint10[4]         = { 1.0f, 1.0f, 1.0f, 1.0f };
    float     tint11[4]         = { 1.0f, 1.0f, 1.0f, 1.0f };
    float     tint01[4]         = { 1.0f, 1.0f, 1.0f, 1.0f };
    bool      has_corner_tints  = false;
    bool      is_color_layer    = false;
    bool      has_local_xform   = false;
    Mat2D     local_xform       = Mat2D::identity();
    float     extra_weight_bias = 0.0f;

    // Per-character animator transform resolved per logical character cluster
    uint32_t  char_index        = 0;
    float     anim_dx           = 0.0f;
    float     anim_dy           = 0.0f;
    float     anim_scale        = 1.0f;
    float     anim_rot_deg      = 0.0f;
    float     anim_alpha        = 1.0f;

    std::shared_ptr<MtsdfGlyphGeometry> geom;
};

struct ExtractedGlyphContours {
    uint32_t                    char_index = 1; // 1-based logical Unicode codepoint index
    std::vector<PathSubContour> contours;
};

struct ShapedTextLayout {
    float                         layout_w     = 0.0f;
    float                         layout_h     = 0.0f;
    float                         bounds_min_x = 0.0f;
    float                         bounds_min_y = 0.0f;
    float                         bounds_max_x = 0.0f;
    float                         bounds_max_y = 0.0f;
    uint32_t                      char_count   = 0;
    uint32_t                      line_count   = 1;
    std::vector<PlacedMtsdfGlyph> glyphs;
    bool                          used_dwrite  = false;
    bool                          used_colrv1  = false;
};

// Dynamic DirectWrite Typography + Variable Fonts + COLRv1/COLRv0 Color Emoji + Vertical CJK + Analytical MTSDF Engine
// ZERO dwrite.dll IAT: loads dwrite.dll via LoadLibraryExW(..., LOAD_LIBRARY_SEARCH_SYSTEM32)
class TypographyEngine {
public:
    TypographyEngine();
    ~TypographyEngine();

    TypographyEngine(const TypographyEngine&) = delete;
    TypographyEngine& operator=(const TypographyEngine&) = delete;

    bool ensure_initialized() noexcept;

    // Deterministic teardown (called in UninitializePlugin(), NEVER in DllMain!)
    void shutdown() noexcept;

    struct GeomCacheEntry {
        std::shared_ptr<MtsdfGlyphGeometry> geom;
        std::list<uint64_t>::iterator       lru_it;
    };

    void clear_cache();
    void enforce_cache_limit();
    size_t cached_geom_count() const noexcept;

    bool shape_text(
        const MtsdfTextRequest& req,
        float                   max_width_px,
        ShapedTextLayout&       out_layout,
        float                   max_height_px = 4096.0f);

    // Extract exact positioned TrueType/OpenType Bezier contours per glyph with 1-based char_index
    bool extract_text_glyph_contours(
        const std::wstring&                  text,
        const std::wstring&                  font_family,
        float                                font_size,
        float                                weight,
        bool                                 italic,
        std::vector<ExtractedGlyphContours>& out_glyphs,
        float&                               out_layout_w,
        float&                               out_layout_h);

    bool dwrite_available() const noexcept { return m_dwrite_ok; }
    bool varfont_available() const noexcept { return m_varfont_ok; }
    bool colr_available() const noexcept { return m_colr_ok; }
    bool colrv1_available() const noexcept { return m_colrv1_ok; }

private:
    struct Impl;
    mutable std::mutex    m_mtx;
    std::unique_ptr<Impl> m_impl;
    bool                  m_tried_init = false;
    bool                  m_dwrite_ok  = false;
    bool                  m_varfont_ok = false;
    bool                  m_colr_ok    = false;
    bool                  m_colrv1_ok  = false;

    uint32_t                                           m_cached_tile_size = 0;
    std::list<uint64_t>                                m_geom_lru;
    std::unordered_map<uint64_t, GeomCacheEntry>       m_geom_cache;

    void enforce_cache_limit_locked(uint32_t tile_size);
    void shape_fallback_vector_text(const MtsdfTextRequest& req, float max_width_px, ShapedTextLayout& out_layout);
};

// Extract vector Bezier contours for SVG <text>/<tspan> elements using dynamic DirectWrite (with vector fallback).
// Coordinates are emitted in SVG baseline space (origin at baseline y=0, x anchored per anchor: 0=start, 1=middle, 2=end).
bool extract_svg_text_contours(
    const std::wstring&          text,
    const std::wstring&          font_family,
    float                        font_size,
    float                        weight,
    bool                         italic,
    int                          anchor,
    std::vector<PathSubContour>& out_contours,
    float*                       out_advance_x = nullptr);

}
