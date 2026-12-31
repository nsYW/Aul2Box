#pragma once

#include "common_colorio.hpp"

namespace scio {

struct CubeLutData {
    std::string           title;
    uint32_t              size_3d = 0;            // 2..65 (standard Adobe .cube 17..65)
    float                 domain_min[3] = { 0.0f, 0.0f, 0.0f };
    float                 domain_max[3] = { 1.0f, 1.0f, 1.0f };
    std::vector<uint16_t> rgba16f;                // size_3d^3 * 4 half-floats (R varies fastest, then G, then B)
    bool                  has_shaper_1d = false;
    bool                  valid         = false;
};

// Full Adobe .cube Specification 1.0 parser:
//  - Supports LUT_3D_SIZE (2..65), LUT_1D_SIZE (2..65536, baked into 33^3 or pre-applied shaper)
//  - Supports DOMAIN_MIN / DOMAIN_MAX, LUT_1D_INPUT_RANGE / LUT_3D_INPUT_RANGE, TITLE, '#' comments
//  - Zero external dependencies; NaN/Inf sanitized to finite FP16 values
bool parse_cube_lut_memory(const uint8_t* data, size_t size, CubeLutData& out, uint32_t target_grid_size = 0u);
bool load_cube_lut_file(LPCWSTR path, CubeLutData& out, uint32_t target_grid_size = 0u);

} // namespace scio
