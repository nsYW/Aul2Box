#include "common_volfx.hpp"
#include "../../PublicSDK/aul2_dispatch.hpp"
#include "../../PublicSDK/aul2_params.hpp"
#include "command_queue.hpp"
#include "gpu_engine.hpp"

// Script Module Bridge ("ParticleFX")
// STRICT SAFETY RULE: ZERO ID3D11Device / ID3D11DeviceContext calls anywhere in this file!
// Every prepare_* callback validates Lua parameters, enqueues a VolCommand, and returns a 31-bit token.

namespace volfx {

extern CommandQueue* g_cmd_queue;
extern VolGpuEngine* g_gpu_engine;

namespace {

using Args = aul2_params::Arguments<g_host_version, kVerParamType>;

bool is_param_table(SCRIPT_MODULE_PARAM* p, int idx) noexcept {
    return Args::table(p,idx);
}

float arg_f(SCRIPT_MODULE_PARAM* p, int idx, float def) noexcept {
    return Args::numeric(p,idx) && p->get_param_double ? safe_finite_f(p->get_param_double(idx), def) : def;
}

int arg_i(SCRIPT_MODULE_PARAM* p, int idx, int def) noexcept {
    return Args::integer(p,idx,def);
}

bool arg_b(SCRIPT_MODULE_PARAM* p, int idx, bool def) noexcept {
    return Args::boolean(p,idx,def);
}

float tbl_f(SCRIPT_MODULE_PARAM* p, int idx, const char* key, float def) noexcept {
    return aul2_params::table_float(p, idx, key, def);
}

int tbl_i(SCRIPT_MODULE_PARAM* p, int idx, const char* key, int def) noexcept {
    return aul2_params::table_int(p, idx, key, def);
}

bool tbl_has_key(SCRIPT_MODULE_PARAM* p, int idx, const char* key) noexcept {
    if (!p || !key) return false;
    char flag[96] = "has_";
    const size_t n = std::strlen(key);
    if (n < sizeof(flag) - 4) {
        std::memcpy(flag + 4, key, n + 1);
        if (p->get_param_table_int && p->get_param_table_int(idx, flag) != 0) return true;
        if (p->get_param_table_double && p->get_param_table_double(idx, flag) != 0.0) return true;
        if (p->get_param_table_boolean && p->get_param_table_boolean(idx, flag)) return true;
    }
    if (p->get_param_table_string) {
        if (const char* s = p->get_param_table_string(idx, key); s != nullptr && s[0] != '\0') {
            return true;
        }
    }
    return false;
}

void tbl_color(SCRIPT_MODULE_PARAM* p, int idx, const char* key, float out_rgb[3]) noexcept {
    if (!p || !key) return;
    int val = tbl_i(p, idx, key, -1);
    if (val > 0) {
        hex_to_linear_rgb(val, out_rgb);
    } else if (val == 0 && tbl_has_key(p, idx, key)) {
        hex_to_linear_rgb(0, out_rgb);
    }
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

// Sparse channels from B.field_history. Channel 0 holds source time in seconds.
std::shared_ptr<FieldHistory> read_history(SCRIPT_MODULE_PARAM* p, const ParticleField& seed) {
    if (!is_param_table(p,1) || !p->get_param_array_num || !p->get_param_array_double) return {};
    struct Binding { float ParticleField::*member; float low, high; };
    static constexpr Binding bindings[] = {
        {&ParticleField::speed, 0.0f, 10000.0f},
        {&ParticleField::accel, -5000.0f, 5000.0f},
        {&ParticleField::direction, -7.0f, 7.0f},
        {&ParticleField::spread, 0.0f, 7.0f},
        {&ParticleField::lifetime, 0.1f, 30.0f},
        {&ParticleField::stagger, 0.0f, 20.0f},
        {&ParticleField::batch, 1.0f, 24.0f},
        {&ParticleField::radius, 0.0f, 8192.0f},
        {&ParticleField::origin_x, -8192.0f, 8192.0f},
        {&ParticleField::origin_y, -8192.0f, 8192.0f},
        {&ParticleField::depth, 0.0f, 8192.0f},
        {&ParticleField::wind, -5000.0f, 5000.0f},
        {&ParticleField::gravity, -5000.0f, 5000.0f},
        {&ParticleField::drag, 0.0f, 10.0f},
        {&ParticleField::vortex, -20.0f, 20.0f},
        {&ParticleField::radius_px, 0.25f, 128.0f},
        {&ParticleField::restitution, 0.0f, 1.0f},
        {&ParticleField::friction, 0.0f, 1.0f},
        {&ParticleField::turbulence, 0.0f, 5000.0f},
        {&ParticleField::frequency, 0.01f, 30.0f},
        {&ParticleField::attraction, 0.0f, 30.0f},
        {&ParticleField::target_x, -8192.0f, 8192.0f},
        {&ParticleField::target_y, -8192.0f, 8192.0f},
        {&ParticleField::release, 0.0f, 1.0f},
        {&ParticleField::scale_x, 0.0f, 8.0f},
        {&ParticleField::scale_y, 0.0f, 8.0f},
        {&ParticleField::threshold, 0.0f, 1.0f},
        {&ParticleField::luma_z, -4096.0f, 4096.0f},
        {&ParticleField::rate, 1.0f, 1048576.0f},
        {&ParticleField::jitter_speed, 0.0f, 1.0f},
        {&ParticleField::jitter_life, 0.0f, 1.0f},
        {&ParticleField::jitter_alpha, 0.0f, 1.0f},
        {&ParticleField::jitter_gravity, 0.0f, 1.0f},
        {&ParticleField::jitter_wind, 0.0f, 1.0f},
        {&ParticleField::opacity, 0.0f, 1.0f},
        {&ParticleField::fade_in, 0.0f, 1.0f},
        {&ParticleField::fade_out, 0.0f, 1.0f},
    };
    const int n = p->get_param_array_num(1);
    if (n < 3) return {};
    const double rows = p->get_param_array_double(1,0);
    if (!(rows >= 1 && rows <= 240) || std::floor(rows) != rows) return {};
    const int count = int(rows);
    constexpr int channels = int(sizeof(bindings)/sizeof(*bindings));
    if ((n-1) % (count+1) || n > 1 + (channels+1)*(count+1)) return {};
    auto data = std::make_shared<FieldHistory>();
    data->samples.resize(count);
    for (auto& row : data->samples) row.parameters = seed;
    bool has_video = false;
    for (int pos = 1; pos < n;) {
        const double id = p->get_param_array_double(1,pos++);
        if (!(id >= 0 && id <= channels) || id != std::floor(id)) return {};
        const Binding* binding = id ? &bindings[int(id)-1] : nullptr;
        if (binding) data->animated.push_back(binding->member);
        else has_video = true;
        for (auto& row : data->samples) {
            const double value = p->get_param_array_double(1,pos++);
            if (!std::isfinite(value)) continue;
            if (binding) row.parameters.*(binding->member) = clamp_f(float(value),binding->low,binding->high);
            else row.playback = value;
        }
    }
    if (has_video && seed.source == 0 && g_host_version.load() >= kVerParamType &&
        p->get_param_num() > 2 && p->get_param_type && p->get_param_type(2) == PARAM_TYPE::STRING && p->get_param_string) {
        if (auto* path = p->get_param_string(2)) {
            const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, nullptr, 0);
            if (length > 1 && length <= 32768) {
                data->file.resize(length);
                if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, data->file.data(), length))
                    data->file.resize(length - 1);
                else data->file.clear();
            }
        }
        data->track = (std::max)(0,arg_i(p,3,0));
        data->loop = tbl_i(p,0,"history_loop",0) != 0;
        data->raw = tbl_i(p,0,"history_raw",0) != 0;
    }
    return data;
}

void mod_prepare_particles(SCRIPT_MODULE_PARAM* p) {
    VOLFX_MOD_TRY
    VolCommand cmd{};
    cmd.op = VolOp::Particles;
    ParticleParams& q = cmd.particles;

    if (is_param_table(p, 0)) {
        const int engine = tbl_i(p, 0, "field_engine", 0);
        if (engine == 2) {
            auto& a=q.field;
            a.grid_flags=1u | (static_cast<uint32_t>(tbl_i(p,0,"grid_flags",0)) & 14u);
            a.grid_x=static_cast<uint32_t>(clamp_i(tbl_i(p,0,"cols",10),1,64));
            a.grid_y=static_cast<uint32_t>(clamp_i(tbl_i(p,0,"rows",10),1,64));
            a.origin_x=static_cast<float>(clamp_i(tbl_i(p,0,"pad_x",0),0,800));
            a.origin_y=static_cast<float>(clamp_i(tbl_i(p,0,"pad_y",0),0,800));
            a.scale_x=clamp_f(tbl_f(p,0,"scale_x",1),.01f,90.f);
            a.scale_y=clamp_f(tbl_f(p,0,"scale_y",1),0.f,90.f);
            a.binary_alpha=tbl_i(p,0,"binary_alpha",0)!=0;
            a.size=clamp_f(tbl_f(p,0,"size",0),0,100);
            a.opacity=clamp_f(tbl_f(p,0,"opacity",0),0,1);
            a.grid_progress=clamp_f(tbl_f(p,0,"progress",1),0,1);
            a.edge_width=clamp_f(tbl_f(p,0,"edge_width",0),0,40);
            a.grid_line_y=clamp_f(tbl_f(p,0,"edge_height",0),0,40);
            a.grid_diagonal=clamp_f(tbl_f(p,0,"edge_diagonal",0),0,40);
            a.edge_opacity=clamp_f(tbl_f(p,0,"edge_opacity",0),0,1);
            a.face_opacity=clamp_f(tbl_f(p,0,"face_opacity",0),0,1);
            q.width=q.height=0;
            push_enqueued(p,cmd);
            return;
        }
        int sid = tbl_i(p, 0, "sim_id", 1);
        q.sim_id          = (sid != 0) ? static_cast<int64_t>(sid) : 1;
        int cnt = tbl_i(p, 0, "count", static_cast<int>(q.particle_count));
        if (cnt > 0) q.particle_count = static_cast<uint32_t>(clamp_i(cnt, engine == 1 ? 1 : static_cast<int>(kMinParticles), static_cast<int>(active_max_particles())));
        q.blend_mode      = clamp_i(tbl_i(p, 0, "blend_mode", q.blend_mode), 0, 1);
        int sd = tbl_i(p, 0, "seed", static_cast<int>(q.seed));
        if (sd > 0) q.seed = static_cast<uint32_t>(sd);
        float lf = tbl_f(p, 0, "life_sec", 0.0f);
        if (lf > 0.0f) q.life_sec = clamp_f(lf, engine == 1 ? 0.1f : 0.2f, 120.0f);
        q.drag            = clamp_f(tbl_f(p, 0, "drag", q.drag), 0.0f, 10.0f);
        float hi = tbl_f(p, 0, "hdr_intensity", 0.0f);
        if (hi > 0.0f) q.hdr_intensity = clamp_f(hi, 0.0f, 32.0f);
        q.clear_bg            = tbl_i(p, 0, "clear_bg", 1) != 0;
        q.reset               = tbl_i(p, 0, "reset", 0) != 0;
        if (engine != 1) {
            q.emitter_shape   = clamp_i(tbl_i(p, 0, "emitter_shape", q.emitter_shape), 0, 4);
            q.attractor_type  = clamp_i(tbl_i(p, 0, "attractor_type", q.attractor_type), 0, 4);
            q.shape_mode      = clamp_i(tbl_i(p, 0, "shape_mode", q.shape_mode), 0, 3);
            float er = tbl_f(p, 0, "emit_radius", 0.0f);
            if (er > 0.0f) q.emit_radius = clamp_f(er, 0.05f, 30.0f);
            float sp = tbl_f(p, 0, "init_speed", -1.0f);
            if (sp >= 0.0f) q.init_speed = clamp_f(sp, 0.0f, 30.0f);
            q.curl_strength   = clamp_f(tbl_f(p, 0, "curl_strength", q.curl_strength), -50.0f, 50.0f);
            float cf = tbl_f(p, 0, "curl_freq", 0.0f);
            if (cf > 0.0f) q.curl_freq = clamp_f(cf, 0.01f, 20.0f);
            q.attractor_force = clamp_f(tbl_f(p, 0, "attractor_force", q.attractor_force), -20.0f, 20.0f);
            q.gravity         = clamp_f(tbl_f(p, 0, "gravity", q.gravity), -50.0f, 50.0f);
            q.vortex_strength = clamp_f(tbl_f(p, 0, "vortex_strength", q.vortex_strength), -50.0f, 50.0f);
            float ps = tbl_f(p, 0, "particle_size", 0.0f);
            if (ps > 0.0f) q.particle_size = clamp_f(ps, 0.002f, 2.0f);
            tbl_color(p, 0, "col_a", q.col_a);
            tbl_color(p, 0, "col_b", q.col_b);
            float explicit_dt = tbl_f(p, 0, "dt", 0.0f);
            if (explicit_dt > 0.0f) {
                q.dt = clamp_f(explicit_dt, 0.001f, 0.5f);
                q.dt_explicit = true;
            }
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
            q.width               = clamp_i(tbl_i(p, 0, "width", 0), 0, 4096);
            q.height              = clamp_i(tbl_i(p, 0, "height", 0), 0, 4096);
        } else {
            q.use_depth_collision = false;
            auto f = [p](const char* key, float lo, float hi, float def = 0.f) {
                return clamp_f(tbl_f(p, 0, key, def), lo, hi);
            };
            ParticleField& a = q.field;
            a.count = q.particle_count;
            a.seed = q.seed;
            a.source = static_cast<uint32_t>(clamp_i(tbl_i(p,0,"source",0),0,7));
            a.sprite = static_cast<uint32_t>(clamp_i(tbl_i(p,0,"sprite",0),0,3));
            a.influence = static_cast<uint32_t>(clamp_i(tbl_i(p,0,"ef_kind",0),0,8));
            if (a.influence) {
                auto xyz = [&](float (&dst)[4], const char* x, const char* y, const char* z) {
                    dst[0]=f(x,-2e6f,2e6f); dst[1]=f(y,-2e6f,2e6f); dst[2]=f(z,-2e6f,2e6f);
                };
                xyz(a.field_a,"ef_ax","ef_ay","ef_az");
                xyz(a.field_b,"ef_bx","ef_by","ef_bz");
                xyz(a.field_world,"ef_ox","ef_oy","ef_oz");
                a.field_a[3]=f("ef_radius",1,4000,260);
                a.field_b[3]=f("ef_fade",1,3000,120);
                a.field_world[3]=f("ef_flags",0,3);
                auto& size=a.field_extent;
                size[0]=f("ef_hx",1,4000,220); size[1]=f("ef_hy",1,4000,100);
                size[2]=f("ef_hz",1,4000,120); size[3]=f("ef_tube",1,2000,60);
                auto& shift=a.field_shift;
                shift[0]=f("ef_dx",-1000,1000); shift[1]=f("ef_dy",-1000,1000);
                shift[2]=f("ef_dz",-1000,1000); shift[3]=f("ef_strength",-5,5,1);
                auto& response=a.field_response;
                response[0]=f("ef_scale",-1,3,.65f); response[1]=f("ef_alpha",-1,1,-.3f);
                response[2]=f("ef_mix",0,3,1); response[3]=f("ef_geom",0,3);
                auto& wave=a.field_wave;
                wave[0]=f("ef_wave",0,20); wave[1]=f("ef_wspd",-10,10);
                wave[2]=f("ef_angle",-1440,1440); wave[3]=f("ef_arc",1,360,55);
                auto& noise=a.field_noise;
                noise[0]=f("ef_nfrq",.001f,.08f,.008f); noise[1]=f("ef_nspd",-5,5);
                noise[2]=f("ef_seed",0,1e6f); noise[3]=f("ef_clock",-1e6f,1e6f);
            }
            a.child_motion = static_cast<uint32_t>(clamp_i(tbl_i(p,0,"child_motion",0),0,15));
            a.extra_motion = static_cast<uint32_t>(clamp_i(tbl_i(p,0,"extra_motion",0),0,4));
            a.child_amplitude = f("child_amplitude",0,200,40);
            a.child_frequency = f("child_frequency",.5f,30,6);
            a.time = f("time",0,1e6f);
            a.lifetime = q.life_sec;
            a.rate = f("rate",0,1048576);
            a.batch = f("batch",1,24,1);
            a.stagger = f("stagger",0,20);
            a.radius = f("radius",0,8192);
            a.speed = f("speed",0,10000);
            a.accel = f("accel",-5000,5000);
            a.direction = f("direction",-7,7);
            a.spread = f("spread",0,7);
            a.jitter_speed = f("jitter_speed",0,1);
            a.jitter_life = f("jitter_life",0,1);
            a.jitter_size = f("jitter_size",0,1);
            a.jitter_alpha = f("jitter_alpha",0,1);
            a.jitter_rot = f("jitter_rot",0,1);
            a.jitter_gravity = f("jitter_gravity",0,1);
            a.jitter_wind = f("jitter_wind",0,1);
            a.opacity = f("opacity",0,1,1);
            a.wind = f("wind",-5000,5000);
            a.gravity = f("gravity",-5000,5000);
            a.drag = q.drag;
            a.vortex = f("vortex",-20,20);
            a.turbulence = f("turbulence",0,5000);
            a.frequency = f("frequency",0.01f,30,1);
            a.attraction = f("attraction",0,30);
            a.depth = f("depth",0,8192);
            a.origin_x = f("origin_x",-8192,8192);
            a.origin_y = f("origin_y",-8192,8192);
            a.target_x = f("target_x",-8192,8192);
            a.target_y = f("target_y",-8192,8192);
            a.size = f("size",0.25f,256,2);
            a.end_size = f("end_size",0,4,1);
            a.fade_in = f("fade_in",0,1);
            a.fade_out = f("fade_out",0,1);
            hex_to_linear_rgb(tbl_i(p,0,"col_a",0),a.rgb_a);
            hex_to_linear_rgb(tbl_i(p,0,"col_b",0),a.rgb_b);
            hex_to_linear_rgb(0xffffff, a.rgb_mid);
            tbl_color(p, 0, "col_mid", a.rgb_mid);
            a.middle_size = f("middle_size",0,4,1);
            a.life_curve = static_cast<uint32_t>(clamp_i(tbl_i(p,0,"life_curve",0),0,3));
            a.material_mode = static_cast<uint32_t>(clamp_i(tbl_i(p,0,"material_mode",1),0,1));
            a.sample_tint = f("sample_tint",0,1);
            a.metallic = f("metallic",0,1);
            a.gain = q.hdr_intensity;
            a.release = f("release",0,1,1);
            a.threshold = f("threshold",0,1);
            a.luma_z = f("luma_z",-4096,4096);
            a.edge_width = f("edge_width",0,12);
            a.edge_opacity = f("edge_opacity",0,1);
            a.reach = f("reach",1,4096);
            a.net_feather = f("net_feather",0,1,.45f);
            if (a.net_feather <= 0) a.net_feather = .45f;
            a.net_guard = f("net_guard",0,1);
            a.net_x = f("net_x",-16384,16384);
            a.net_y = f("net_y",-16384,16384);
            a.net_inv_rx = 2.f / f("net_w",1,32768,480);
            a.net_inv_ry = 2.f / f("net_h",1,32768,160);
            a.face_opacity = f("face_opacity",0,1);
            a.specular = f("specular",0,2);
            a.rotation = f("rotation",-64,64);
            a.sorted = q.blend_mode == 1;
            a.grid_x = static_cast<uint32_t>(clamp_i(tbl_i(p,0,"cells",48),4,128));
            a.points = tbl_i(p,0,"points",1) != 0;
            a.graph = (a.edge_opacity > 0 && a.edge_width > 0) || a.face_opacity > 0;
            a.sampling = static_cast<uint32_t>(clamp_i(tbl_i(p,0,"sampling",0),0,2));
            a.grid_y = static_cast<uint32_t>(clamp_i(tbl_i(p,0,"rows",0),0,128));
            a.sample_columns = static_cast<uint32_t>(clamp_i(tbl_i(p,0,"sample_columns",0),0,4096));
            a.scale_x = f("scale_x",0,8);
            a.scale_y = f("scale_y",0,8);
            if (a.scale_x == 0) a.scale_x = 1;
            if (a.scale_y == 0) a.scale_y = 1;
            a.luma_size = f("luma_size",-1,1);
            a.binary_alpha = tbl_i(p,0,"binary_alpha",0) != 0;
            a.depth_mode = static_cast<uint32_t>(clamp_i(tbl_i(p,0,"occlusion",0),0,3));
            a.plane_depth = f("plane_depth",0,250);
            a.units_per_pixel = f("units_per_pixel",0,1);
            a.depth_bias = f("depth_bias",-10,10);
            a.softness = f("depth_softness",0,20);
            a.reflection = static_cast<uint32_t>(clamp_i(tbl_i(p,0,"reflection",0),0,2));
            a.reflectivity = f("reflectivity",0,1);
            a.roughness = f("roughness",0,1);
            // The GPU consumes only xyz of the view basis. Keep the material's
            // lifetime endpoints in the three padding lanes across all views.
            const bool animate = tbl_i(p,0,"material_over_life",0) != 0;
            a.basis[0][3] = animate ? f("reflectivity_end",0,1,a.reflectivity) : a.reflectivity;
            a.basis[1][3] = animate ? f("roughness_end",0,1,a.roughness) : a.roughness;
            a.basis[2][3] = animate ? f("metallic_end",0,1,a.metallic) : a.metallic;
            a.yaw = f("env_yaw",-7,7);
            a.collision_steps = static_cast<uint32_t>(clamp_i(tbl_i(p,0,"collision_steps",0),0,8));
            a.radius_px = f("collision_radius",.25f,128);
            a.restitution = f("restitution",0,1);
            a.friction = f("friction",0,1);
            a.pair_mode = static_cast<uint32_t>(clamp_i(tbl_i(p,0,"pair_mode",0),0,7));
            if (a.pair_mode >= 2) {
                a.pair_range = f("pair_range",2,64,16);
                a.pair_pull = f("pair_pull",0,5000,600);
                a.pair_push = f("pair_push",0,5000,900);
                a.collision_steps = (std::max)(1u, a.collision_steps);
            }
            const float step = tbl_f(p, 0, "collision_dt", 0.f);
            a.step_sec = step > 0.f ? clamp_f(step, 1.f / 2000.f, 1.f) :
                1.f / (60.f * (std::max)(1u, a.collision_steps));
            a.focus_z = f("focus_z",-8192,8192);
            a.lens_blur = f("lens_blur",0,64);
            if (a.collision_steps) q.history = read_history(p, a);
            // Parse optional 65-sample GPU lifecycle LUT ("r,g,b,size,alpha,speed;..." in sRGB 0..1)
            if (p->get_param_table_string) {
                if (const char* lut_str = p->get_param_table_string(0, "life_lut"); lut_str && lut_str[0]) {
                    auto lut = std::make_shared<FieldLifeLut>();
                    const char* cur = lut_str;
                    int parsed = 0;
                    float cum_sp = 0.0f;
                    constexpr float du = 1.0f / 64.0f;
                    for (int i = 0; i < 65; ++i) {
                        float vals[6] = { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f };
                        bool row_ok = true;
                        for (int c = 0; c < 6; ++c) {
                            while (*cur == ' ' || *cur == ',' || *cur == ';') ++cur;
                            if (!*cur) { row_ok = false; break; }
                            char* endp = nullptr;
                            float v = std::strtof(cur, &endp);
                            if (endp == cur || !std::isfinite(v)) { row_ok = false; break; }
                            vals[c] = v;
                            cur = endp;
                        }
                        if (!row_ok) break;
                        lut->rgb_size[i][0] = srgb_to_linear(clamp_f(vals[0], 0.0f, 1.0f));
                        lut->rgb_size[i][1] = srgb_to_linear(clamp_f(vals[1], 0.0f, 1.0f));
                        lut->rgb_size[i][2] = srgb_to_linear(clamp_f(vals[2], 0.0f, 1.0f));
                        lut->rgb_size[i][3] = clamp_f(vals[3], 0.0f, 16.0f);
                        const float sp = clamp_f(vals[5], 0.0f, 16.0f);
                        if (i > 0) {
                            cum_sp += 0.5f * (lut->alpha_speed[i - 1][1] + sp) * du;
                        }
                        lut->alpha_speed[i][0] = clamp_f(vals[4], 0.0f, 1.0f);
                        lut->alpha_speed[i][1] = sp;
                        lut->alpha_speed[i][2] = cum_sp;
                        lut->alpha_speed[i][3] = 0.0f;
                        ++parsed;
                    }
                    if (parsed == 65) {
                        // Keep the six-column life_lut wire format. Spin is integrated
                        // in radians over normalized age and scaled by each lifespan.
                        if (const char* spin = p->get_param_table_string(0, "life_roll"); spin && *spin) {
                            float roll[65];
                            bool valid = true;
                            for (int i = 0; i < 65; ++i) {
                                char* endp = nullptr;
                                const float v = std::strtof(spin, &endp);
                                if (endp == spin || !std::isfinite(v) || *endp != (i < 64 ? ',' : '\0')) {
                                    valid = false;
                                    break;
                                }
                                roll[i] = clamp_f(v, -32.0f, 32.0f);
                                spin = endp + (i < 64 ? 1 : 0);
                            }
                            if (valid) {
                                for (int i = 0; i < 65; ++i) lut->alpha_speed[i][3] = roll[i];
                            }
                        }
                        q.life_lut = std::move(lut);
                        a.use_life_lut = 1u;
                    }
                }
            }
            // Optional post-copy canvas expansion (never pre-reallocates before reading source).
            q.width  = clamp_i(tbl_i(p, 0, "canvas_w", 0), 0, 4096);
            q.height = clamp_i(tbl_i(p, 0, "canvas_h", 0), 0, 4096);
        }
    } else {
        q.sim_id          = static_cast<int64_t>(arg_i(p, 0, 1));
        q.particle_count  = static_cast<uint32_t>(clamp_i(arg_i(p, 1, static_cast<int>(q.particle_count)), static_cast<int>(kMinParticles), static_cast<int>(active_max_particles())));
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
        c.source_mode = clamp_i(tbl_i(p,0,"source_mode",0),0,3);
        c.use_ext_depth = tbl_i(p,0,"use_ext_depth",0)!=0;
        c.composite_src   = tbl_i(p, 0, "composite_src", 0) != 0;
        tbl_color(p, 0, "sun_color", c.sun_rgb);
        tbl_color(p, 0, "sky_color", c.sky_rgb);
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
        c.source_mode = clamp_i(arg_i(p,18,0),0,3);
        c.use_ext_depth = arg_b(p,19,false);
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
            tbl_color(p, 0, "light_color", f.light_rgb);
            f.turbulence       = clamp_f(tbl_f(p, 0, "turbulence", f.turbulence), 0.0f, 2.0f);
            f.march_steps      = clamp_i(tbl_i(p, 0, "march_steps", f.march_steps), 16, 64);
            f.tonemap_mode     = clamp_i(tbl_i(p, 0, "tonemap_mode", f.tonemap_mode), 0, 3);
            f.source_mode = clamp_i(tbl_i(p,0,"source_mode",0),0,3);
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
            f.source_mode = clamp_i(arg_i(p,19,0),0,3);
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
            f.source_mode = clamp_i(tbl_i(p,0,"source_mode",0),0,3);
            f.use_ext_depth = tbl_i(p,0,"use_ext_depth",0)!=0;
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
            f.source_mode = clamp_i(arg_i(p,19,0),0,3);
            f.use_ext_depth = arg_b(p,16,false);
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
        tbl_color(p, 0, "col_a", m.col_a);
        tbl_color(p, 0, "col_b", m.col_b);
        float explicit_dt = tbl_f(p, 0, "dt", 0.0f);
        if (explicit_dt > 0.0f) {
            m.dt = clamp_f(explicit_dt, 0.001f, 0.5f);
            m.dt_explicit = true;
        }
        int sd = tbl_i(p, 0, "seed", static_cast<int>(m.seed));
        if (sd > 0) m.seed = static_cast<uint32_t>(sd);
        m.tonemap_mode    = clamp_i(tbl_i(p, 0, "tonemap_mode", m.tonemap_mode), 0, 3);
        m.source_follow = clamp_f(tbl_f(p,0,"source_follow",0.f),0.f,1.f);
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
        m.source_follow = clamp_f(arg_f(p,21,0.f),0.f,1.f);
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
        "has_half_res_clouds",
        "has_particle_field",
        "has_getcolor_grid",
        "has_field_animation",
        "has_spatial_effector",
        "has_lifetime_spin",
        "has_particle_pair_forces",
        "has_network_clearance"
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
        1,
        host_v >= kVerParamType ? 1 : 0,
        host_v >= kVerParamType ? 1 : 0,
        host_v >= kVerParamType ? 1 : 0,
        host_v >= kVerParamType ? 1 : 0,
        host_v >= kVerParamType ? 1 : 0,
        host_v >= kVerParamType ? 1 : 0,
        host_v >= kVerParamType ? 1 : 0
    };
    static_assert(sizeof(vals)/sizeof(*vals) == sizeof(kKeys)/sizeof(*kKeys));
    p->push_result_table_int(kKeys, vals, static_cast<int>(sizeof(vals) / sizeof(vals[0])));
    VOLFX_MOD_CATCH(p)
}

SCRIPT_MODULE_FUNCTION g_volfx_mod_functions[] = {
    { L"dispatch_status", &aul2_dispatch::query },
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
