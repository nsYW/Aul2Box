#pragma once

#include "vector_types.hpp"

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
    uint64_t  glyph_key     = 0;
    float     origin_x      = 0.0f;
    float     origin_y      = 0.0f;
    float     em_scale      = 1.0f;
    float     tint[4]       = { 1.0f, 1.0f, 1.0f, 1.0f };
    bool      is_color_layer = false;
    float     extra_weight_bias = 0.0f;
    std::shared_ptr<MtsdfGlyphGeometry> geom;
};

struct ShapedTextLayout {
    float                         layout_w = 0.0f;
    float                         layout_h = 0.0f;
    float                         bounds_min_x = 0.0f;
    float                         bounds_min_y = 0.0f;
    float                         bounds_max_x = 0.0f;
    float                         bounds_max_y = 0.0f;
    std::vector<PlacedMtsdfGlyph> glyphs;
    bool                          used_dwrite = false;
};

// Dynamic DirectWrite Typography + Variable Fonts + COLR Color Emoji + Analytical MTSDF Engine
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

    void clear_cache();

    bool shape_text(const MtsdfTextRequest& req, float max_width_px, ShapedTextLayout& out_layout);

    bool dwrite_available() const noexcept { return m_dwrite_ok; }
    bool varfont_available() const noexcept { return m_varfont_ok; }
    bool colr_available() const noexcept { return m_colr_ok; }

private:
    struct Impl;
    std::mutex            m_mtx;
    std::unique_ptr<Impl> m_impl;
    bool                  m_tried_init = false;
    bool                  m_dwrite_ok  = false;
    bool                  m_varfont_ok = false;
    bool                  m_colr_ok    = false;

    std::unordered_map<uint64_t, std::shared_ptr<MtsdfGlyphGeometry>> m_geom_cache;

    void shape_fallback_vector_text(const MtsdfTextRequest& req, ShapedTextLayout& out_layout);
};

}
