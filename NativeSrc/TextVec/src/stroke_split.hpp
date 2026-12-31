#pragma once

#include "vector_types.hpp"
#include "typo_mtsdf.hpp"

#include <list>

namespace textvec {

struct StrokeUnit {
    int   id       = 1; // 1-based unit ID
    int   char_idx = 1; // 1-based logical character index
    float cx       = 0.0f;
    float cy       = 0.0f;
    float min_x    = 0.0f;
    float min_y    = 0.0f;
    float max_x    = 0.0f;
    float max_y    = 0.0f;
    float w        = 0.0f;
    float h        = 0.0f;

    // rings[0] = outer contour (positive signed area in Y-down space)
    // rings[1..] = enclosed hole contours (negative signed area in Y-down space)
    std::vector<std::vector<Vec2>> rings;
};

struct StrokeSplitData {
    std::vector<StrokeUnit> units;
    float                   text_w = 0.0f;
    float                   text_h = 0.0f;
    float                   min_x  = 0.0f;
    float                   min_y  = 0.0f;
    float                   max_x  = 0.0f;
    float                   max_y  = 0.0f;

    // Flat stride-10 metadata array: [id, char_idx, cx, cy, min_x, min_y, max_x, max_y, w, h, ...]
    std::vector<double>     flat_meta;
};

struct StrokeUnitTransform {
    float   dx                 = 0.0f;
    float   dy                 = 0.0f;
    float   rot_deg            = 0.0f;
    float   sx                 = 1.0f;
    float   sy                 = 1.0f;
    float   alpha              = 1.0f;
    bool    has_color_override = false;
    uint8_t r                  = 255;
    uint8_t g                  = 255;
    uint8_t b                  = 255;
};

// Pure CPU vector Chinese/Unicode stroke & radical contour splitter + fast AA scanline renderer.
// Bounded LRU cache (max 32 entries), ZERO D3D11 calls, deterministic clear_cache() & shutdown().
class StrokeSplitEngine {
public:
    static constexpr size_t kMaxCacheEntries = 32;

    StrokeSplitEngine() = default;
    ~StrokeSplitEngine() { shutdown(); }

    StrokeSplitEngine(const StrokeSplitEngine&) = delete;
    StrokeSplitEngine& operator=(const StrokeSplitEngine&) = delete;

    std::shared_ptr<const StrokeSplitData> get_or_split(
        TypographyEngine&   typo,
        const std::wstring& text,
        const std::wstring& font_name,
        float               font_size,
        float               weight,
        bool                italic,
        int                 split_mode);

    // Renders all transformed stroke units into a straight-alpha sRGB RGBA8 buffer (w * h * 4 bytes).
    // Clears dst_rgba cleanly to (0, 0, 0, 0) first.
    static bool render_units(
        uint8_t*                   dst_rgba,
        int                        w,
        int                        h,
        const StrokeSplitData&     data,
        uint8_t                    base_r,
        uint8_t                    base_g,
        uint8_t                    base_b,
        const StrokeUnitTransform* xforms,
        size_t                     xform_count,
        float                      origin_x = 0.0f,
        float                      origin_y = 0.0f);

    void clear_cache();
    void shutdown();
    int  cached_count() const noexcept;

private:
    struct CacheKey {
        std::wstring text;
        std::wstring font_name;
        int          font_size_q = 960;
        int          weight_q    = 400;
        bool         italic      = false;
        int          split_mode  = 0;
        int          precision   = 1;

        bool operator==(const CacheKey& o) const noexcept {
            return font_size_q == o.font_size_q &&
                   weight_q    == o.weight_q &&
                   italic      == o.italic &&
                   split_mode  == o.split_mode &&
                   precision   == o.precision &&
                   text        == o.text &&
                   font_name   == o.font_name;
        }
    };

    struct CacheKeyHash {
        size_t operator()(const CacheKey& k) const noexcept {
            uint64_t h = 14695981039346656037ULL;
            auto mix = [&](uint64_t v) { h ^= v; h *= 1099511628211ULL; };
            for (wchar_t c : k.text)      mix(static_cast<uint64_t>(c));
            mix(0xFF01ULL);
            for (wchar_t c : k.font_name) mix(static_cast<uint64_t>(c));
            mix(static_cast<uint64_t>(k.font_size_q));
            mix(static_cast<uint64_t>(k.weight_q));
            mix(k.italic ? 1ULL : 0ULL);
            mix(static_cast<uint64_t>(k.split_mode));
            mix(static_cast<uint64_t>(k.precision));
            return static_cast<size_t>(h);
        }
    };

    struct CacheEntry {
        std::shared_ptr<const StrokeSplitData> data;
        std::list<CacheKey>::iterator          lru_it;
    };

    mutable std::mutex                                        m_mtx;
    std::list<CacheKey>                                       m_lru;
    std::unordered_map<CacheKey, CacheEntry, CacheKeyHash>    m_cache;
};

}
