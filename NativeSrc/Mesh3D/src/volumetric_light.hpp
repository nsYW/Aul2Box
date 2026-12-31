#pragma once

#include "common_mesh3d.hpp"

namespace mesh3d {

struct Light3DParams {
    int   kind           = 0;       // 0=Point, 1=Directional, 2=Spot
    float lx             = 0.0f;
    float ly             = 0.0f;
    float lz             = 0.0f;
    float tx             = 0.0f;
    float ty             = 0.0f;
    float tz             = 100.0f;
    float r              = 1.0f;
    float g              = 0.96f;
    float b              = 0.88f;
    float intensity      = 1.4f;
    float range          = 1600.0f;
    float cone_deg       = 45.0f;
    float cam_x          = 0.0f;
    float cam_y          = 0.0f;
    float cam_z          = -1024.0f;
    float cam_tx         = 0.0f;
    float cam_ty         = 0.0f;
    float cam_tz         = 0.0f;
    float cam_ux         = 0.0f;
    float cam_uy         = -1.0f;
    float cam_uz         = 0.0f;
    float cam_fov        = 45.0f;
    bool  show_gizmo     = true;
    bool  show_volumetric = true;
};

struct alignas(16) CBLight3D {
    float light_pos_kind[4];    // xyz = light_pos, w = kind (0=Point, 1=Dir, 2=Spot)
    float light_dir_len[4];     // xyz = unit dir (L -> T), w = beam_len
    float light_right_cone[4];  // xyz = unit basis B perp to dir, w = half_cone_rad
    float light_up_range[4];    // xyz = unit basis V perp to dir, w = range
    float color_intensity[4];   // xyz = linear RGB color, w = intensity
    float cam_pos_tan[4];       // xyz = cam_pos, w = tan(fov_rad * 0.5)
    float cam_fwd_aspect[4];    // xyz = unit cam_fwd, w = aspect (w / h)
    float cam_right_px[4];      // xyz = unit cam_right, w = 2 * tan_half / h
    float cam_up_flags[4];      // xyz = unit cam_up, w = flags (bit0=gizmo, bit1=volumetric)
    float target_pos_rad[4];    // xyz = target_pos, w = orb / disc / lamp radius
};
static_assert(sizeof(CBLight3D) == 160 && (sizeof(CBLight3D) % 16) == 0);

void pack_light3d_cb(const Light3DParams& p, int w, int h, CBLight3D& out) noexcept;

// Exact 1:1 CPU analytic fallback used only when no D3D11 device has been bound yet.
void render_light_3d_cpu(PIXEL_RGBA* dst, int w, int h, const CBLight3D& cb) noexcept;

} // namespace mesh3d
