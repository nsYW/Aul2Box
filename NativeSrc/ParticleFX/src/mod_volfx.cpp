#include "common_volfx.hpp"
#include "command_queue.hpp"
#include "gpu_engine.hpp"

// Script Module Bridge ("ParticleFX")
// STRICT SAFETY RULE: ZERO ID3D11Device / ID3D11DeviceContext calls anywhere in this file!
// Every prepare_* callback validates Lua parameters, enqueues a POD VolCommand, and returns a 31-bit token.

namespace volfx {

extern CommandQueue* g_cmd_queue;
extern VolGpuEngine* g_gpu_engine;

namespace {

bool is_param_table(SCRIPT_MODULE_PARAM* p, int idx) noexcept {
    if (!p || !p->get_param_num || idx >= p->get_param_num()) return false;
    if (g_host_version.load(std::memory_order_relaxed) >= kVerParamType && p->get_param_type) {
        return p->get_param_type(idx) == PARAM_TYPE::TABLE;
    }
    return false;
}

float arg_f(SCRIPT_MODULE_PARAM* p, int idx, float def) noexcept {
    if (!p || !p->get_param_num || !p->get_param_double) return def;
    if (idx >= p->get_param_num()) return def;
    if (g_host_version.load(std::memory_order_relaxed) >= kVerParamType && p->get_param_type) {
        PARAM_TYPE t = p->get_param_type(idx);
        if (t == PARAM_TYPE::NIL || t == PARAM_TYPE::NONE) return def;
    }
    return safe_finite_f(p->get_param_double(idx), def);
}

int arg_i(SCRIPT_MODULE_PARAM* p, int idx, int def) noexcept {
    if (!p || !p->get_param_num || !p->get_param_int) return def;
    if (idx >= p->get_param_num()) return def;
    if (g_host_version.load(std::memory_order_relaxed) >= kVerParamType && p->get_param_type) {
        PARAM_TYPE t = p->get_param_type(idx);
        if (t == PARAM_TYPE::NIL || t == PARAM_TYPE::NONE) return def;
    }
    return p->get_param_int(idx);
}

bool arg_b(SCRIPT_MODULE_PARAM* p, int idx, bool def) noexcept {
    if (!p || !p->get_param_num) return def;
    if (idx >= p->get_param_num()) return def;
    if (g_host_version.load(std::memory_order_relaxed) >= kVerParamType && p->get_param_type) {
        PARAM_TYPE t = p->get_param_type(idx);
        if (t == PARAM_TYPE::NIL || t == PARAM_TYPE::NONE) return def;
        if (t == PARAM_TYPE::BOOLEAN && p->get_param_boolean) return p->get_param_boolean(idx);
    }
    if (p->get_param_int) return p->get_param_int(idx) != 0;
    return def;
}

float tbl_f(SCRIPT_MODULE_PARAM* p, int idx, const char* key, float def) noexcept {
    if (!p || !p->get_param_table_double) return def;
    double v = p->get_param_table_double(idx, key);
    if (!std::isfinite(v)) return def;
    return static_cast<float>(v);
}

int tbl_i(SCRIPT_MODULE_PARAM* p, int idx, const char* key, int def) noexcept {
    if (!p || !p->get_param_table_int) return def;
    return p->get_param_table_int(idx, key);
}

void push_enqueued(SCRIPT_MODULE_PARAM* p, const VolCommand& cmd) {
    if (!g_cmd_queue) {
        if (p && p->set_error) p->set_error("ParticleFX: plugin not initialized");
        return;
    }
    int32_t tok = g_cmd_queue->enqueue(cmd);
    if (p && p->push_result_int) {
        p->push_result_int(tok);
    }
}

void mod_prepare_particles(SCRIPT_MODULE_PARAM* p) {
    VOLFX_MOD_TRY
    VolCommand cmd{};
    cmd.op = VolOp::Particles;
    ParticleParams& q = cmd.particles;

    if (is_param_table(p, 0)) {
        int sid = tbl_i(p, 0, "sim_id", 1);
        q.sim_id          = (sid != 0) ? static_cast<int64_t>(sid) : 1;
        int cnt = tbl_i(p, 0, "count", static_cast<int>(q.particle_count));
        if (cnt > 0) q.particle_count = static_cast<uint32_t>(clamp_i(cnt, static_cast<int>(kMinParticles), static_cast<int>(kMaxParticles)));
        q.emitter_shape   = clamp_i(tbl_i(p, 0, "emitter_shape", q.emitter_shape), 0, 4);
        q.attractor_type  = clamp_i(tbl_i(p, 0, "attractor_type", q.attractor_type), 0, 4);
        q.shape_mode      = clamp_i(tbl_i(p, 0, "shape_mode", q.shape_mode), 0, 3);
        q.blend_mode      = clamp_i(tbl_i(p, 0, "blend_mode", q.blend_mode), 0, 1);
        int sd = tbl_i(p, 0, "seed", static_cast<int>(q.seed));
        if (sd > 0) q.seed = static_cast<uint32_t>(sd);
        float er = tbl_f(p, 0, "emit_radius", 0.0f);
        if (er > 0.0f) q.emit_radius = clamp_f(er, 0.05f, 30.0f);
        float sp = tbl_f(p, 0, "init_speed", -1.0f);
        if (sp >= 0.0f) q.init_speed = clamp_f(sp, 0.0f, 30.0f);
        float lf = tbl_f(p, 0, "life_sec", 0.0f);
        if (lf > 0.0f) q.life_sec = clamp_f(lf, 0.2f, 120.0f);
        q.curl_strength   = clamp_f(tbl_f(p, 0, "curl_strength", q.curl_strength), -50.0f, 50.0f);
        float cf = tbl_f(p, 0, "curl_freq", 0.0f);
        if (cf > 0.0f) q.curl_freq = clamp_f(cf, 0.01f, 20.0f);
        q.attractor_force = clamp_f(tbl_f(p, 0, "attractor_force", q.attractor_force), -20.0f, 20.0f);
        q.gravity         = clamp_f(tbl_f(p, 0, "gravity", q.gravity), -50.0f, 50.0f);
        q.vortex_strength = clamp_f(tbl_f(p, 0, "vortex_strength", q.vortex_strength), -50.0f, 50.0f);
        q.drag            = clamp_f(tbl_f(p, 0, "drag", q.drag), 0.0f, 10.0f);
        float ps = tbl_f(p, 0, "particle_size", 0.0f);
        if (ps > 0.0f) q.particle_size = clamp_f(ps, 0.002f, 2.0f);
        float hi = tbl_f(p, 0, "hdr_intensity", 0.0f);
        if (hi > 0.0f) q.hdr_intensity = clamp_f(hi, 0.0f, 32.0f);
        int ca = tbl_i(p, 0, "col_a", 0);
        if (ca > 0) hex_to_linear_rgb(ca, q.col_a);
        int cb = tbl_i(p, 0, "col_b", 0);
        if (cb > 0) hex_to_linear_rgb(cb, q.col_b);
        q.cam_yaw_deg     = tbl_f(p, 0, "cam_yaw", q.cam_yaw_deg);
        q.cam_pitch_deg   = clamp_f(tbl_f(p, 0, "cam_pitch", q.cam_pitch_deg), -85.0f, 85.0f);
        q.cam_orbit_speed = tbl_f(p, 0, "cam_orbit_speed", q.cam_orbit_speed);
        float cd = tbl_f(p, 0, "cam_dist", 0.0f);
        if (cd > 0.0f) q.cam_dist = clamp_f(cd, 0.5f, 80.0f);
        q.floor_enabled   = tbl_i(p, 0, "floor_enabled", 0) != 0;
        q.floor_y         = tbl_f(p, 0, "floor_y", q.floor_y);
        q.restitution     = clamp_f(tbl_f(p, 0, "restitution", q.restitution), 0.0f, 1.0f);
        q.use_obstacle        = tbl_i(p, 0, "use_obstacle", 0) != 0;
        q.use_depth_collision = tbl_i(p, 0, "use_depth_collision", 1) != 0;
        float dt_th           = tbl_f(p, 0, "depth_thickness", 0.0f);
        if (dt_th > 0.0f) q.depth_thickness = clamp_f(dt_th, 0.15f, 4.0f);
        q.clear_bg            = tbl_i(p, 0, "clear_bg", 1) != 0;
        q.width               = clamp_i(tbl_i(p, 0, "width", 0), 0, 4096);
        q.height              = clamp_i(tbl_i(p, 0, "height", 0), 0, 4096);
        q.reset               = tbl_i(p, 0, "reset", 0) != 0;
    } else {
        q.sim_id          = static_cast<int64_t>(arg_i(p, 0, 1));
        q.particle_count  = static_cast<uint32_t>(clamp_i(arg_i(p, 1, static_cast<int>(q.particle_count)), static_cast<int>(kMinParticles), static_cast<int>(kMaxParticles)));
        q.emitter_shape   = clamp_i(arg_i(p, 2, q.emitter_shape), 0, 4);
        q.attractor_type  = clamp_i(arg_i(p, 3, q.attractor_type), 0, 4);
        q.curl_strength   = clamp_f(arg_f(p, 4, q.curl_strength), -50.0f, 50.0f);
        q.curl_freq       = clamp_f(arg_f(p, 5, q.curl_freq), 0.01f, 20.0f);
        q.attractor_force = clamp_f(arg_f(p, 6, q.attractor_force), -20.0f, 20.0f);
        q.gravity         = clamp_f(arg_f(p, 7, q.gravity), -50.0f, 50.0f);
        q.vortex_strength = clamp_f(arg_f(p, 8, q.vortex_strength), -50.0f, 50.0f);
        q.drag            = clamp_f(arg_f(p, 9, q.drag), 0.0f, 10.0f);
        q.shape_mode      = clamp_i(arg_i(p, 10, q.shape_mode), 0, 3);
        q.blend_mode      = clamp_i(arg_i(p, 11, q.blend_mode), 0, 1);
        q.particle_size   = clamp_f(arg_f(p, 12, q.particle_size), 0.002f, 2.0f);
        q.hdr_intensity   = clamp_f(arg_f(p, 13, q.hdr_intensity), 0.0f, 32.0f);
        int ca            = arg_i(p, 14, -1);
        int cb            = arg_i(p, 15, -1);
        if (ca >= 0) hex_to_linear_rgb(ca, q.col_a);
        if (cb >= 0) hex_to_linear_rgb(cb, q.col_b);
        q.cam_yaw_deg     = arg_f(p, 16, q.cam_yaw_deg);
        q.cam_pitch_deg   = clamp_f(arg_f(p, 17, q.cam_pitch_deg), -85.0f, 85.0f);
        q.cam_orbit_speed = arg_f(p, 18, q.cam_orbit_speed);
        q.cam_dist        = clamp_f(arg_f(p, 19, q.cam_dist), 0.5f, 80.0f);
        q.emit_radius     = clamp_f(arg_f(p, 20, q.emit_radius), 0.05f, 30.0f);
        q.init_speed      = clamp_f(arg_f(p, 21, q.init_speed), 0.0f, 30.0f);
        q.life_sec        = clamp_f(arg_f(p, 22, q.life_sec), 0.2f, 120.0f);
        q.seed            = static_cast<uint32_t>((std::max)(1, arg_i(p, 23, static_cast<int>(q.seed))));
        q.floor_enabled   = arg_b(p, 24, q.floor_enabled);
        q.floor_y         = arg_f(p, 25, q.floor_y);
        q.restitution     = clamp_f(arg_f(p, 26, q.restitution), 0.0f, 1.0f);
        q.use_obstacle    = arg_b(p, 27, q.use_obstacle);
        q.width               = clamp_i(arg_i(p, 28, 0), 0, 4096);
        q.height              = clamp_i(arg_i(p, 29, 0), 0, 4096);
        q.reset               = arg_b(p, 30, false);
        q.use_depth_collision = arg_b(p, 31, true);
        q.clear_bg            = arg_b(p, 32, true);
    }

    push_enqueued(p, cmd);
    VOLFX_MOD_CATCH(p)
}

void mod_prepare_clouds(SCRIPT_MODULE_PARAM* p) {
    VOLFX_MOD_TRY
    VolCommand cmd{};
    cmd.op = VolOp::VolClouds;
    VolCloudsParams& c = cmd.clouds;

    if (is_param_table(p, 0)) {
        c.coverage        = clamp_f(tbl_f(p, 0, "coverage", c.coverage), 0.0f, 1.0f);
        c.density         = clamp_f(tbl_f(p, 0, "density", c.density), 0.0f, 8.0f);
        c.sun_azimuth_deg = tbl_f(p, 0, "sun_azimuth", c.sun_azimuth_deg);
        c.sun_elev_deg    = clamp_f(tbl_f(p, 0, "sun_elevation", c.sun_elev_deg), -10.0f, 89.0f);
        float si = tbl_f(p, 0, "sun_intensity", -1.0f);
        if (si >= 0.0f) c.sun_intensity = clamp_f(si, 0.0f, 32.0f);
        c.silver_lining   = clamp_f(tbl_f(p, 0, "silver_lining", c.silver_lining), 0.0f, 2.0f);
        c.wind_speed      = clamp_f(tbl_f(p, 0, "wind_speed", c.wind_speed), -20.0f, 20.0f);
        float cb = tbl_f(p, 0, "cloud_bottom", 0.0f);
        if (cb > 0.0f) c.cloud_bottom = clamp_f(cb, 100.0f, 6000.0f);
        float ct = tbl_f(p, 0, "cloud_top", 0.0f);
        if (ct > 0.0f) c.cloud_top = clamp_f(ct, c.cloud_bottom + 150.0f, 12000.0f);
        int ms = tbl_i(p, 0, "march_steps", c.march_steps);
        if (ms > 0) c.march_steps = clamp_i(ms, 16, 96);
        c.tonemap_mode    = clamp_i(tbl_i(p, 0, "tonemap_mode", c.tonemap_mode), 0, 3);
        c.exposure_ev     = clamp_f(tbl_f(p, 0, "exposure_ev", c.exposure_ev), -8.0f, 8.0f);
        c.composite_src   = tbl_i(p, 0, "composite_src", 0) != 0;
        int sc = tbl_i(p, 0, "sun_color", 0);
        if (sc > 0) hex_to_linear_rgb(sc, c.sun_rgb);
        int sk = tbl_i(p, 0, "sky_color", 0);
        if (sk > 0) hex_to_linear_rgb(sk, c.sky_rgb);
        c.sim_time        = tbl_f(p, 0, "sim_time", 0.0f);
        c.width           = clamp_i(tbl_i(p, 0, "width", 0), 0, 4096);
        c.height          = clamp_i(tbl_i(p, 0, "height", 0), 0, 4096);
    } else {
        c.coverage        = clamp_f(arg_f(p, 0, c.coverage), 0.0f, 1.0f);
        c.density         = clamp_f(arg_f(p, 1, c.density), 0.0f, 8.0f);
        c.sun_azimuth_deg = arg_f(p, 2, c.sun_azimuth_deg);
        c.sun_elev_deg    = clamp_f(arg_f(p, 3, c.sun_elev_deg), -10.0f, 89.0f);
        c.sun_intensity   = clamp_f(arg_f(p, 4, c.sun_intensity), 0.0f, 32.0f);
        c.silver_lining   = clamp_f(arg_f(p, 5, c.silver_lining), 0.0f, 2.0f);
        c.wind_speed      = clamp_f(arg_f(p, 6, c.wind_speed), -20.0f, 20.0f);
        c.cloud_bottom    = clamp_f(arg_f(p, 7, c.cloud_bottom), 100.0f, 6000.0f);
        c.cloud_top       = clamp_f(arg_f(p, 8, c.cloud_top), c.cloud_bottom + 150.0f, 12000.0f);
        c.march_steps     = clamp_i(arg_i(p, 9, c.march_steps), 16, 96);
        c.tonemap_mode    = clamp_i(arg_i(p, 10, c.tonemap_mode), 0, 3);
        c.exposure_ev     = clamp_f(arg_f(p, 11, c.exposure_ev), -8.0f, 8.0f);
        c.composite_src   = arg_b(p, 12, c.composite_src);
        int sc            = arg_i(p, 13, -1);
        int sk            = arg_i(p, 14, -1);
        if (sc >= 0) hex_to_linear_rgb(sc, c.sun_rgb);
        if (sk >= 0) hex_to_linear_rgb(sk, c.sky_rgb);
        c.sim_time        = arg_f(p, 15, 0.0f);
        c.width           = clamp_i(arg_i(p, 16, 0), 0, 4096);
        c.height          = clamp_i(arg_i(p, 17, 0), 0, 4096);
    }

    push_enqueued(p, cmd);
    VOLFX_MOD_CATCH(p)
}

void mod_prepare_fire_smoke(SCRIPT_MODULE_PARAM* p) {
    VOLFX_MOD_TRY
    VolCommand cmd{};
    int sub_mode = is_param_table(p, 0)
        ? clamp_i(tbl_i(p, 0, "mode", 0), 0, 3)
        : clamp_i(arg_i(p, 0, 0), 0, 3);

    if (sub_mode == 3) {
        cmd.op = VolOp::VolFogRays;
        VolFogRaysParams& f = cmd.fog_rays;
        if (is_param_table(p, 0)) {
            f.fog_density      = clamp_f(tbl_f(p, 0, "fog_density", f.fog_density), 0.0f, 5.0f);
            f.height_falloff   = clamp_f(tbl_f(p, 0, "height_falloff", f.height_falloff), 0.05f, 8.0f);
            f.godray_intensity = clamp_f(tbl_f(p, 0, "godray_intensity", f.godray_intensity), 0.0f, 16.0f);
            f.cone_angle_deg   = clamp_f(tbl_f(p, 0, "cone_angle", f.cone_angle_deg), 8.0f, 82.0f);
            f.light_x          = clamp_f(tbl_f(p, 0, "light_x", f.light_x), -2.5f, 2.5f);
            f.light_y          = clamp_f(tbl_f(p, 0, "light_y", f.light_y), -2.5f, 2.5f);
            f.light_z          = clamp_f(tbl_f(p, 0, "light_z", f.light_z), 0.8f, 14.0f);
            int lc = tbl_i(p, 0, "light_color", 0);
            if (lc > 0) hex_to_linear_rgb(lc, f.light_rgb);
            f.turbulence       = clamp_f(tbl_f(p, 0, "turbulence", f.turbulence), 0.0f, 2.0f);
            f.march_steps      = clamp_i(tbl_i(p, 0, "march_steps", f.march_steps), 16, 64);
            f.tonemap_mode     = clamp_i(tbl_i(p, 0, "tonemap_mode", f.tonemap_mode), 0, 3);
            f.composite_src    = tbl_i(p, 0, "composite_src", 1) != 0;
            f.use_ext_depth    = tbl_i(p, 0, "use_ext_depth", 1) != 0;
            f.sim_time         = tbl_f(p, 0, "sim_time", 0.0f);
            f.width            = clamp_i(tbl_i(p, 0, "width", 0), 0, 4096);
            f.height           = clamp_i(tbl_i(p, 0, "height", 0), 0, 4096);
        } else {
            f.fog_density      = clamp_f(arg_f(p, 3, f.fog_density), 0.0f, 5.0f);
            f.turbulence       = clamp_f(arg_f(p, 2, f.turbulence), 0.0f, 2.0f);
            f.march_steps      = clamp_i(arg_i(p, 8, f.march_steps), 16, 64);
            f.tonemap_mode     = clamp_i(arg_i(p, 9, f.tonemap_mode), 0, 3);
            f.composite_src    = arg_b(p, 10, true);
            f.sim_time         = arg_f(p, 11, 0.0f);
            f.light_x          = clamp_f(arg_f(p, 12, f.light_x), -2.5f, 2.5f);
            f.light_y          = clamp_f(arg_f(p, 13, f.light_y), -2.5f, 2.5f);
            f.godray_intensity = clamp_f(arg_f(p, 14, f.godray_intensity), 0.0f, 16.0f);
            int lc             = arg_i(p, 15, -1);
            if (lc >= 0) hex_to_linear_rgb(lc, f.light_rgb);
            f.use_ext_depth    = arg_b(p, 16, true);
            f.width            = clamp_i(arg_i(p, 17, 0), 0, 4096);
            f.height           = clamp_i(arg_i(p, 18, 0), 0, 4096);
        }
    } else {
        cmd.op = VolOp::VolFireSmoke;
        VolFireSmokeParams& f = cmd.fire_smoke;
        f.sub_mode = sub_mode;
        if (is_param_table(p, 0)) {
            float tk = tbl_f(p, 0, "temp_kelvin", 0.0f);
            if (tk > 0.0f) f.temp_kelvin = clamp_f(tk, 1000.0f, 6500.0f);
            f.curl_turb      = clamp_f(tbl_f(p, 0, "curl_turb", f.curl_turb), 0.0f, 6.0f);
            float dn = tbl_f(p, 0, "density", -1.0f);
            if (dn >= 0.0f) f.density = clamp_f(dn, 0.0f, 10.0f);
            float eb = tbl_f(p, 0, "emission_boost", -1.0f);
            if (eb >= 0.0f) f.emission_boost = clamp_f(eb, 0.0f, 32.0f);
            f.rise_speed     = clamp_f(tbl_f(p, 0, "rise_speed", f.rise_speed), -10.0f, 20.0f);
            float ps = tbl_f(p, 0, "plume_scale", 0.0f);
            if (ps > 0.0f) f.plume_scale = clamp_f(ps, 0.2f, 4.0f);
            f.smoke_extinct  = clamp_f(tbl_f(p, 0, "smoke_extinct", f.smoke_extinct), 0.0f, 8.0f);
            int ms = tbl_i(p, 0, "march_steps", f.march_steps);
            if (ms > 0) f.march_steps = clamp_i(ms, 16, 80);
            f.tonemap_mode   = clamp_i(tbl_i(p, 0, "tonemap_mode", f.tonemap_mode), 0, 3);
            f.composite_src  = tbl_i(p, 0, "composite_src", 1) != 0;
            f.sim_time       = tbl_f(p, 0, "sim_time", 0.0f);
            f.width          = clamp_i(tbl_i(p, 0, "width", 0), 0, 4096);
            f.height         = clamp_i(tbl_i(p, 0, "height", 0), 0, 4096);
        } else {
            f.temp_kelvin    = clamp_f(arg_f(p, 1, f.temp_kelvin), 1000.0f, 6500.0f);
            f.curl_turb      = clamp_f(arg_f(p, 2, f.curl_turb), 0.0f, 6.0f);
            f.density        = clamp_f(arg_f(p, 3, f.density), 0.0f, 10.0f);
            f.emission_boost = clamp_f(arg_f(p, 4, f.emission_boost), 0.0f, 32.0f);
            f.rise_speed     = clamp_f(arg_f(p, 5, f.rise_speed), -10.0f, 20.0f);
            f.plume_scale    = clamp_f(arg_f(p, 6, f.plume_scale), 0.2f, 4.0f);
            f.smoke_extinct  = clamp_f(arg_f(p, 7, f.smoke_extinct), 0.0f, 8.0f);
            f.march_steps    = clamp_i(arg_i(p, 8, f.march_steps), 16, 80);
            f.tonemap_mode   = clamp_i(arg_i(p, 9, f.tonemap_mode), 0, 3);
            f.composite_src  = arg_b(p, 10, true);
            f.sim_time       = arg_f(p, 11, 0.0f);
            f.width          = clamp_i(arg_i(p, 17, 0), 0, 4096);
            f.height         = clamp_i(arg_i(p, 18, 0), 0, 4096);
        }
    }

    push_enqueued(p, cmd);
    VOLFX_MOD_CATCH(p)
}

void mod_prepare_mpm_2d(SCRIPT_MODULE_PARAM* p) {
    VOLFX_MOD_TRY
    VolCommand cmd{};
    cmd.op = VolOp::MlsMpm2D;
    Mpm2DParams& m = cmd.mpm_2d;

    if (is_param_table(p, 0)) {
        int sid = tbl_i(p, 0, "sim_id", 1);
        m.sim_id          = (sid != 0) ? static_cast<int64_t>(sid) : 1;
        int cnt = tbl_i(p, 0, "count", static_cast<int>(m.particle_count));
        if (cnt > 0) m.particle_count = static_cast<uint32_t>(clamp_i(cnt, static_cast<int>(VolGpuEngine::kMinMpmParticles), static_cast<int>(VolGpuEngine::kMaxMpmParticles)));
        m.material_id     = clamp_i(tbl_i(p, 0, "material", m.material_id), 0, 3);
        m.emitter_shape   = clamp_i(tbl_i(p, 0, "emitter_shape", m.emitter_shape), 0, 3);
        m.gravity_x       = clamp_f(tbl_f(p, 0, "gravity_x", m.gravity_x), -25.0f, 25.0f);
        m.gravity_y       = clamp_f(tbl_f(p, 0, "gravity_y", m.gravity_y), -25.0f, 25.0f);
        float st = tbl_f(p, 0, "stiffness", 0.0f);
        if (st > 0.0f) m.stiffness = clamp_f(st, 0.1f, 4.0f);
        m.viscosity       = clamp_f(tbl_f(p, 0, "viscosity", m.viscosity), 0.0f, 2.0f);
        float fr = tbl_f(p, 0, "friction_deg", 0.0f);
        if (fr > 0.0f) m.friction_deg = clamp_f(fr, 10.0f, 60.0f);
        m.vortex_strength = clamp_f(tbl_f(p, 0, "vortex", m.vortex_strength), -12.0f, 12.0f);
        m.wall_friction   = clamp_f(tbl_f(p, 0, "wall_friction", m.wall_friction), 0.0f, 1.0f);
        float pr = tbl_f(p, 0, "particle_radius", 0.0f);
        if (pr > 0.0f) m.particle_radius = clamp_f(pr, 0.35f, 3.0f);
        float hi = tbl_f(p, 0, "hdr_intensity", 0.0f);
        if (hi > 0.0f) m.hdr_intensity = clamp_f(hi, 0.05f, 16.0f);
        int ca = tbl_i(p, 0, "col_a", 0);
        if (ca > 0) hex_to_linear_rgb(ca, m.col_a);
        int cb = tbl_i(p, 0, "col_b", 0);
        if (cb > 0) hex_to_linear_rgb(cb, m.col_b);
        int sd = tbl_i(p, 0, "seed", static_cast<int>(m.seed));
        if (sd > 0) m.seed = static_cast<uint32_t>(sd);
        m.tonemap_mode    = clamp_i(tbl_i(p, 0, "tonemap_mode", m.tonemap_mode), 0, 3);
        m.composite_src   = tbl_i(p, 0, "composite_src", 0) != 0;
        m.use_obstacle    = tbl_i(p, 0, "use_obstacle", 0) != 0;
        m.substeps        = clamp_i(tbl_i(p, 0, "substeps", 0), 0, 48);
        int gr            = tbl_i(p, 0, "grid_res", 256);
        m.grid_res        = (gr > 0 && gr <= 160) ? 128u : 256u;
        m.reset           = tbl_i(p, 0, "reset", 0) != 0;
        m.width           = clamp_i(tbl_i(p, 0, "width", 0), 0, 4096);
        m.height          = clamp_i(tbl_i(p, 0, "height", 0), 0, 4096);
    } else {
        m.sim_id          = static_cast<int64_t>(arg_i(p, 0, 1));
        m.particle_count  = static_cast<uint32_t>(clamp_i(arg_i(p, 1, static_cast<int>(m.particle_count)), static_cast<int>(VolGpuEngine::kMinMpmParticles), static_cast<int>(VolGpuEngine::kMaxMpmParticles)));
        m.material_id     = clamp_i(arg_i(p, 2, m.material_id), 0, 3);
        m.emitter_shape   = clamp_i(arg_i(p, 3, m.emitter_shape), 0, 3);
        m.gravity_y       = clamp_f(arg_f(p, 4, m.gravity_y), -25.0f, 25.0f);
        m.stiffness       = clamp_f(arg_f(p, 5, m.stiffness), 0.1f, 4.0f);
        m.viscosity       = clamp_f(arg_f(p, 6, m.viscosity), 0.0f, 2.0f);
        m.friction_deg    = clamp_f(arg_f(p, 7, m.friction_deg), 10.0f, 60.0f);
        m.particle_radius = clamp_f(arg_f(p, 8, m.particle_radius), 0.35f, 3.0f);
        m.hdr_intensity   = clamp_f(arg_f(p, 9, m.hdr_intensity), 0.05f, 16.0f);
        int ca            = arg_i(p, 10, -1);
        int cb            = arg_i(p, 11, -1);
        if (ca >= 0) hex_to_linear_rgb(ca, m.col_a);
        if (cb >= 0) hex_to_linear_rgb(cb, m.col_b);
        m.seed            = static_cast<uint32_t>((std::max)(1, arg_i(p, 12, static_cast<int>(m.seed))));
        m.tonemap_mode    = clamp_i(arg_i(p, 13, m.tonemap_mode), 0, 3);
        m.composite_src   = arg_b(p, 14, m.composite_src);
        m.use_obstacle    = arg_b(p, 15, m.use_obstacle);
        m.substeps        = clamp_i(arg_i(p, 16, 0), 0, 48);
        m.reset           = arg_b(p, 17, false);
        m.width           = clamp_i(arg_i(p, 18, 0), 0, 4096);
        m.height          = clamp_i(arg_i(p, 19, 0), 0, 4096);
        int gr            = arg_i(p, 20, 256);
        m.grid_res        = (gr > 0 && gr <= 160) ? 128u : 256u;
    }

    push_enqueued(p, cmd);
    VOLFX_MOD_CATCH(p)
}

void mod_clear_cache(SCRIPT_MODULE_PARAM* p) {
    VOLFX_MOD_TRY
    if (g_cmd_queue)  g_cmd_queue->clear();
    if (g_gpu_engine) g_gpu_engine->clear_cache();
    if (p && p->push_result_boolean) p->push_result_boolean(true);
    VOLFX_MOD_CATCH(p)
}

void mod_get_capabilities(SCRIPT_MODULE_PARAM* p) {
    VOLFX_MOD_TRY
    if (!p || !p->push_result_table_int) return;

    DWORD host_v  = g_host_version.load(std::memory_order_relaxed);
    int vram_kb   = g_gpu_engine ? static_cast<int>(g_gpu_engine->vram_used_bytes() / 1024ULL) : 0;
    int pt_sims   = g_gpu_engine ? g_gpu_engine->active_particle_sims() : 0;
    int ext_depth = (g_gpu_engine && g_gpu_engine->has_external_depth_provider()) ? 1 : 0;
    int pending   = g_cmd_queue  ? g_cmd_queue->pending_count() : 0;

    static LPCSTR kKeys[] = {
        "api_version",
        "host_version",
        "shader_count",
        "max_particles",
        "max_vram_mb",
        "vram_used_kb",
        "active_particle_sims",
        "has_hidemenu",
        "queue_capacity",
        "queue_pending",
        "zero_copy_hdr",
        "external_depth_linked",
        "has_mpm_2d",
        "has_radix_sort",
        "has_layer_rgb_emit",
        "has_depth_collision",
        "mpm_max_grid_res",
        "has_half_res_clouds"
    };
    int vals[] = {
        static_cast<int>(kApiVersion),
        static_cast<int>(host_v),
        static_cast<int>(VolGpuEngine::kShaderCount),
        static_cast<int>(kMaxParticles),
        static_cast<int>(kDefaultMaxVramBytes / (1024ULL * 1024ULL)),
        vram_kb,
        pt_sims,
        (host_v >= kVerHideMenu) ? 1 : 0,
        static_cast<int>(CommandQueue::kCapacity),
        pending,
        1,
        ext_depth,
        1,
        1,
        1,
        1,
        256,
        1
    };
    p->push_result_table_int(kKeys, vals, static_cast<int>(sizeof(vals) / sizeof(vals[0])));
    VOLFX_MOD_CATCH(p)
}

SCRIPT_MODULE_FUNCTION g_volfx_mod_functions[] = {
    { L"prepare_particles",  &mod_prepare_particles },
    { L"prepare_clouds",     &mod_prepare_clouds },
    { L"prepare_fire_smoke", &mod_prepare_fire_smoke },
    { L"prepare_mpm_2d",     &mod_prepare_mpm_2d },
    { L"clear_cache",        &mod_clear_cache },
    { L"get_capabilities",   &mod_get_capabilities },
    { nullptr,               nullptr }
};

}

SCRIPT_MODULE_TABLE g_volfx_mod_table = {
    L"ParticleFX Real-Time GPU 1M-Particle & 3D Volumetric Raymarch Hub v1.0.0",
    g_volfx_mod_functions
};

}
