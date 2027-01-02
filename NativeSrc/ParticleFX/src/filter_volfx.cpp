#include "common_volfx.hpp"
#include "../../PublicSDK/rgb_item.hpp"
#include "../../PublicSDK/aul2box_bus.hpp"
#include "../../PublicSDK/aul2_dispatch.hpp"
#include "../../PublicSDK/automatic_output.hpp"
#include "command_queue.hpp"
#include "gpu_engine.hpp"
#include "../../PublicSDK/host_texture_views.hpp"

// Native Zero-Copy HDR .auf2 Filters hosted inside ParticleFX.aux2:
//  1. "ParticleFX GPU 1M Particles"          (FLAG_VIDEO | FLAG_INPUT  | FLAG_USERDATA)
//  2. "ParticleFX GPU Layer Dissolve"        (FLAG_VIDEO | FLAG_FILTER | FLAG_USERDATA) - Live RGB+Alpha 1M particle dissolve
//  3. "ParticleFX 3D Volumetric Clouds"      (FLAG_VIDEO | FLAG_INPUT  | FLAG_USERDATA) - Half-res bilateral upsampled
//  4. "ParticleFX 3D Volumetric Fire & Smoke"(FLAG_VIDEO | FLAG_FILTER | FLAG_USERDATA)
//  5. "ParticleFX GPU 2D MLS-MPM"            (FLAG_VIDEO | FLAG_FILTER | FLAG_USERDATA) - 256^2 grid live RGB pixel melting
//  6. "ParticleFX::Dispatch"                 (Hidden Zero-Copy Script Bridge, FLAG_HIDEMENU gated >= 2011000)

namespace volfx {

extern CommandQueue* g_cmd_queue;
extern VolGpuEngine* g_gpu_engine;

namespace {

struct InstanceUserData {
    int64_t               effect_id = 0;
    int64_t               sim_id    = 0;
    VolGpuEngine::SimKind sim_kind  = VolGpuEngine::SimKind::None;
    bool                  has_sim   = false;
};

constexpr int64_t kLayerDissolveSalt = 0x4C440000LL;
constexpr int64_t kMpm2DSalt         = 0x4D504D00LL;

float resolve_host_dt(const FILTER_PROC_VIDEO* video) noexcept {
    double fps = 60.0;
    if (video && video->scene && video->scene->rate > 0 && video->scene->scale > 0) {
        fps = static_cast<double>(video->scene->rate) / static_cast<double>(video->scene->scale);
    }
    return clamp_f(static_cast<float>(1.0 / (std::max)(fps, 1.0)), 0.001f, 0.5f);
}

void* create_userdata_kind(int64_t effect_id, VolGpuEngine::SimKind kind, int64_t sim_id) {
    try {
        auto* ud = new InstanceUserData();
        ud->effect_id = effect_id;
        ud->sim_id    = sim_id;
        ud->sim_kind  = kind;
        ud->has_sim   = false;
        return ud;
    } catch (...) {
        return nullptr;
    }
}

void* create_userdata_particles(int64_t effect_id) {
    const int64_t sim_id = (effect_id != 0) ? effect_id : 1;
    return create_userdata_kind(effect_id, VolGpuEngine::SimKind::Particles, sim_id);
}

void* create_userdata_layer_dissolve(int64_t effect_id) {
    const int64_t sim_id = (effect_id != 0) ? (effect_id ^ kLayerDissolveSalt) : 1001;
    return create_userdata_kind(effect_id, VolGpuEngine::SimKind::Particles, sim_id);
}

void* create_userdata_mpm_2d(int64_t effect_id) {
    const int64_t sim_id = (effect_id != 0) ? (effect_id ^ kMpm2DSalt) : 2001;
    return create_userdata_kind(effect_id, VolGpuEngine::SimKind::Mpm2D, sim_id);
}

void* create_userdata_vol(int64_t effect_id) {
    return create_userdata_kind(effect_id, VolGpuEngine::SimKind::None, 0);
}

void destroy_userdata(int64_t , void* userdata) {
    try {
        auto* ud = static_cast<InstanceUserData*>(userdata);
        if (ud && ud->has_sim && ud->sim_kind != VolGpuEngine::SimKind::None && g_gpu_engine) {
            g_gpu_engine->release_sim(ud->sim_id, ud->sim_kind);
        }
        delete ud;
    } catch (...) {
    }
}

FILTER_ITEM_SELECT::ITEM g_pt_emitter_opts[] = {
    { L"Point Burst",            0 },
    { L"3D Box Volume",          1 },
    { L"Fibonacci Sphere",       2 },
    { L"Torus Ring",             3 },
    { L"Layer RGB+Alpha Emit",   4 },
    { nullptr,                   0 }
};

FILTER_ITEM_SELECT::ITEM g_pt_attractor_opts[] = {
    { L"None (Curl + Gravity)", 0 },
    { L"Lorenz Attractor",      1 },
    { L"Aizawa Attractor",      2 },
    { L"Thomas Attractor",      3 },
    { L"Halvorsen Attractor",   4 },
    { nullptr,                  0 }
};

FILTER_ITEM_SELECT::ITEM g_pt_shape_opts[] = {
    { L"Soft HDR Glow Orb",   0 },
    { L"Cinema Bokeh Disc",   1 },
    { L"Velocity Streak",     2 },
    { L"Diamond Sparkle",     3 },
    { nullptr,                0 }
};

FILTER_ITEM_SELECT::ITEM g_pt_blend_opts[] = {
    { L"Additive HDR Glow (Fast)",   0 },
    { L"Alpha Blend (Radix Sort)",   1 },
    { nullptr,                       0 }
};

FILTER_ITEM_GROUP  g_pt_grp_canvas = { L"Canvas & Emitter", true };
FILTER_ITEM_TRACK  g_pt_w          = { L"Width",            1280.0, 64.0, 4096.0,    8.0   };
FILTER_ITEM_TRACK  g_pt_h          = { L"Height",            720.0, 64.0, 4096.0,    8.0   };
FILTER_ITEM_TRACK  g_pt_count      = { L"Particle Count",  65536.0, 256.0, 1000000.0, 256.0 };
FILTER_ITEM_SELECT g_pt_emitter    = { L"Emitter Shape",       2,   g_pt_emitter_opts };
FILTER_ITEM_TRACK  g_pt_radius     = { L"Emit Radius",       1.6,   0.05, 16.0,      0.05  };
FILTER_ITEM_TRACK  g_pt_speed      = { L"Init Speed",        0.65,  0.0,  20.0,      0.05  };
FILTER_ITEM_TRACK  g_pt_life       = { L"Lifetime (s)",      6.0,   0.3,  60.0,      0.1   };
FILTER_ITEM_TRACK  g_pt_seed       = { L"Seed",           1337.0,   1.0,  99999.0,   1.0   };

FILTER_ITEM_GROUP  g_pt_grp_phys   = { L"Curl Noise, Attractors & Collisions", true };
FILTER_ITEM_SELECT g_pt_attractor  = { L"Strange Attractor",   1,   g_pt_attractor_opts };
FILTER_ITEM_TRACK  g_pt_attr_f     = { L"Attractor Force",   1.2,   0.0,  10.0,      0.05  };
FILTER_ITEM_TRACK  g_pt_curl_str   = { L"Curl Turbulence",   1.8,   0.0,  20.0,      0.05  };
FILTER_ITEM_TRACK  g_pt_curl_freq  = { L"Curl Frequency",    0.75,  0.05, 8.0,       0.01  };
FILTER_ITEM_TRACK  g_pt_gravity    = { L"Gravity",           0.0, -25.0,  25.0,      0.1   };
FILTER_ITEM_TRACK  g_pt_vortex     = { L"Radial Vortex",     0.4, -20.0,  20.0,      0.1   };
FILTER_ITEM_TRACK  g_pt_drag       = { L"Air Drag",          0.35,  0.0,   5.0,      0.01  };
FILTER_ITEM_CHECK  g_pt_floor_on   = { L"Floor Bounce",      false };
FILTER_ITEM_TRACK  g_pt_floor_y    = { L"Floor Y",          -2.0, -10.0,  10.0,      0.05  };
FILTER_ITEM_TRACK  g_pt_restit     = { L"Restitution",       0.65,  0.0,   1.0,      0.01  };
FILTER_ITEM_CHECK  g_pt_obstacle   = { L"Layer Obstacle Bounce", false };
FILTER_ITEM_CHECK  g_pt_depth_col  = { L"3D/AI Depth Collision", true };

FILTER_ITEM_GROUP  g_pt_grp_vis    = { L"Sprite, HDR Glow & Orbit Camera", true };
FILTER_ITEM_SELECT g_pt_shape      = { L"Sprite Shape",        0,   g_pt_shape_opts };
FILTER_ITEM_SELECT g_pt_blend      = { L"Blend Mode",          0,   g_pt_blend_opts };
FILTER_ITEM_TRACK  g_pt_size       = { L"Particle Size",     0.045, 0.005, 0.6,      0.001 };
FILTER_ITEM_TRACK  g_pt_hdr        = { L"HDR Glow Boost",    2.4,   0.1,  16.0,      0.05  };
aul2box::RgbItem  g_pt_col_a      = { L"Start Color",       0x38CCFF };
aul2box::RgbItem  g_pt_col_b      = { L"End Color",         0xFF3A88 };
FILTER_ITEM_TRACK  g_pt_yaw        = { L"Camera Yaw",        0.0, -360.0, 360.0,     0.5   };
FILTER_ITEM_TRACK  g_pt_pitch      = { L"Camera Pitch",     12.0,  -85.0,  85.0,     0.5   };
FILTER_ITEM_TRACK  g_pt_orbit_spd  = { L"Orbit Speed (deg/s)", 18.0, -180.0, 180.0,  0.5   };
FILTER_ITEM_TRACK  g_pt_cam_dist   = { L"Camera Distance",   6.2,    1.0,  40.0,     0.1   };
FILTER_ITEM_TRACK  g_pt_fov        = { L"Camera FOV",       45.0,   15.0, 120.0,     0.5   };
FILTER_ITEM_GROUP  g_pt_grp_end    = { L"", true };

void* g_pt_items[] = {
    &g_pt_grp_canvas,
    &g_pt_w, &g_pt_h, &g_pt_count, &g_pt_emitter, &g_pt_radius, &g_pt_speed, &g_pt_life, &g_pt_seed,
    &g_pt_grp_phys,
    &g_pt_attractor, &g_pt_attr_f, &g_pt_curl_str, &g_pt_curl_freq, &g_pt_gravity, &g_pt_vortex,
    &g_pt_drag, &g_pt_floor_on, &g_pt_floor_y, &g_pt_restit, &g_pt_obstacle, &g_pt_depth_col,
    &g_pt_grp_vis,
    &g_pt_shape, &g_pt_blend, &g_pt_size, &g_pt_hdr, &g_pt_col_a, &g_pt_col_b,
    &g_pt_yaw, &g_pt_pitch, &g_pt_orbit_spd, &g_pt_cam_dist, &g_pt_fov,
    &g_pt_grp_end,
    nullptr
};

bool proc_video_particles(FILTER_PROC_VIDEO* video) {
    VOLFX_FILTER_TRY
    if (!g_cfg_enabled.load(std::memory_order_relaxed)) return false;
    if (!video || !video->get_image_texture2d || !g_gpu_engine) return false;

    int w = clamp_i(static_cast<int>(std::llround(safe_finite(g_pt_w.value, 1280.0))), 64, 4096);
    int h = clamp_i(static_cast<int>(std::llround(safe_finite(g_pt_h.value,  720.0))), 64, 4096);
    if (video->set_image_data && (!video->object || !video->object->is_filter_object())) {
        video->set_image_data(nullptr, w, h);
    }

    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return false;

    VolCommand cmd{};
    cmd.op = VolOp::Particles;
    ParticleParams& p = cmd.particles;

    int64_t eff_id = 1;
    if (g_host_version.load(std::memory_order_relaxed) >= kVerUserDataSafe && video->userdata) {
        auto* ud = static_cast<InstanceUserData*>(video->userdata);
        eff_id       = ud->effect_id;
        p.sim_id     = (eff_id != 0) ? eff_id : 1;
        ud->sim_id   = p.sim_id;
        ud->sim_kind = VolGpuEngine::SimKind::Particles;
        ud->has_sim  = true;
    } else {
        if (video->object) eff_id = video->object->effect_id;
        p.sim_id = (eff_id != 0) ? eff_id : 1;
    }
    p.particle_count      = static_cast<uint32_t>(clamp_i(static_cast<int>(std::llround(safe_finite(g_pt_count.value, 65536.0))), 64, static_cast<int>(active_max_particles())));
    p.emitter_shape       = clamp_i(g_pt_emitter.value, 0, 4);
    p.emit_radius         = safe_finite_f(g_pt_radius.value, 1.6f);
    p.init_speed          = safe_finite_f(g_pt_speed.value, 0.65f);
    p.life_sec            = safe_finite_f(g_pt_life.value, 6.0f);
    p.seed                = static_cast<uint32_t>((std::max)(1LL, std::llround(safe_finite(g_pt_seed.value, 1337.0))));
    p.attractor_type      = clamp_i(g_pt_attractor.value, 0, 4);
    p.attractor_force     = safe_finite_f(g_pt_attr_f.value, 1.2f);
    p.curl_strength       = safe_finite_f(g_pt_curl_str.value, 1.8f);
    p.curl_freq           = safe_finite_f(g_pt_curl_freq.value, 0.75f);
    p.gravity             = safe_finite_f(g_pt_gravity.value, 0.0f);
    p.vortex_strength     = safe_finite_f(g_pt_vortex.value, 0.4f);
    p.drag                = safe_finite_f(g_pt_drag.value, 0.35f);
    p.floor_enabled       = g_pt_floor_on.value;
    p.floor_y             = safe_finite_f(g_pt_floor_y.value, -2.0f);
    p.restitution         = safe_finite_f(g_pt_restit.value, 0.65f);
    p.use_obstacle        = g_pt_obstacle.value;
    p.use_depth_collision = g_pt_depth_col.value;
    p.shape_mode          = clamp_i(g_pt_shape.value, 0, 3);
    p.blend_mode          = clamp_i(g_pt_blend.value, 0, 1);
    p.particle_size       = safe_finite_f(g_pt_size.value, 0.045f);
    p.hdr_intensity       = safe_finite_f(g_pt_hdr.value, 2.4f);
    p.col_a[0]            = srgb_to_linear(static_cast<float>(g_pt_col_a.value.r) / 255.0f);
    p.col_a[1]            = srgb_to_linear(static_cast<float>(g_pt_col_a.value.g) / 255.0f);
    p.col_a[2]            = srgb_to_linear(static_cast<float>(g_pt_col_a.value.b) / 255.0f);
    p.col_b[0]            = srgb_to_linear(static_cast<float>(g_pt_col_b.value.r) / 255.0f);
    p.col_b[1]            = srgb_to_linear(static_cast<float>(g_pt_col_b.value.g) / 255.0f);
    p.col_b[2]            = srgb_to_linear(static_cast<float>(g_pt_col_b.value.b) / 255.0f);
    p.cam_yaw_deg         = safe_finite_f(g_pt_yaw.value, 0.0f);
    p.cam_pitch_deg       = safe_finite_f(g_pt_pitch.value, 12.0f);
    p.cam_orbit_speed     = safe_finite_f(g_pt_orbit_spd.value, 18.0f);
    p.cam_dist            = safe_finite_f(g_pt_cam_dist.value, 6.2f);
    p.cam_fov_deg         = safe_finite_f(g_pt_fov.value, 45.0f);

    p.dt = resolve_host_dt(video);
    p.dt_explicit = true;
    p.clear_bg = true;

    int frame = video->object ? video->object->frame : 0;
    double obj_time = video->object ? video->object->time : 0.0;
    aul2box_bus::RenderScope render_scope(video, g_host_version.load(std::memory_order_relaxed));
    return g_gpu_engine->execute_command(tex, frame, obj_time, cmd);
    VOLFX_FILTER_CATCH(false)
}

// Live Input-Layer RGB + Alpha Dissolve Filter (FLAG_FILTER preserves input texture!)
FILTER_ITEM_TRACK  g_ld_count     = { L"Particle Count", 131072.0, 256.0, 1000000.0, 256.0 };
FILTER_ITEM_TRACK  g_ld_curl      = { L"Curl Turbulence",   1.6,   0.0,    20.0,     0.05  };
FILTER_ITEM_TRACK  g_ld_curl_freq = { L"Curl Frequency",    0.9,   0.05,    8.0,     0.01  };
FILTER_ITEM_TRACK  g_ld_speed     = { L"Disperse Speed",    0.55,  0.0,    20.0,     0.05  };
FILTER_ITEM_TRACK  g_ld_gravity   = { L"Gravity",           0.25, -25.0,   25.0,     0.05  };
FILTER_ITEM_TRACK  g_ld_vortex    = { L"Vortex Swirl",      0.0,  -20.0,   20.0,     0.05  };
FILTER_ITEM_TRACK  g_ld_drag      = { L"Air Drag",          0.45,  0.0,     5.0,     0.01  };
FILTER_ITEM_TRACK  g_ld_life      = { L"Lifetime (s)",      8.0,   0.3,    60.0,     0.1   };
FILTER_ITEM_SELECT g_ld_shape     = { L"Sprite Shape",      1,     g_pt_shape_opts         };
FILTER_ITEM_SELECT g_ld_blend     = { L"Blend Mode",        1,     g_pt_blend_opts         };
FILTER_ITEM_TRACK  g_ld_size      = { L"Particle Size",     0.032, 0.005,   0.4,     0.001 };
FILTER_ITEM_TRACK  g_ld_hdr       = { L"HDR Boost",         1.25,  0.1,    16.0,     0.05  };
FILTER_ITEM_CHECK  g_ld_depth_col = { L"3D/AI Depth Collision", true                       };
FILTER_ITEM_CHECK  g_ld_clear_bg  = { L"Replace Source Layer",  true                       };
FILTER_ITEM_TRACK  g_ld_seed      = { L"Seed",           2026.0,   1.0,  99999.0,    1.0   };

void* g_ld_items[] = {
    &g_ld_count, &g_ld_curl, &g_ld_curl_freq, &g_ld_speed, &g_ld_gravity,
    &g_ld_vortex, &g_ld_drag, &g_ld_life, &g_ld_shape, &g_ld_blend,
    &g_ld_size, &g_ld_hdr, &g_ld_depth_col, &g_ld_clear_bg, &g_ld_seed, nullptr
};

bool proc_video_layer_dissolve(FILTER_PROC_VIDEO* video) {
    VOLFX_FILTER_TRY
    if (!g_cfg_enabled.load(std::memory_order_relaxed)) return true;
    if (!video || !video->get_image_texture2d || !g_gpu_engine) return true;
    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return true;

    VolCommand cmd{};
    cmd.op = VolOp::Particles;
    ParticleParams& p = cmd.particles;

    int64_t eff_id = 1001;
    if (g_host_version.load(std::memory_order_relaxed) >= kVerUserDataSafe && video->userdata) {
        auto* ud = static_cast<InstanceUserData*>(video->userdata);
        eff_id       = ud->effect_id;
        p.sim_id     = (eff_id != 0) ? (eff_id ^ kLayerDissolveSalt) : 1001;
        ud->sim_id   = p.sim_id;
        ud->sim_kind = VolGpuEngine::SimKind::Particles;
        ud->has_sim  = true;
    } else {
        if (video->object) eff_id = video->object->effect_id;
        p.sim_id = (eff_id != 0) ? (eff_id ^ kLayerDissolveSalt) : 1001;
    }
    p.particle_count      = static_cast<uint32_t>(clamp_i(static_cast<int>(std::llround(safe_finite(g_ld_count.value, 131072.0))), 64, static_cast<int>(active_max_particles())));
    p.emitter_shape       = 4; // Live Layer RGB+Alpha Emission!
    p.attractor_type      = 0;
    p.curl_strength       = safe_finite_f(g_ld_curl.value, 1.6f);
    p.curl_freq           = safe_finite_f(g_ld_curl_freq.value, 0.9f);
    p.init_speed          = safe_finite_f(g_ld_speed.value, 0.55f);
    p.gravity             = safe_finite_f(g_ld_gravity.value, 0.25f);
    p.vortex_strength     = safe_finite_f(g_ld_vortex.value, 0.0f);
    p.drag                = safe_finite_f(g_ld_drag.value, 0.45f);
    p.life_sec            = safe_finite_f(g_ld_life.value, 8.0f);
    p.stagger_age         = 0.12f;
    p.shape_mode          = clamp_i(g_ld_shape.value, 0, 3);
    p.blend_mode          = clamp_i(g_ld_blend.value, 0, 1);
    p.particle_size       = safe_finite_f(g_ld_size.value, 0.032f);
    p.hdr_intensity       = safe_finite_f(g_ld_hdr.value, 1.25f);
    p.use_depth_collision = g_ld_depth_col.value;
    p.clear_bg            = g_ld_clear_bg.value;
    p.seed                = static_cast<uint32_t>((std::max)(1LL, std::llround(safe_finite(g_ld_seed.value, 2026.0))));
    p.cam_yaw_deg         = 0.0f;
    p.cam_pitch_deg       = 0.0f;
    p.cam_orbit_speed     = 0.0f;
    p.cam_dist            = 5.0f;
    p.cam_fov_deg         = 45.0f;

    p.dt = resolve_host_dt(video);
    p.dt_explicit = true;

    int frame = video->object ? video->object->frame : 0;
    double obj_time = video->object ? video->object->time : 0.0;
    aul2box_bus::RenderScope render_scope(video, g_host_version.load(std::memory_order_relaxed));
    g_gpu_engine->execute_command(tex, frame, obj_time, cmd);
    return true;
    VOLFX_FILTER_CATCH(true)
}

FILTER_ITEM_SELECT::ITEM g_vol_tonemap_opts[] = {
    { L"Linear HDR (Off)",    0 },
    { L"AgX Default",         1 },
    { L"AgX Punchy",          2 },
    { L"Khronos PBR Neutral", 3 },
    { nullptr,                0 }
};

FILTER_ITEM_TRACK  g_cl_w          = { L"Width",            1280.0,   64.0, 4096.0,  8.0  };
FILTER_ITEM_TRACK  g_cl_h          = { L"Height",            720.0,   64.0, 4096.0,  8.0  };
FILTER_ITEM_TRACK  g_cl_coverage   = { L"Coverage",           0.55,    0.0,    1.0,  0.01 };
FILTER_ITEM_TRACK  g_cl_density    = { L"Density",            1.35,    0.0,    5.0,  0.05 };
FILTER_ITEM_TRACK  g_cl_alt_bot    = { L"Cloud Altitude",   450.0,   120.0, 4000.0, 10.0  };
FILTER_ITEM_TRACK  g_cl_alt_thick  = { L"Cloud Thickness",  900.0,   150.0, 4000.0, 10.0  };
FILTER_ITEM_TRACK  g_cl_sun_azim   = { L"Sun Azimuth",       35.0,  -180.0,  180.0,  0.5  };
FILTER_ITEM_TRACK  g_cl_sun_elev   = { L"Sun Elevation",     26.0,    -5.0,   88.0,  0.5  };
FILTER_ITEM_TRACK  g_cl_sun_int    = { L"Sun Intensity",      3.4,     0.0,   16.0,  0.05 };
aul2box::RgbItem  g_cl_sun_col    = { L"Sun Color",         0xFFE6BD };
FILTER_ITEM_TRACK  g_cl_silver     = { L"Silver Lining",      0.75,    0.0,    2.0,  0.02 };
aul2box::RgbItem  g_cl_sky_col    = { L"Sky Color",         0x2258C8 };
FILTER_ITEM_TRACK  g_cl_wind       = { L"Wind Speed",         1.0,   -10.0,   10.0,  0.05 };
FILTER_ITEM_TRACK  g_cl_steps      = { L"March Steps",       48.0,    16.0,   96.0,  1.0  };
FILTER_ITEM_SELECT g_cl_tonemap    = { L"Tonemap",            0,      g_vol_tonemap_opts };
FILTER_ITEM_TRACK  g_cl_ev         = { L"Exposure (EV)",      0.0,    -6.0,    6.0,  0.05 };
FILTER_ITEM_CHECK  g_cl_comp_src   = { L"Composite Over Src", false };

FILTER_ITEM_SELECT::ITEM g_volume_inputs[] = {
    { L"Procedural", 0 }, { L"Source Alpha", 1 }, { L"Source Luminance", 2 },
    { L"Source RGB and Alpha", 3 }, { nullptr, 0 }
};
FILTER_ITEM_SELECT g_cl_source = { L"Volume Driver", 0, g_volume_inputs };
FILTER_ITEM_CHECK g_cl_depth = { L"Use SmartFX/Mesh3D Depth", true };
FILTER_ITEM_SELECT g_fs_source = { L"Volume Driver", 0, g_volume_inputs };

void* g_cl_items[] = {
    &g_cl_w, &g_cl_h, &g_cl_coverage, &g_cl_density, &g_cl_alt_bot, &g_cl_alt_thick,
    &g_cl_sun_azim, &g_cl_sun_elev, &g_cl_sun_int, &g_cl_sun_col, &g_cl_silver,
    &g_cl_sky_col, &g_cl_wind, &g_cl_steps, &g_cl_tonemap, &g_cl_ev, &g_cl_comp_src, &g_cl_source, &g_cl_depth,
    nullptr
};

bool proc_video_clouds(FILTER_PROC_VIDEO* video) {
    VOLFX_FILTER_TRY
    if (!g_cfg_enabled.load(std::memory_order_relaxed)) return false;
    if (!video || !video->get_image_texture2d || !g_gpu_engine) return false;

    int w = clamp_i(static_cast<int>(std::llround(safe_finite(g_cl_w.value, 1280.0))), 64, 4096);
    int h = clamp_i(static_cast<int>(std::llround(safe_finite(g_cl_h.value,  720.0))), 64, 4096);
    if (!video->object || !video->object->is_filter_object()) {
        if (g_cl_source.value || g_cl_comp_src.value) {
            if (!video->copy_image_resource || !video->copy_image_resource(L"object", L"framebuffer")) return false;
        } else if (video->set_image_data) {
            video->set_image_data(nullptr, w, h);
        }
    }

    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return false;

    VolCommand cmd{};
    cmd.op = VolOp::VolClouds;
    VolCloudsParams& c = cmd.clouds;
    c.coverage        = safe_finite_f(g_cl_coverage.value, 0.55f);
    c.density         = safe_finite_f(g_cl_density.value, 1.35f);
    c.cloud_bottom    = safe_finite_f(g_cl_alt_bot.value, 450.0f);
    c.cloud_top       = c.cloud_bottom + clamp_f(safe_finite_f(g_cl_alt_thick.value, 900.0f), 150.0f, 6000.0f);
    c.sun_azimuth_deg = safe_finite_f(g_cl_sun_azim.value, 35.0f);
    c.sun_elev_deg    = safe_finite_f(g_cl_sun_elev.value, 26.0f);
    c.sun_intensity   = safe_finite_f(g_cl_sun_int.value, 3.4f);
    c.sun_rgb[0]      = srgb_to_linear(static_cast<float>(g_cl_sun_col.value.r) / 255.0f);
    c.sun_rgb[1]      = srgb_to_linear(static_cast<float>(g_cl_sun_col.value.g) / 255.0f);
    c.sun_rgb[2]      = srgb_to_linear(static_cast<float>(g_cl_sun_col.value.b) / 255.0f);
    c.silver_lining   = safe_finite_f(g_cl_silver.value, 0.75f);
    c.sky_rgb[0]      = srgb_to_linear(static_cast<float>(g_cl_sky_col.value.r) / 255.0f);
    c.sky_rgb[1]      = srgb_to_linear(static_cast<float>(g_cl_sky_col.value.g) / 255.0f);
    c.sky_rgb[2]      = srgb_to_linear(static_cast<float>(g_cl_sky_col.value.b) / 255.0f);
    c.wind_speed      = safe_finite_f(g_cl_wind.value, 1.0f);
    c.march_steps     = clamp_i(static_cast<int>(std::llround(safe_finite(g_cl_steps.value, 48.0))), 16, 96);
    c.tonemap_mode    = clamp_i(g_cl_tonemap.value, 0, 3);
    c.exposure_ev     = safe_finite_f(g_cl_ev.value, 0.0f);
    c.source_mode = clamp_i(g_cl_source.value,0,3);
    c.use_ext_depth = g_cl_depth.value;
    c.composite_src   = g_cl_comp_src.value;

    int frame = video->object ? video->object->frame : 0;
    double obj_time = video->object ? video->object->time : 0.0;
    aul2box_bus::RenderScope render_scope(video, g_host_version.load(std::memory_order_relaxed));
    return g_gpu_engine->execute_command(tex, frame, obj_time, cmd);
    VOLFX_FILTER_CATCH(false)
}

FILTER_ITEM_SELECT::ITEM g_fs_mode_opts[] = {
    { L"Volumetric Fire (Blackbody)",   0 },
    { L"Explosion Plume (Fireball)",    1 },
    { L"Thick Rising Smoke",            2 },
    { L"Depth Fog & Spot God Rays",     3 },
    { nullptr,                          0 }
};

FILTER_ITEM_SELECT g_fs_mode       = { L"Volumetric Mode",     0,     g_fs_mode_opts };
FILTER_ITEM_TRACK  g_fs_temp       = { L"Temperature (K)",  3600.0, 1200.0, 5500.0, 25.0 };
FILTER_ITEM_TRACK  g_fs_curl       = { L"Curl Turbulence",    1.25,    0.0,    5.0,  0.05 };
FILTER_ITEM_TRACK  g_fs_density    = { L"Density",            1.65,    0.0,    6.0,  0.05 };
FILTER_ITEM_TRACK  g_fs_emit       = { L"Emission HDR Boost", 3.2,     0.0,   16.0,  0.05 };
FILTER_ITEM_TRACK  g_fs_rise       = { L"Rise Speed",         1.35,   -5.0,   10.0,  0.05 };
FILTER_ITEM_TRACK  g_fs_scale      = { L"Plume Scale",        1.0,     0.25,   3.0,  0.02 };
FILTER_ITEM_TRACK  g_fs_extinct    = { L"Smoke Extinction",   1.35,    0.0,    6.0,  0.05 };
FILTER_ITEM_TRACK  g_fs_light_x    = { L"Light X (Fog/Rays)", 0.0,    -2.0,    2.0,  0.02 };
FILTER_ITEM_TRACK  g_fs_light_y    = { L"Light Y (Fog/Rays)", 0.65,   -2.0,    2.0,  0.02 };
FILTER_ITEM_TRACK  g_fs_godrays    = { L"God-Ray Intensity",  1.6,     0.0,    8.0,  0.05 };
aul2box::RgbItem  g_fs_light_col  = { L"Fog / Ray Color",   0xFFE0A8 };
FILTER_ITEM_TRACK  g_fs_steps      = { L"March Steps",       40.0,    16.0,   64.0,  1.0  };
FILTER_ITEM_SELECT g_fs_tonemap    = { L"Tonemap",            0,      g_vol_tonemap_opts };
FILTER_ITEM_CHECK  g_fs_comp_src   = { L"Composite Over Source", true };
FILTER_ITEM_CHECK  g_fs_ext_depth  = { L"Use SmartFX/Mesh3D Depth", true };

void* g_fs_items[] = {
    &g_fs_mode, &g_fs_temp, &g_fs_curl, &g_fs_density, &g_fs_emit,
    &g_fs_rise, &g_fs_scale, &g_fs_extinct, &g_fs_light_x, &g_fs_light_y,
    &g_fs_godrays, &g_fs_light_col, &g_fs_steps, &g_fs_tonemap,
    &g_fs_comp_src, &g_fs_ext_depth, &g_fs_source,
    nullptr
};

bool proc_video_fire_smoke(FILTER_PROC_VIDEO* video) {
    VOLFX_FILTER_TRY
    if (!g_cfg_enabled.load(std::memory_order_relaxed)) return true;
    if (!video || !video->get_image_texture2d || !g_gpu_engine) return true;
    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return true;

    VolCommand cmd{};
    int mode = clamp_i(g_fs_mode.value, 0, 3);
    if (mode == 3) {
        cmd.op = VolOp::VolFogRays;
        VolFogRaysParams& f = cmd.fog_rays;
        f.source_mode = clamp_i(g_fs_source.value,0,3);
        f.fog_density      = safe_finite_f(g_fs_density.value, 0.35f) * 0.25f;
        f.height_falloff   = 0.65f;
        f.godray_intensity = safe_finite_f(g_fs_godrays.value, 1.6f);
        f.cone_angle_deg   = 38.0f;
        f.light_x          = safe_finite_f(g_fs_light_x.value, 0.0f);
        f.light_y          = safe_finite_f(g_fs_light_y.value, 0.65f);
        f.light_z          = 4.5f;
        f.light_rgb[0]     = srgb_to_linear(static_cast<float>(g_fs_light_col.value.r) / 255.0f);
        f.light_rgb[1]     = srgb_to_linear(static_cast<float>(g_fs_light_col.value.g) / 255.0f);
        f.light_rgb[2]     = srgb_to_linear(static_cast<float>(g_fs_light_col.value.b) / 255.0f);
        f.turbulence       = clamp_f(safe_finite_f(g_fs_curl.value, 1.0f) * 0.4f, 0.0f, 1.5f);
        f.anisotropy_g     = 0.72f;
        f.march_steps      = clamp_i(static_cast<int>(std::llround(safe_finite(g_fs_steps.value, 32.0))), 16, 64);
        f.tonemap_mode     = clamp_i(g_fs_tonemap.value, 0, 3);
        f.composite_src    = g_fs_comp_src.value;
        f.use_ext_depth    = g_fs_ext_depth.value;
    } else {
        cmd.op = VolOp::VolFireSmoke;
        VolFireSmokeParams& f = cmd.fire_smoke;
        f.source_mode = clamp_i(g_fs_source.value,0,3);
        f.use_ext_depth = g_fs_ext_depth.value;
        f.sub_mode       = mode;
        f.temp_kelvin    = safe_finite_f(g_fs_temp.value, 3600.0f);
        f.curl_turb      = safe_finite_f(g_fs_curl.value, 1.25f);
        f.density        = safe_finite_f(g_fs_density.value, 1.65f);
        f.emission_boost = safe_finite_f(g_fs_emit.value, 3.2f);
        f.rise_speed     = safe_finite_f(g_fs_rise.value, 1.35f);
        f.plume_scale    = safe_finite_f(g_fs_scale.value, 1.0f);
        f.smoke_extinct  = safe_finite_f(g_fs_extinct.value, 1.35f);
        f.march_steps    = clamp_i(static_cast<int>(std::llround(safe_finite(g_fs_steps.value, 40.0))), 16, 64);
        f.tonemap_mode   = clamp_i(g_fs_tonemap.value, 0, 3);
        f.composite_src  = g_fs_comp_src.value;
    }

    int frame = video->object ? video->object->frame : 0;
    double obj_time = video->object ? video->object->time : 0.0;
    aul2box_bus::RenderScope render_scope(video, g_host_version.load(std::memory_order_relaxed));
    g_gpu_engine->execute_command(tex, frame, obj_time, cmd);
    return true;
    VOLFX_FILTER_CATCH(true)
}

// Native GPU 2D MLS-MPM Pixel-Melting Filter (FLAG_FILTER, Dynamic 256^2 Grid!)
FILTER_ITEM_SELECT::ITEM g_mpm_mat_opts[] = {
    { L"Liquid / Ink",    0 },
    { L"Elastic Jelly",   1 },
    { L"Snow / Clay",     2 },
    { L"Granular Sand",   3 },
    { nullptr,            0 }
};

FILTER_ITEM_SELECT::ITEM g_mpm_emit_opts[] = {
    { L"Live Image RGB Melt", 3 },
    { L"Block Drop",          0 },
    { L"Twin Collide",        1 },
    { L"Fountain Jet",        2 },
    { nullptr,                0 }
};

FILTER_ITEM_SELECT::ITEM g_mpm_grid_opts[] = {
    { L"256x256 (Ultra Crisp)", 256 },
    { L"128x128 (Fast)",        128 },
    { nullptr,                    0 }
};

FILTER_ITEM_TRACK  g_mpm_count    = { L"Particle Count", 49152.0, 512.0, 131072.0, 512.0 };
FILTER_ITEM_SELECT g_mpm_mat      = { L"Material",          0,    g_mpm_mat_opts         };
FILTER_ITEM_SELECT g_mpm_emit     = { L"Emitter Source",    3,    g_mpm_emit_opts        };
FILTER_ITEM_SELECT g_mpm_grid     = { L"Grid Resolution", 256,    g_mpm_grid_opts        };
FILTER_ITEM_TRACK  g_mpm_gx       = { L"Gravity X",         0.0, -20.0,  20.0,     0.1   };
FILTER_ITEM_TRACK  g_mpm_gy       = { L"Gravity Y",         2.2, -20.0,  20.0,     0.1   };
FILTER_ITEM_TRACK  g_mpm_stiff    = { L"Stiffness",         1.0,   0.1,   4.0,     0.05  };
FILTER_ITEM_TRACK  g_mpm_visc     = { L"Viscosity",         0.15,  0.0,   2.0,     0.02  };
FILTER_ITEM_TRACK  g_mpm_vortex   = { L"Swirl Vortex",      0.0, -12.0,  12.0,     0.1   };
FILTER_ITEM_TRACK  g_mpm_radius   = { L"Splat Radius",      1.1,   0.35,  3.0,     0.05  };
FILTER_ITEM_TRACK  g_mpm_hdr      = { L"HDR Intensity",     1.2,   0.1,   8.0,     0.05  };
FILTER_ITEM_CHECK  g_mpm_obstacle = { L"Layer Obstacle Mask", false                      };
FILTER_ITEM_CHECK  g_mpm_comp     = { L"Composite Over Src",  false                      };
FILTER_ITEM_SELECT g_mpm_tonemap  = { L"Tonemap",           0,    g_vol_tonemap_opts     };

FILTER_ITEM_TRACK g_mpm_follow = { L"Live Layer Follow (%)", 0.0, 0.0, 100.0, 1.0 };

void* g_mpm_items[] = {
    &g_mpm_count, &g_mpm_mat, &g_mpm_emit, &g_mpm_grid, &g_mpm_gx, &g_mpm_gy,
    &g_mpm_stiff, &g_mpm_visc, &g_mpm_vortex, &g_mpm_radius, &g_mpm_hdr,
    &g_mpm_obstacle, &g_mpm_comp, &g_mpm_tonemap, &g_mpm_follow, nullptr
};

bool proc_video_mpm_2d(FILTER_PROC_VIDEO* video) {
    VOLFX_FILTER_TRY
    if (!g_cfg_enabled.load(std::memory_order_relaxed)) return true;
    if (!video || !video->get_image_texture2d || !g_gpu_engine) return true;
    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return true;

    VolCommand cmd{};
    cmd.op = VolOp::MlsMpm2D;
    Mpm2DParams& m = cmd.mpm_2d;

    int64_t eff_id = 2001;
    if (g_host_version.load(std::memory_order_relaxed) >= kVerUserDataSafe && video->userdata) {
        auto* ud = static_cast<InstanceUserData*>(video->userdata);
        eff_id       = ud->effect_id;
        m.sim_id     = (eff_id != 0) ? (eff_id ^ kMpm2DSalt) : 2001;
        ud->sim_id   = m.sim_id;
        ud->sim_kind = VolGpuEngine::SimKind::Mpm2D;
        ud->has_sim  = true;
    } else {
        if (video->object) eff_id = video->object->effect_id;
        m.sim_id = (eff_id != 0) ? (eff_id ^ kMpm2DSalt) : 2001;
    }
    m.particle_count  = static_cast<uint32_t>(clamp_i(static_cast<int>(std::llround(safe_finite(g_mpm_count.value, 49152.0))), static_cast<int>(VolGpuEngine::kMinMpmParticles), static_cast<int>(VolGpuEngine::kMaxMpmParticles)));
    m.material_id     = clamp_i(g_mpm_mat.value, 0, 3);
    m.emitter_shape   = clamp_i(g_mpm_emit.value, 0, 3);
    m.grid_res        = (g_mpm_grid.value <= 160 && g_mpm_grid.value > 0) ? 128u : 256u;
    m.gravity_x       = safe_finite_f(g_mpm_gx.value, 0.0f);
    m.gravity_y       = safe_finite_f(g_mpm_gy.value, 2.2f);
    m.stiffness       = safe_finite_f(g_mpm_stiff.value, 1.0f);
    m.viscosity       = safe_finite_f(g_mpm_visc.value, 0.15f);
    m.vortex_strength = safe_finite_f(g_mpm_vortex.value, 0.0f);
    m.particle_radius = safe_finite_f(g_mpm_radius.value, 1.1f);
    m.hdr_intensity   = safe_finite_f(g_mpm_hdr.value, 1.2f);
    m.source_follow = clamp_f(safe_finite_f(g_mpm_follow.value,0.f)*0.01f,0.f,1.f);
    m.use_obstacle    = g_mpm_obstacle.value;
    m.composite_src   = g_mpm_comp.value;
    m.tonemap_mode    = clamp_i(g_mpm_tonemap.value, 0, 3);

    m.dt = resolve_host_dt(video);
    m.dt_explicit = true;

    int frame = video->object ? video->object->frame : 0;
    double obj_time = video->object ? video->object->time : 0.0;
    aul2box_bus::RenderScope render_scope(video, g_host_version.load(std::memory_order_relaxed));
    g_gpu_engine->execute_command(tex, frame, obj_time, cmd);
    return true;
    VOLFX_FILTER_CATCH(true)
}

FILTER_ITEM_TRACK  g_disp_token     = { L"token",     0.0, 0.0, 2147483647.0, 1.0 };
FILTER_ITEM_STRING g_disp_token_str = { L"token_str", L"" };
void* g_disp_items[] = { &g_disp_token, &g_disp_token_str, nullptr };

int32_t parse_dispatch_token() noexcept {
    if (g_disp_token_str.value && g_disp_token_str.value[0] != L'\0') {
        uint32_t token = 0;
        int64_t owner = 0;
        if (aul2box::read_final_owner(g_disp_token_str.value, token, owner)) {
            return static_cast<int32_t>(token);
        }
        wchar_t* endp = nullptr;
        long long parsed = std::wcstoll(g_disp_token_str.value, &endp, 0);
        if (endp != g_disp_token_str.value && !*endp && parsed > 0 && parsed <= 0x7FFFFFFFLL) {
            return static_cast<int32_t>(parsed);
        }
        return 0;
    }
    double v = safe_finite(g_disp_token.value, 0.0);
    if (v >= 1.0 && v <= 2147483647.0) {
        return static_cast<int32_t>(std::llround(v));
    }
    return 0;
}

// The file cache supplies raw video, not a history of upstream filter output.
static bool direct_video_input(FILTER_PROC_VIDEO* video) {
    auto* edit = video->edit;
    auto* obj = video->object;
    if (!edit || !obj || !obj->handle || !edit->get_effect_list ||
        !edit->get_effect_name || !edit->get_effect_enable) return false;
    EFFECT_HANDLE effects[256]{};
    const int n = edit->get_effect_list(obj->handle, effects, 256);
    bool found_video = false;
    for (int i = 0; i < n && i < 256; ++i) {
        const auto e = effects[i];
        if (!e || !edit->get_effect_enable(e)) continue;
        auto* name = edit->get_effect_name(e);
        if (!name) return false;
        if (e == obj->effect_handle || !wcscmp(name,L"粒子本体@Aul2Box_Particle"))
            return found_video;
        if (!wcscmp(name,L"動画ファイル")) found_video = true;
        else if (wcscmp(name,L"音声ファイル") && wcscmp(name,L"標準再生") &&
                 wcscmp(name,L"標準描画") && wcscmp(name,L"拡張描画")) return false;
    }
    return false;
}

static void read_video_history(FILTER_PROC_VIDEO* video, ID3D11Texture2D* current, FieldHistory& history) {
    if (history.file.empty() || !g_cache || g_host_version.load() < kVerCameraSync ||
        !g_cache->get_video_file_info || !g_cache->get_video_file_cache_by_time ||
        !video->set_image_resource_data || !video->get_image_resource_texture2d ||
        (!history.raw && !direct_video_input(video))) return;
    VIDEO_INFO info{};
    const auto* file = history.file.c_str();
    if (!g_cache->get_video_file_info(file,&info,sizeof(info)) || !(info.total_time > 0) ||
        history.track >= info.track_num) return;
    D3D11_TEXTURE2D_DESC desc{};
    current->GetDesc(&desc);
    if (info.width != int(desc.Width) || info.height != int(desc.Height)) return;
    Microsoft::WRL::ComPtr<ID3D11Device> device;
    current->GetDevice(&device);
    const uint64_t frame_bytes = uint64_t(desc.Width) * desc.Height * 8;
    uint64_t available = 96ull << 20;
    for (size_t i = 0; i < history.samples.size() && i < 11; ++i) {
        auto& row = history.samples[i];
        if (row.playback < 0) continue;
        const double time = history.loop ? std::fmod(row.playback,info.total_time) :
            (std::min)(row.playback,std::nextafter(info.total_time,0.0));
        for (size_t j = 0; j < i; ++j) {
            if (history.samples[j].playback == row.playback) {
                row.source = history.samples[j].source;
                break;
            }
        }
        if (row.source || frame_bytes > available) continue;
        auto image = g_cache->get_video_file_cache_by_time(file,history.track,time);
        if (!image || image.width != info.width || image.height != info.height) continue;
        const auto name = L"resource:aul2_particle_history_" + std::to_wstring(i);
        if (!video->set_image_resource_data(name.c_str(),image.buffer,image.width,image.height,
                                            image.pitch,image.format)) continue;
        available -= frame_bytes;
        auto* texture = video->get_image_resource_texture2d(name.c_str());
        if (!texture || texture == current) continue;
        D3D11_TEXTURE2D_DESC td{};
        texture->GetDesc(&td);
        if (td.Width != desc.Width || td.Height != desc.Height) continue;
        aul2box::HostTextureViews views(device.Get(),texture,td,desc.Format,aul2box::TexturePass::ReadOnly);
        row.source = std::move(views.input);
    }
}

bool proc_video_dispatch(FILTER_PROC_VIDEO* video) {
    VOLFX_FILTER_TRY
    int32_t tok = parse_dispatch_token();
    if (tok <= 0) return true;
    aul2_dispatch::Receipt receipt(tok);

    if (!video || !video->get_image_texture2d || !g_cmd_queue || !g_gpu_engine) {
        receipt.status = aul2_dispatch::unavailable;
        return true;
    }

    VolCommand cmd{};
    if (!g_cmd_queue->consume(tok, cmd)) {
        // Expired (queue overflow >512) or invalid token: never pretend GPU
        // succeeded and never consume another slot's command.
        receipt.status = aul2_dispatch::unavailable;
        return true;
    }

    if (!g_cfg_enabled.load(std::memory_order_relaxed)) {
        receipt.status = aul2_dispatch::unavailable;
        return true;
    }

    int req_w = 0, req_h = 0;
    if (cmd.op == VolOp::Particles && cmd.particles.field.count == 0) { req_w = cmd.particles.width; req_h = cmd.particles.height; }
    else if (cmd.op == VolOp::VolClouds)   { req_w = cmd.clouds.width;     req_h = cmd.clouds.height; }
    else if (cmd.op == VolOp::VolFireSmoke){ req_w = cmd.fire_smoke.width; req_h = cmd.fire_smoke.height; }
    else if (cmd.op == VolOp::VolFogRays)  { req_w = cmd.fog_rays.width;   req_h = cmd.fog_rays.height; }
    else if (cmd.op == VolOp::MlsMpm2D)    { req_w = cmd.mpm_2d.width;     req_h = cmd.mpm_2d.height; }

    if (req_w >= 64 && req_h >= 64 && video->set_image_data &&
        (!video->object || !video->object->is_filter_object())) {
        int cur_w = video->object ? video->object->width  : 0;
        int cur_h = video->object ? video->object->height : 0;
        if (cur_w != req_w || cur_h != req_h) {
            video->set_image_data(nullptr, req_w, req_h);
        }
    }

    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return true;

    int frame = video->object ? video->object->frame : 0;
    double obj_time = video->object ? video->object->time : 0.0;
    if (cmd.op == VolOp::Particles && cmd.particles.field.count == 0 && !cmd.particles.dt_explicit) {
        cmd.particles.dt = resolve_host_dt(video);
    } else if (cmd.op == VolOp::MlsMpm2D && !cmd.mpm_2d.dt_explicit) {
        cmd.mpm_2d.dt = resolve_host_dt(video);
    }
    if (cmd.op == VolOp::Particles && cmd.particles.history)
        read_video_history(video,tex,*cmd.particles.history);
    receipt.status = aul2_dispatch::failed;
    aul2box_bus::RenderScope render_scope(video, g_host_version.load(std::memory_order_relaxed));
    bool drawn=false,executed=false;
    auto execute=[&](const Aul2ParticleStage* stage) {
        executed=true;
        receipt.complete(g_gpu_engine->execute_command(tex,frame,obj_time,cmd,video,stage,&drawn));
    };
    const auto& p=cmd.particles;
    if (cmd.op==VolOp::Particles && p.field.count && p.field.depth_mode==2 &&
        p.clear_bg && video->set_image_data && aul2box_bus::current_render.valid) {
        const auto prepare=aul2box_bus::resolve_symbol<Aul2DrawParticleSceneFn>(
            aul2box_bus::kModMesh3D,"Mesh3D_DrawParticleScene");
        const Aul2ParticlePrepare request{sizeof(Aul2ParticlePrepare),&execute,
            [](void* state,const Aul2ParticleStage* stage) {
                (*static_cast<decltype(execute)*>(state))(stage);
            }};
        if (prepare) prepare(video,tex,&request);
    }
    if (!executed) execute(nullptr);
    if (drawn && video->set_image_data) {
        const PIXEL_RGBA clear{};
        video->set_image_data(&clear,1,1);
    }
    return !drawn;
    VOLFX_FILTER_CATCH(true)
}

}

FILTER_PLUGIN_TABLE g_filter_particles = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_INPUT,
    L"ParticleFX GPU 1M Particles",
    L"GfxCore",
    L"ParticleFX Real-Time GPU 1M-Particle Engine (OpenSimplex2S Curl + Attractors + 4-Pass Radix Sort + Depth Collision) v1.0.0",
    g_pt_items,
    &proc_video_particles,
    nullptr,
    &create_userdata_particles,
    &destroy_userdata
};

FILTER_PLUGIN_TABLE g_filter_layer_dissolve = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER,
    L"ParticleFX GPU Layer Dissolve",
    L"GfxCore",
    L"ParticleFX Live Input-Layer RGB+Alpha 1M GPU Particle Dissolve w/ 3D Depth Collision & Radix Sort v1.0.0",
    g_ld_items,
    &proc_video_layer_dissolve,
    nullptr,
    &create_userdata_layer_dissolve,
    &destroy_userdata
};

FILTER_PLUGIN_TABLE g_filter_clouds = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_INPUT,
    L"ParticleFX 3D Volumetric Clouds",
    L"GfxCore",
    L"ParticleFX Half-Res Bilateral-Upsampled Nubis 3D Volumetric Clouds + Dual-Lobe HG Silver Lining + AgX HDR v1.0.0",
    g_cl_items,
    &proc_video_clouds,
    nullptr,
    &create_userdata_vol,
    &destroy_userdata
};

FILTER_PLUGIN_TABLE g_filter_fire_smoke = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER,
    L"ParticleFX 3D Volumetric Fire & Smoke",
    L"GfxCore",
    L"ParticleFX 3D Volumetric Raymarched Fire, Explosion Plume, Rising Smoke & Depth-Aware God-Ray Fog v1.0.0",
    g_fs_items,
    &proc_video_fire_smoke,
    nullptr,
    &create_userdata_vol,
    &destroy_userdata
};

FILTER_PLUGIN_TABLE g_filter_mpm_2d = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER,
    L"ParticleFX GPU 2D MLS-MPM",
    L"GfxCore",
    L"ParticleFX GPU 256x256 2D MLS-MPM Live Image Pixel-Melting Continuum Physics (Liquid/Jelly/Snow/Sand) v1.0.0",
    g_mpm_items,
    &proc_video_mpm_2d,
    nullptr,
    &create_userdata_mpm_2d,
    &destroy_userdata
};

FILTER_PLUGIN_TABLE g_filter_dispatch = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER,
    L"ParticleFX::Dispatch",
    L"GfxCore",
    L"ParticleFX Zero-Copy HDR GPU Script Dispatch Bridge v1.0.0",
    g_disp_items,
    &proc_video_dispatch,
    nullptr,
    nullptr,
    nullptr
};

}
