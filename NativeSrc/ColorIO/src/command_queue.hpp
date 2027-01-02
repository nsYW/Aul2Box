#pragma once

#include "common_colorio.hpp"
#include "../../PublicSDK/aul2_queue_ttl.hpp"

namespace scio {

enum class ColorOp : uint32_t {
    None = 0,
    AcesLogGrade,
    GpuScopes,
};

struct AcesGradeParams {
    int   idt_mode       = 0;
    int   odt_mode       = 2;
    float exposure_ev    = 0.0f;
    float temperature    = 0.0f;
    float tint           = 0.0f;
    float contrast       = 1.0f;
    float shadow_bal     = 0.0f;
    float midtone_bal    = 0.0f;
    float highlight_bal  = 0.0f;
    float saturation     = 1.0f;

    float lift_r         = 0.0f;
    float lift_g         = 0.0f;
    float lift_b         = 0.0f;
    float lift_master    = 0.0f;

    float gamma_r        = 1.0f;
    float gamma_g        = 1.0f;
    float gamma_b        = 1.0f;
    float gamma_master   = 1.0f;

    float gain_r         = 1.0f;
    float gain_g         = 1.0f;
    float gain_b         = 1.0f;
    float gain_master    = 1.0f;

    float offset_r       = 0.0f;
    float offset_g       = 0.0f;
    float offset_b       = 0.0f;
    float offset_master  = 0.0f;

    float hvh[6]         = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
    float hvs[6]         = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
    float sat_shadow     = 0.0f;
    float sat_highlight  = 0.0f;
    float mix            = 1.0f;

    bool         legacy_peak = false;
    float        peak_nits    = 100.0f; // SDR=100, HDR PQ/HLG=1000..4000
    std::wstring lut_path;              // Optional Adobe .cube 3D LUT file path
    float        lut_strength = 0.0f;   // 0..1
    int          lut_space    = 0;      // 0=Post-ODT Display LUT, 1=Pre-ODT ACEScct Working Space LUT
    uint32_t     look_only    = 0;      // 1=file, 2..4=procedural look without IDT/ODT
    int          working_space = -1;    // -1=auto (Control Center default), 0=ACEScg, 1=Linear sRGB, 2=Rec.709
};

struct ScopesParams {
    bool  use_oklab_vector = false;
    bool  is_linear_in     = false;
    float hdr_ceiling      = 1.25f;
    int   stride           = 1;
    int   display_mode     = -1;
};

struct ColorGpuCommand {
    ColorOp         op = ColorOp::None;
    AcesGradeParams aces;
    ScopesParams    scopes;
    bool measure_graded = false;
};

class ColorCommandQueue : public aul2_queue::BoundedCommandQueue<ColorGpuCommand, 9u, 256ULL> {};

}
