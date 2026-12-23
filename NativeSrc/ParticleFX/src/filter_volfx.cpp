#include "common_volfx.hpp"
#include "command_queue.hpp"
#include "gpu_engine.hpp"

// Native Zero-Copy HDR .auf2 Filters hosted inside ParticleFX.aux2:
//  1. "ParticleFX GPU 1M Particles"     (FLAG_VIDEO | FLAG_INPUT  | FLAG_USERDATA)
//  2. "ParticleFX 3D Volumetric Clouds" (FLAG_VIDEO | FLAG_INPUT  | FLAG_USERDATA)
//  3. "ParticleFX 3D Volumetric Fire & Smoke" (FLAG_VIDEO | FLAG_FILTER | FLAG_USERDATA)
//  4. "ParticleFX::Dispatch"            (Hidden Zero-Copy Script Bridge, FLAG_HIDEMENU gated >= 2011000)

namespace volfx {

extern CommandQueue* g_cmd_queue;
extern VolGpuEngine* g_gpu_engine;

namespace {

struct InstanceUserData {
    int64_t effect_id = 0;
    bool    is_particles = false;
};

void* create_userdata_particles(int64_t effect_id) {
    try {
        auto* ud = new InstanceUserData();
        ud->effect_id    = effect_id;
        ud->is_particles = true;
        return ud;
    } catch (...) {
        return nullptr;
    }
}

void* create_userdata_vol(int64_t effect_id) {
    try {
        auto* ud = new InstanceUserData();
        ud->effect_id    = effect_id;
        ud->is_particles = false;
        return ud;
    } catch (...) {
        return nullptr;
    }
}

void destroy_userdata(int64_t effect_id, void* userdata) {
    try {
        auto* ud = static_cast<InstanceUserData*>(userdata);
        if (ud && ud->is_particles && g_gpu_engine) {
            g_gpu_engine->release_sim(effect_id);
        }
        delete ud;
    } catch (...) {
    }
}

FILTER_ITEM_SELECT::ITEM g_pt_emitter_opts[] = {
    { L"Point Burst",         0 },
    { L"3D Box Volume",       1 },
    { L"Fibonacci Sphere",    2 },
    { L"Torus Ring",          3 },
    { L"Screen-Image Alpha",  4 },
    { nullptr,                0 }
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
    { L"Additive HDR Glow (Fast)",    0 },
    { L"Alpha Blend (Bitonic Sort)",  1 },
    { nullptr,                        0 }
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

FILTER_ITEM_GROUP  g_pt_grp_vis    = { L"Sprite, HDR Glow & Orbit Camera", true };
FILTER_ITEM_SELECT g_pt_shape      = { L"Sprite Shape",        0,   g_pt_shape_opts };
FILTER_ITEM_SELECT g_pt_blend      = { L"Blend Mode",          0,   g_pt_blend_opts };
FILTER_ITEM_TRACK  g_pt_size       = { L"Particle Size",     0.045, 0.005, 0.6,      0.001 };
FILTER_ITEM_TRACK  g_pt_hdr        = { L"HDR Glow Boost",    2.4,   0.1,  16.0,      0.05  };
FILTER_ITEM_COLOR  g_pt_col_a      = { L"Start Color",       0x38CCFF };
FILTER_ITEM_COLOR  g_pt_col_b      = { L"End Color",         0xFF3A88 };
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
    &g_pt_drag, &g_pt_floor_on, &g_pt_floor_y, &g_pt_restit, &g_pt_obstacle,
    &g_pt_grp_vis,
    &g_pt_shape, &g_pt_blend, &g_pt_size, &g_pt_hdr, &g_pt_col_a, &g_pt_col_b,
    &g_pt_yaw, &g_pt_pitch, &g_pt_orbit_spd, &g_pt_cam_dist, &g_pt_fov,
    &g_pt_grp_end,
    nullptr
};

bool proc_video_particles(FILTER_PROC_VIDEO* video) {
    VOLFX_FILTER_TRY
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
        eff_id = static_cast<InstanceUserData*>(video->userdata)->effect_id;
    } else if (video->object) {
        eff_id = video->object->effect_id;
    }

    p.sim_id          = (eff_id != 0) ? eff_id : 1;
    p.particle_count  = static_cast<uint32_t>(clamp_i(static_cast<int>(std::llround(safe_finite(g_pt_count.value, 65536.0))), 64, static_cast<int>(kMaxParticles)));
    p.emitter_shape   = clamp_i(g_pt_emitter.value, 0, 4);
    p.emit_radius     = safe_finite_f(g_pt_radius.value, 1.6f);
    p.init_speed      = safe_finite_f(g_pt_speed.value, 0.65f);
    p.life_sec        = safe_finite_f(g_pt_life.value, 6.0f);
    p.seed            = static_cast<uint32_t>((std::max)(1LL, std::llround(safe_finite(g_pt_seed.value, 1337.0))));
    p.attractor_type  = clamp_i(g_pt_attractor.value, 0, 4);
    p.attractor_force = safe_finite_f(g_pt_attr_f.value, 1.2f);
    p.curl_strength   = safe_finite_f(g_pt_curl_str.value, 1.8f);
    p.curl_freq       = safe_finite_f(g_pt_curl_freq.value, 0.75f);
    p.gravity         = safe_finite_f(g_pt_gravity.value, 0.0f);
    p.vortex_strength = safe_finite_f(g_pt_vortex.value, 0.4f);
    p.drag            = safe_finite_f(g_pt_drag.value, 0.35f);
    p.floor_enabled   = g_pt_floor_on.value;
    p.floor_y         = safe_finite_f(g_pt_floor_y.value, -2.0f);
    p.restitution     = safe_finite_f(g_pt_restit.value, 0.65f);
    p.use_obstacle    = g_pt_obstacle.value;
    p.shape_mode      = clamp_i(g_pt_shape.value, 0, 3);
    p.blend_mode      = clamp_i(g_pt_blend.value, 0, 1);
    p.particle_size   = safe_finite_f(g_pt_size.value, 0.045f);
    p.hdr_intensity   = safe_finite_f(g_pt_hdr.value, 2.4f);
    p.col_a[0]        = srgb_to_linear(static_cast<float>(g_pt_col_a.value.r) / 255.0f);
    p.col_a[1]        = srgb_to_linear(static_cast<float>(g_pt_col_a.value.g) / 255.0f);
    p.col_a[2]        = srgb_to_linear(static_cast<float>(g_pt_col_a.value.b) / 255.0f);
    p.col_b[0]        = srgb_to_linear(static_cast<float>(g_pt_col_b.value.r) / 255.0f);
    p.col_b[1]        = srgb_to_linear(static_cast<float>(g_pt_col_b.value.g) / 255.0f);
    p.col_b[2]        = srgb_to_linear(static_cast<float>(g_pt_col_b.value.b) / 255.0f);
    p.cam_yaw_deg     = safe_finite_f(g_pt_yaw.value, 0.0f);
    p.cam_pitch_deg   = safe_finite_f(g_pt_pitch.value, 12.0f);
    p.cam_orbit_speed = safe_finite_f(g_pt_orbit_spd.value, 18.0f);
    p.cam_dist        = safe_finite_f(g_pt_cam_dist.value, 6.2f);
    p.cam_fov_deg     = safe_finite_f(g_pt_fov.value, 45.0f);

    double fps = 60.0;
    if (video->scene && video->scene->rate > 0 && video->scene->scale > 0) {
        fps = static_cast<double>(video->scene->rate) / static_cast<double>(video->scene->scale);
    }
    p.dt = clamp_f(static_cast<float>(1.0 / (std::max)(fps, 1.0)), 0.004f, 0.05f);
    p.clear_bg = true;

    int frame = video->object ? video->object->frame : 0;
    double obj_time = video->object ? video->object->time : 0.0;
    return g_gpu_engine->execute_command(tex, frame, obj_time, cmd);
    VOLFX_FILTER_CATCH(false)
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
FILTER_ITEM_COLOR  g_cl_sun_col    = { L"Sun Color",         0xFFE6BD };
FILTER_ITEM_TRACK  g_cl_silver     = { L"Silver Lining",      0.75,    0.0,    2.0,  0.02 };
FILTER_ITEM_COLOR  g_cl_sky_col    = { L"Sky Color",         0x2258C8 };
FILTER_ITEM_TRACK  g_cl_wind       = { L"Wind Speed",         1.0,   -10.0,   10.0,  0.05 };
FILTER_ITEM_TRACK  g_cl_steps      = { L"March Steps",       48.0,    16.0,   96.0,  1.0  };
FILTER_ITEM_SELECT g_cl_tonemap    = { L"Tonemap",            0,      g_vol_tonemap_opts };
FILTER_ITEM_TRACK  g_cl_ev         = { L"Exposure (EV)",      0.0,    -6.0,    6.0,  0.05 };
FILTER_ITEM_CHECK  g_cl_comp_src   = { L"Composite Over Src", false };

void* g_cl_items[] = {
    &g_cl_w, &g_cl_h, &g_cl_coverage, &g_cl_density, &g_cl_alt_bot, &g_cl_alt_thick,
    &g_cl_sun_azim, &g_cl_sun_elev, &g_cl_sun_int, &g_cl_sun_col, &g_cl_silver,
    &g_cl_sky_col, &g_cl_wind, &g_cl_steps, &g_cl_tonemap, &g_cl_ev, &g_cl_comp_src,
    nullptr
};

bool proc_video_clouds(FILTER_PROC_VIDEO* video) {
    VOLFX_FILTER_TRY
    if (!video || !video->get_image_texture2d || !g_gpu_engine) return false;

    int w = clamp_i(static_cast<int>(std::llround(safe_finite(g_cl_w.value, 1280.0))), 64, 4096);
    int h = clamp_i(static_cast<int>(std::llround(safe_finite(g_cl_h.value,  720.0))), 64, 4096);
    if (video->set_image_data && (!video->object || !video->object->is_filter_object())) {
        video->set_image_data(nullptr, w, h);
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
    c.composite_src   = g_cl_comp_src.value;

    int frame = video->object ? video->object->frame : 0;
    double obj_time = video->object ? video->object->time : 0.0;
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
FILTER_ITEM_COLOR  g_fs_light_col  = { L"Fog / Ray Color",   0xFFE0A8 };
FILTER_ITEM_TRACK  g_fs_steps      = { L"March Steps",       40.0,    16.0,   64.0,  1.0  };
FILTER_ITEM_SELECT g_fs_tonemap    = { L"Tonemap",            0,      g_vol_tonemap_opts };
FILTER_ITEM_CHECK  g_fs_comp_src   = { L"Composite Over Source", true };
FILTER_ITEM_CHECK  g_fs_ext_depth  = { L"Use SmartFX/Mesh3D Depth", true };

void* g_fs_items[] = {
    &g_fs_mode, &g_fs_temp, &g_fs_curl, &g_fs_density, &g_fs_emit,
    &g_fs_rise, &g_fs_scale, &g_fs_extinct, &g_fs_light_x, &g_fs_light_y,
    &g_fs_godrays, &g_fs_light_col, &g_fs_steps, &g_fs_tonemap,
    &g_fs_comp_src, &g_fs_ext_depth,
    nullptr
};

bool proc_video_fire_smoke(FILTER_PROC_VIDEO* video) {
    VOLFX_FILTER_TRY
    if (!video || !video->get_image_texture2d || !g_gpu_engine) return true;
    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return true;

    VolCommand cmd{};
    int mode = clamp_i(g_fs_mode.value, 0, 3);
    if (mode == 3) {
        cmd.op = VolOp::VolFogRays;
        VolFogRaysParams& f = cmd.fog_rays;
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
    g_gpu_engine->execute_command(tex, frame, obj_time, cmd);
    return true;
    VOLFX_FILTER_CATCH(true)
}

FILTER_ITEM_TRACK  g_disp_token     = { L"token",     0.0, 0.0, 2147483647.0, 1.0 };
FILTER_ITEM_STRING g_disp_token_str = { L"token_str", L"" };
void* g_disp_items[] = { &g_disp_token, &g_disp_token_str, nullptr };

int32_t parse_dispatch_token() noexcept {
    if (g_disp_token_str.value && g_disp_token_str.value[0] != L'\0') {
        wchar_t* endp = nullptr;
        long long parsed = std::wcstoll(g_disp_token_str.value, &endp, 0);
        if (endp != g_disp_token_str.value && parsed > 0 && parsed <= 0x7FFFFFFFLL) {
            return static_cast<int32_t>(parsed);
        }
    }
    double v = safe_finite(g_disp_token.value, 0.0);
    if (v >= 1.0 && v <= 2147483647.0) {
        return static_cast<int32_t>(std::llround(v));
    }
    return 0;
}

bool proc_video_dispatch(FILTER_PROC_VIDEO* video) {
    VOLFX_FILTER_TRY
    if (!video || !video->get_image_texture2d || !g_cmd_queue || !g_gpu_engine) {
        return true;
    }

    int32_t tok = parse_dispatch_token();
    if (tok <= 0) return true;

    VolCommand cmd{};
    if (!g_cmd_queue->consume(tok, cmd)) return true;

    int req_w = 0, req_h = 0;
    if (cmd.op == VolOp::Particles)        { req_w = cmd.particles.width;  req_h = cmd.particles.height; }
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
    g_gpu_engine->execute_command(tex, frame, obj_time, cmd);
    return true;
    VOLFX_FILTER_CATCH(true)
}

}

FILTER_PLUGIN_TABLE g_filter_particles = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_INPUT, // FLAG_USERDATA gated >= 2005600 in RegisterPlugin
    L"ParticleFX GPU 1M Particles",
    L"ParticleFX",
    L"ParticleFX Real-Time GPU Compute 1M-Particle Engine (OpenSimplex2S Curl + Attractors + Bitonic Sort + Instanced HDR) v1.0.0",
    g_pt_items,
    &proc_video_particles,
    nullptr,
    &create_userdata_particles,
    &destroy_userdata
};

FILTER_PLUGIN_TABLE g_filter_clouds = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_INPUT, // FLAG_USERDATA gated >= 2005600 in RegisterPlugin
    L"ParticleFX 3D Volumetric Clouds",
    L"ParticleFX",
    L"ParticleFX Nubis Perlin-Worley 3D Volumetric Raymarched Clouds + Dual-Lobe HG Silver Lining + AgX HDR v1.0.0",
    g_cl_items,
    &proc_video_clouds,
    nullptr,
    &create_userdata_vol,
    &destroy_userdata
};

FILTER_PLUGIN_TABLE g_filter_fire_smoke = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER, // FLAG_USERDATA gated >= 2005600 in RegisterPlugin
    L"ParticleFX 3D Volumetric Fire & Smoke",
    L"ParticleFX",
    L"ParticleFX 3D Volumetric Raymarched Fire, Explosion Plume, Rising Smoke & Depth-Aware God-Ray Fog v1.0.0",
    g_fs_items,
    &proc_video_fire_smoke,
    nullptr,
    &create_userdata_vol,
    &destroy_userdata
};

FILTER_PLUGIN_TABLE g_filter_dispatch = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER, // FLAG_HIDEMENU OR'd in RegisterPlugin if host >= 2011000
    L"ParticleFX::Dispatch",
    L"ParticleFX",
    L"ParticleFX Zero-Copy HDR GPU Script Dispatch Bridge v1.0.0",
    g_disp_items,
    &proc_video_dispatch,
    nullptr,
    nullptr,
    nullptr
};

}
