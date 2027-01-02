#include "common_mesh3d.hpp"
#include "../../PublicSDK/aul2_dispatch.hpp"
#include "../../PublicSDK/aul2_params.hpp"
#include "scene_types.hpp"
#include "gpu_renderer.hpp"
#include "mesh_loaders.hpp"
#include "camera_view.hpp"

// Script Module Bridge ("Mesh3D")
// STRICT SAFETY INVARIANT:
//   ZERO ID3D11Device / ID3D11DeviceContext calls anywhere in this file!
//   Every function strictly runs CPU-side validation, CPU mesh preloading, or enqueues
//   a RenderRequest into RenderCommandQueue and returns a generational 31-bit integer token.

namespace mesh3d {

namespace {

using Args = aul2_params::Arguments<g_host_version, kVerParamType>;

bool is_param_table(SCRIPT_MODULE_PARAM* p, int idx) noexcept {
    return Args::table(p,idx,true);
}

bool has_table_str(SCRIPT_MODULE_PARAM* p, int idx, const char* key, std::string& out) {
    if (!p || !p->get_param_table_string) return false;
    LPCSTR s = p->get_param_table_string(idx, key);
    if (!s || s[0] == '\0') return false;
    out = s;
    return true;
}

float tbl_f_default(SCRIPT_MODULE_PARAM* p, int idx, const char* key, float def) noexcept {
    return aul2_params::number(p, idx, key, def);
}

float tbl_f_any(SCRIPT_MODULE_PARAM* p, int idx, const char* key, float def) noexcept {
    return aul2_params::table_float(p, idx, key, def);
}

int tbl_i_any(SCRIPT_MODULE_PARAM* p, int idx, const char* key, int def) noexcept {
    return aul2_params::table_int(p, idx, key, def);
}

bool tbl_b_opt(SCRIPT_MODULE_PARAM* p, int idx, const char* key, bool def) noexcept {
    return aul2_params::table_bool(p, idx, key, def);
}

bool tbl_has_flag(SCRIPT_MODULE_PARAM* p, int idx, const char* key) noexcept {
    return tbl_b_opt(p, idx, key, false) || tbl_f_any(p, idx, key, 0.0f) == 1.0f;
}

void unpack_hex_rgb(int hex, float rgb[3]) noexcept {
    rgb[0] = static_cast<float>((hex >> 16) & 0xFF) / 255.0f;
    rgb[1] = static_cast<float>((hex >>  8) & 0xFF) / 255.0f;
    rgb[2] = static_cast<float>( hex        & 0xFF) / 255.0f;
}

// Lua owns the arguments only for this call. Copy validated arrays into the
// same command as their camera and material so nested renders cannot mix them.
std::shared_ptr<CpuModelData> script_geometry(SCRIPT_MODULE_PARAM* p) {
    if (!p->get_param_num || p->get_param_num()<3 || !p->get_param_array_num ||
        !p->get_param_array_double || !p->get_param_array_int) return {};
    const int nv=p->get_param_array_num(1), ni=p->get_param_array_num(2);
    if (nv<9 || nv%3 || nv>3000000 || ni<3 || ni%3 || ni>3000000) return {};
    const int groups=p->get_param_num()>3 ? p->get_param_array_num(3) : 0;
    if (groups && groups!=ni/3) return {};
    auto data=std::make_shared<CpuModelData>();
    data->vertices.resize(nv/3);
    for (int i=0; i<nv; ++i) {
        const double v=p->get_param_array_double(1,i);
        if (!std::isfinite(v) || std::abs(v)>1e6) return {};
        data->vertices[i/3].pos[i%3]=float(v);
    }
    data->indices.reserve(ni);
    for (int i=0; i<ni; ++i) {
        const int idx=p->get_param_array_int(2,i);
        if (idx<0 || idx>=nv/3) return {};
        data->indices.push_back(uint32_t(idx));
    }
    if (groups) {
        const int colors[]={tbl_i_any(p,0,"albedo_hex",0xffffff),tbl_i_any(p,0,"facet2",0xffffff),
                            tbl_i_any(p,0,"facet3",0xffffff)};
        auto base=std::move(data->vertices);
        data->vertices.resize(ni);
        for (int t=0;t<groups;++t) {
            const int g=clamp_i(p->get_param_array_int(3,t),1,3);
            // Vertex color is sRGB. The material shader decodes it once.
            const uint32_t rgb=static_cast<uint32_t>(colors[g-1]);
            const auto tint=((rgb>>16)&255u)|(rgb&0xff00u)|((rgb&255u)<<16)|0xff000000u;
            for (int j=t*3; j<t*3+3; ++j) {
                data->vertices[j]=base[data->indices[j]];
                data->vertices[j].color_rgba8=tint;
                data->indices[j]=uint32_t(j);
            }
        }
    }
    auto& material=data->materials.emplace_back();
    material.double_sided=true;
    unpack_hex_rgb(tbl_i_any(p,0,"emit_hex",0),material.emissive);
    data->submeshes.push_back({0,uint32_t(ni),0,-1});
    finalize_model_geometry(*data,true,true);
    return data->valid ? data : nullptr;
}

void prepare_request(SCRIPT_MODULE_PARAM* p, bool geometry) {
    S3D_MOD_TRY
    if (!g_cmd_queue) {
        if (p && p->set_error) p->set_error("Mesh3D: plugin not initialized");
        return;
    }

    RenderRequest req{};
    if (is_param_table(p, 0)) {
        int w = tbl_i_any(p, 0, "width", 0);
        int h = tbl_i_any(p, 0, "height", 0);
        if (w > 0) req.width  = clamp_i(w, 64, static_cast<int>(kMaxCanvasDim));
        if (h > 0) req.height = clamp_i(h, 64, static_cast<int>(kMaxCanvasDim));

        int mt = tbl_i_any(p, 0, "model_type", 0);
        req.model_type = static_cast<ProceduralMeshType>(clamp_i(mt, 0, 5));

        std::string mpath;
        if (has_table_str(p, 0, "model_path", mpath)) {
            req.model_path = utf8_to_wide(mpath);
            req.model_type = ProceduralMeshType::External;
        }
        std::string vmd_path;
        if (has_table_str(p, 0, "motion_path", vmd_path)) {
            req.motion_path = utf8_to_wide(vmd_path);
        }
        std::string hdri_path;
        if (has_table_str(p, 0, "hdri_path", hdri_path)) {
            req.hdri_path = utf8_to_wide(hdri_path);
        }

        int no_norm = tbl_i_any(p, 0, "no_normalize", 0);
        req.auto_normalize = (no_norm == 0);
        req.exact_oit = tbl_b_opt(p, 0, "exact_oit", false);
        req.weighted_oit = tbl_b_opt(p, 0, "weighted_oit", false);
        req.sort_transparent = tbl_b_opt(p, 0, "sort_transparent", false);
        req.ground_plane   = tbl_b_opt(p, 0, "ground_plane", true);
        req.shadow_catcher = tbl_b_opt(p, 0, "shadow_catcher", false);
        req.shadow_catcher_opacity = clamp_f(tbl_f_default(p, 0, "shadow_catcher_opacity", 0.78f), 0.0f, 1.0f);
        float gy = tbl_f_any(p, 0, "ground_y", -1.35f);
        if (gy != 0.0f || tbl_has_flag(p, 0, "has_ground_y")) req.ground_y = clamp_f(gy, -50.0f, 50.0f);

        req.shading_mode = clamp_i(tbl_i_any(p, 0, "shading_mode", 0), 0, 6);

        req.tx    = clamp_f(tbl_f_any(p, 0, "tx", 0.0f), -100.0f, 100.0f);
        req.ty    = clamp_f(tbl_f_any(p, 0, "ty", 0.0f), -100.0f, 100.0f);
        req.tz    = clamp_f(tbl_f_any(p, 0, "tz", 0.0f), -100.0f, 100.0f);
        req.rx    = clamp_f(tbl_f_any(p, 0, "rx", 0.0f), -3600.0f, 3600.0f);
        req.ry    = clamp_f(tbl_f_any(p, 0, "ry", 0.0f), -3600.0f, 3600.0f);
        req.rz    = clamp_f(tbl_f_any(p, 0, "rz", 0.0f), -3600.0f, 3600.0f);
        req.scale = clamp_f(tbl_f_default(p, 0, "scale", 1.0f), 0.01f, 50.0f);

        req.anim_time    = tbl_f_any(p, 0, "anim_time", 0.0f);
        req.anim_clip    = (std::max)(0, tbl_i_any(p, 0, "anim_clip", 0));
        req.dq_twist     = clamp_f(tbl_f_any(p, 0, "dq_twist", 0.0f), -360.0f, 360.0f);
        req.morph_index  = (std::max)(0, tbl_i_any(p, 0, "morph_index", 0));
        req.morph_weight = clamp_f(tbl_f_any(p, 0, "morph_weight", 0.0f), 0.0f, 1.0f);

        req.host_mesh = tbl_b_opt(p, 0, "host_mesh", false);
        req.editor_roll_deg = tbl_f_any(p, 0, "editor_roll", 0);
        req.sync_au2_camera = tbl_b_opt(p, 0, "sync_camera", false);
        req.au2_cam_scale   = clamp_f(tbl_f_default(p, 0, "cam_scale", 256.0f), 16.0f, 4096.0f);
        req.cam_yaw_deg     = tbl_f_any(p, 0, "cam_yaw", 25.0f);
        req.cam_pitch_deg   = clamp_f(tbl_f_any(p, 0, "cam_pitch", 18.0f), -88.0f, 88.0f);
        req.cam_dist        = clamp_f(tbl_f_default(p, 0, "cam_dist", 4.2f), 0.25f, 100.0f);
        req.cam_fov_deg     = clamp_f(tbl_f_default(p, 0, "cam_fov", 45.0f), 10.0f, 130.0f);
        if (tbl_b_opt(p, 0, "use_explicit_cam", false)) {
            req.use_explicit_cam = true;
            req.cam_pos[0]    = tbl_f_any(p, 0, "cam_x", 0.0f);
            req.cam_pos[1]    = tbl_f_any(p, 0, "cam_y", 1.2f);
            req.cam_pos[2]    = tbl_f_any(p, 0, "cam_z", 4.2f);
            req.cam_target[0] = tbl_f_any(p, 0, "target_x", 0.0f);
            req.cam_target[1] = tbl_f_any(p, 0, "target_y", 0.0f);
            req.cam_target[2] = tbl_f_any(p, 0, "target_z", 0.0f);
            req.cam_roll_deg  = tbl_f_any(p, 0, "cam_roll", 0.0f);
        }

        req.script_camera = req.use_explicit_cam && tbl_b_opt(p,0,"script_camera",false);
        if (req.script_camera) {
            req.focal_px=clamp_f(tbl_f_any(p,0,"focal_px",0),0,1e6f);
            if (tbl_b_opt(p,0,"camera_in_pixels",false)) {
                req.set_host_view(req.cam_pos[0],req.cam_pos[1],req.cam_pos[2],
                                  req.cam_target[0],req.cam_target[1],req.cam_target[2]);
                req.cam_roll_deg=camera::host_roll(req.camera_pixels,req.cam_roll_deg,
                    tbl_f_any(p,0,"cam_ux",0),tbl_f_any(p,0,"cam_uy",-1),tbl_f_any(p,0,"cam_uz",0));
            }
        }
        req.override_material = (req.model_type != ProceduralMeshType::External) || tbl_b_opt(p, 0, "override_material", false);
        int ahex = tbl_i_any(p, 0, "albedo_hex", -1);
        if (ahex > 0 || (ahex == 0 && tbl_has_flag(p, 0, "has_albedo_hex"))) {
            unpack_hex_rgb(ahex, req.albedo_rgb);
        } else {
            float ar = tbl_f_any(p, 0, "albedo_r", 0.0f);
            float ag = tbl_f_any(p, 0, "albedo_g", 0.0f);
            float ab = tbl_f_any(p, 0, "albedo_b", 0.0f);
            const bool has_rgb = tbl_has_flag(p, 0, "has_albedo") ||
                                 tbl_has_flag(p, 0, "has_albedo_r") ||
                                 tbl_has_flag(p, 0, "has_albedo_g") ||
                                 tbl_has_flag(p, 0, "has_albedo_b");
            if (ar > 0.0f || ag > 0.0f || ab > 0.0f || has_rgb) {
                req.albedo_rgb[0] = clamp_f(ar, 0.0f, 1.0f);
                req.albedo_rgb[1] = clamp_f(ag, 0.0f, 1.0f);
                req.albedo_rgb[2] = clamp_f(ab, 0.0f, 1.0f);
            }
        }
        req.opacity             = clamp_f(tbl_f_default(p, 0, "opacity", 1.0f), 0.0f, 1.0f);
        req.metallic            = clamp_f(tbl_f_any(p, 0, "metallic", 0.85f), 0.0f, 1.0f);
        req.roughness           = clamp_f(tbl_f_default(p, 0, "roughness", 0.22f), 0.045f, 1.0f);
        req.anisotropy          = clamp_f(tbl_f_any(p, 0, "anisotropy", 0.0f), -0.95f, 0.95f);
        req.clearcoat           = clamp_f(tbl_f_any(p, 0, "clearcoat", 0.0f), 0.0f, 1.0f);
        req.clearcoat_roughness = clamp_f(tbl_f_default(p, 0, "clearcoat_roughness", 0.12f), 0.045f, 1.0f);
        req.iridescence         = clamp_f(tbl_f_any(p, 0, "iridescence", 0.0f), 0.0f, 1.0f);
        req.film_thickness_nm   = clamp_f(tbl_f_default(p, 0, "film_nm", 480.0f), 100.0f, 1200.0f);
        req.iridescence_ior     = clamp_f(tbl_f_default(p, 0, "iridescence_ior", 1.30f), 1.05f, 2.5f);
        req.normal_strength     = clamp_f(tbl_f_default(p, 0, "normal_strength", 1.0f), 0.0f, 3.0f);
        req.emissive_boost      = clamp_f(tbl_f_default(p, 0, "emissive_boost", 1.0f), 0.0f, 16.0f);

        req.key_azim_deg   = tbl_f_any(p, 0, "key_azim", 42.0f);
        req.key_elev_deg   = clamp_f(tbl_f_default(p, 0, "key_elev", 42.0f), geometry ? -89.f : -45.f, 89.0f);
        // Allow explicit key_intensity == 0 when key_off is set or value is strictly negative
        if (tbl_b_opt(p, 0, "key_off", false)) {
            req.key_intensity = 0.0f;
        } else {
            float ki = tbl_f_any(p, 0, "key_intensity", -1.0f);
            req.key_intensity = (ki > 0.0f) ? clamp_f(ki, 0.0f, 32.0f) : ((ki < 0.0f) ? 3.8f : 0.0f);
            // Preserve legacy behavior: omitted table key returns 0.0 in AviUtl2 mock/host; check if key_intensity was omitted by checking rim/ibl
            if (ki == 0.0f && !tbl_has_flag(p, 0, "has_key_intensity") && !tbl_b_opt(p, 0, "ibl_only", false)) {
                // Check if caller passed key_intensity=0 explicitly via ibl_intensity>0 & rim_intensity==0? Keep safe default if neither set
                req.key_intensity = (tbl_f_any(p, 0, "key_elev", 0.0f) == 0.0f && tbl_f_any(p, 0, "ibl_intensity", 0.0f) > 0.0f) ? 0.0f : 3.8f;
            }
        }
        int khex = tbl_i_any(p, 0, "key_hex", 0);
        if (khex > 0 || (khex == 0 && tbl_has_flag(p, 0, "has_key_hex"))) unpack_hex_rgb(khex, req.key_rgb);

        req.rim_intensity  = clamp_f(tbl_f_any(p, 0, "rim_intensity", 0.0f), 0.0f, 32.0f);
        int rhex = tbl_i_any(p, 0, "rim_hex", 0);
        if (rhex > 0 || (rhex == 0 && tbl_has_flag(p, 0, "has_rim_hex"))) unpack_hex_rgb(rhex, req.rim_rgb);

        req.spot_enable    = tbl_b_opt(p, 0, "spot_enable", false);
        req.spot_intensity = clamp_f(tbl_f_default(p, 0, "spot_intensity", 4.0f), 0.0f, 32.0f);
        req.ibl_intensity  = clamp_f(tbl_f_default(p, 0, "ibl_intensity", 0.85f), 0.0f, 16.0f);
        req.ibl_rot_deg    = tbl_f_any(p, 0, "ibl_rot", 0.0f);

        req.cast_shadows    = tbl_b_opt(p, 0, "cast_shadows", true);
        req.shadow_bias     = clamp_f(tbl_f_default(p, 0, "shadow_bias", 0.0015f), 0.0001f, 0.05f);
        req.shadow_softness = clamp_f(tbl_f_default(p, 0, "shadow_softness", 0.015f), 0.001f, 0.08f);
        req.ao_strength     = clamp_f(tbl_f_any(p, 0, "ao_strength", 0.0f), 0.0f, 2.0f);
        req.ao_radius       = clamp_f(tbl_f_default(p, 0, "ao_radius", 0.45f), 0.05f, 4.0f);
        req.tonemap_mode    = clamp_i(tbl_i_any(p, 0, "tonemap", 2), 0, 4);
        req.agx_punchy      = clamp_f(tbl_f_any(p, 0, "agx_punchy", 0.f), 0.f, 1.f);
        req.opaque_background = !req.host_mesh && tbl_b_opt(p,0,"opaque_background",false);
        req.exposure_ev     = clamp_f(tbl_f_any(p, 0, "exposure_ev", 0.0f), -10.0f, 10.0f);
    }

    if (geometry) {
        req.sheen=clamp_f(tbl_f_any(p,0,"sheen",0),0.f,1.f);
        req.bump=clamp_f(tbl_f_any(p,0,"bump",0),0.f,3.f);
        if (tbl_i_any(p,0,"pose",0)==1) {
            const char* keys[]={"qx","qy","qz","qw"};
            float norm=0;
            for (int i=0;i<4;++i) {
                const float v=tbl_f_any(p,0,keys[i],0);
                req.script_rotation[i]=v;
                norm+=v*v;
            }
            if (!std::isfinite(norm) || std::abs(norm-1.f)>.001f) {
                if (p->push_result_int) p->push_result_int(0);
                return;
            }
            const auto inv=1.f/std::sqrt(norm);
            for (float& value:req.script_rotation) value*=inv;
            req.script_scale[0]=clamp_f(tbl_f_default(p,0,"sx",1.f),.01f,10.f);
            req.script_scale[1]=clamp_f(tbl_f_default(p,0,"sy",1.f),.01f,10.f);
            req.script_scale[2]=clamp_f(tbl_f_default(p,0,"sz",1.f),.01f,10.f);
        }
        req.script_mesh=script_geometry(p);
        if (!req.script_mesh) { if (p->push_result_int) p->push_result_int(0); return; }
        if (p->get_param_num()>3 && p->get_param_array_num(3)>0)
            for (auto& value:req.albedo_rgb) value=1.f;
        req.auto_normalize=false;
        req.override_material=true;
    }
    int32_t tok = g_cmd_queue->enqueue(std::move(req));
    if (p && p->push_result_int) p->push_result_int(tok);
    S3D_MOD_CATCH(p)
}

void mod_capture_view(SCRIPT_MODULE_PARAM* p) {
    auto* req=camera_query;
    if (!req || !p || !is_param_table(p,0)) return;
    const float distance=tbl_f_any(p,0,"d",0);
    if (!(distance>0 && distance<1e6f)) return;
    req->set_host_view(tbl_f_any(p,0,"x",0),tbl_f_any(p,0,"y",0),tbl_f_any(p,0,"z",0),
                       tbl_f_any(p,0,"tx",0),tbl_f_any(p,0,"ty",0),tbl_f_any(p,0,"tz",0));
    req->cam_roll_deg=camera::host_roll(req->camera_pixels,tbl_f_any(p,0,"rz",0),
        tbl_f_any(p,0,"ux",0),tbl_f_any(p,0,"uy",-1),tbl_f_any(p,0,"uz",0));
    req->focal_px=distance;
    req->script_camera=true;
}

void mod_get_depth_camera(SCRIPT_MODULE_PARAM* p) {
    S3D_MOD_TRY
    if (!g_gpu_renderer || !p || !p->get_param_num || p->get_param_num() < 4 ||
        !p->get_param_double || !p->push_result_table_double) return;
    const double s_id = p->get_param_double(0);
    const double o_fr = p->get_param_double(1);
    const double r_id = p->get_param_double(2);
    const double ref  = p->get_param_double(3);
    if (!std::isfinite(s_id) || !std::isfinite(o_fr) || !std::isfinite(r_id) || !std::isfinite(ref)) return;
    if (std::abs(s_id) > 2147483647.0 || std::abs(o_fr) > 2147483647.0 || std::abs(r_id) > 9.0e18) return;
    Aul2RenderStamp wanted{};
    wanted.scene_id     = static_cast<int32_t>(std::llround(s_id));
    wanted.origin_frame = static_cast<int32_t>(std::llround(o_fr));
    wanted.rendering_id = static_cast<int64_t>(std::llround(r_id));
    wanted.reference    = (ref != 0.0) ? 1u : 0u;
    wanted.valid        = 1u;
    GpuRenderer::DepthCameraView view{};
    if (!g_gpu_renderer->query_depth_camera(wanted, view)) return;
    const double x  =  static_cast<double>(view.eye[0]) * 256.0;
    const double y  = -static_cast<double>(view.eye[1]) * 256.0;
    const double z  = -static_cast<double>(view.eye[2]) * 256.0;
    const double fx =  static_cast<double>(view.forward[0]);
    const double fy = -static_cast<double>(view.forward[1]);
    const double fz = -static_cast<double>(view.forward[2]);
    const double d  =  static_cast<double>(view.focal_px);
    static LPCSTR kKeys[] = {
        "x", "y", "z", "tx", "ty", "tz", "ux", "uy", "uz", "rz", "d", "editing"
    };
    double vals[] = {
        x, y, z,
        x + fx * d, y + fy * d, z + fz * d,
        static_cast<double>(view.up[0]),
        -static_cast<double>(view.up[1]),
        -static_cast<double>(view.up[2]),
        0.0,
        d,
        view.editing ? 1.0 : 0.0
    };
    p->push_result_table_double(kKeys, vals, static_cast<int>(sizeof(vals) / sizeof(vals[0])));
    S3D_MOD_CATCH(p)
}

void mod_get_scene_light(SCRIPT_MODULE_PARAM* p) {
    S3D_MOD_TRY
    if (!g_gpu_renderer || !p || !p->get_param_num || p->get_param_num() < 5 ||
        !p->get_param_double || !p->push_result_table_double) return;
    const double layer_d = p->get_param_double(0);
    const double s_id    = p->get_param_double(1);
    const double o_fr    = p->get_param_double(2);
    const double r_id    = p->get_param_double(3);
    const double ref     = p->get_param_double(4);
    if (!std::isfinite(layer_d) || !std::isfinite(s_id) || !std::isfinite(o_fr) ||
        !std::isfinite(r_id) || !std::isfinite(ref)) return;
    if (std::abs(layer_d) > 2147483647.0 || std::abs(s_id) > 2147483647.0 ||
        std::abs(o_fr) > 2147483647.0 || std::abs(r_id) > 9.0e18) return;
    Aul2RenderStamp wanted{};
    wanted.scene_id     = static_cast<int32_t>(std::llround(s_id));
    wanted.origin_frame = static_cast<int32_t>(std::llround(o_fr));
    wanted.rendering_id = static_cast<int64_t>(std::llround(r_id));
    wanted.reference    = (ref != 0.0) ? 1u : 0u;
    wanted.valid        = 1u;
    GpuRenderer::PublishedSceneLight meta{};
    if (!g_gpu_renderer->query_scene_light(wanted, static_cast<int>(std::llround(layer_d)), meta)) return;
    static LPCSTR kKeys[] = {
        "kind", "x", "y", "z", "tx", "ty", "tz", "r", "g", "b",
        "power", "outer", "feather", "area", "layer"
    };
    double vals[] = {
        static_cast<double>(meta.kind),
        static_cast<double>(meta.pos[0]), static_cast<double>(meta.pos[1]), static_cast<double>(meta.pos[2]),
        static_cast<double>(meta.aim[0]), static_cast<double>(meta.aim[1]), static_cast<double>(meta.aim[2]),
        static_cast<double>(meta.rgb[0]), static_cast<double>(meta.rgb[1]), static_cast<double>(meta.rgb[2]),
        static_cast<double>(meta.power),
        static_cast<double>(meta.outer),
        static_cast<double>(meta.feather),
        static_cast<double>(meta.area),
        static_cast<double>(meta.layer + 1)
    };
    p->push_result_table_double(kKeys, vals, static_cast<int>(sizeof(vals) / sizeof(vals[0])));
    S3D_MOD_CATCH(p)
}

void mod_publish_scene_light(SCRIPT_MODULE_PARAM* p) {
    S3D_MOD_TRY
    bool ok = false;
    if (g_gpu_renderer && p && p->get_param_num && p->get_param_num() >= 1) {
        const int n = p->get_param_num();
        const int slot = Args::integer(p, 0, 0);
        const bool has_tbl = (n >= 2) && Args::table(p, 1, true);
        if (!has_tbl || tbl_b_opt(p, 1, "clear", false)) {
            if (slot == 0) {
                g_gpu_renderer->clear_all_external_lights();
                ok = true;
            } else if (slot >= 1 && slot <= 8) {
                g_gpu_renderer->clear_external_light(slot);
                ok = true;
            }
        } else if (slot >= 1 && slot <= 8) {
            using namespace DirectX;
            const int kind      = clamp_i(tbl_i_any(p, 1, "kind", 0), 0, 3);
            const int type      = (kind == 1) ? 1 : ((kind >= 2) ? 3 : 2);
            const float lx      = clamp_f(tbl_f_any(p, 1, "lx", 0.0f), -1e6f, 1e6f);
            const float ly      = clamp_f(tbl_f_any(p, 1, "ly", 0.0f), -1e6f, 1e6f);
            const float lz      = clamp_f(tbl_f_any(p, 1, "lz", 0.0f), -1e6f, 1e6f);
            const float tx      = clamp_f(tbl_f_any(p, 1, "tx", 0.0f), -1e6f, 1e6f);
            const float ty      = clamp_f(tbl_f_any(p, 1, "ty", 0.0f), -1e6f, 1e6f);
            const float tz      = clamp_f(tbl_f_any(p, 1, "tz", 0.0f), -1e6f, 1e6f);
            const float dx      = clamp_f(tbl_f_any(p, 1, "dx", 0.0f), -1e6f, 1e6f);
            const float dy      = clamp_f(tbl_f_any(p, 1, "dy", 0.0f), -1e6f, 1e6f);
            const float dz      = clamp_f(tbl_f_any(p, 1, "dz", 0.0f), -1e6f, 1e6f);
            float r             = tbl_f_any(p, 1, "r", 0.0f);
            float g             = tbl_f_any(p, 1, "g", 0.0f);
            float b             = tbl_f_any(p, 1, "b", 0.0f);
            const bool has_col  = tbl_has_flag(p, 1, "has_color") ||
                                  tbl_has_flag(p, 1, "has_r") ||
                                  tbl_has_flag(p, 1, "has_g") ||
                                  tbl_has_flag(p, 1, "has_b");
            if (r <= 0.0f && g <= 0.0f && b <= 0.0f && !has_col) {
                r = 1.0f; g = 0.96f; b = 0.88f;
            } else {
                r = clamp_f(r, 0.0f, 1.0f);
                g = clamp_f(g, 0.0f, 1.0f);
                b = clamp_f(b, 0.0f, 1.0f);
            }
            const float intensity = clamp_f(tbl_f_default(p, 1, "intensity", 1.4f), 0.0f, 100.0f);
            const float range     = clamp_f(tbl_f_default(p, 1, "range", 1600.0f), 1.0f, 65536.0f);
            const float cone_deg  = clamp_f(tbl_f_default(p, 1, "cone_deg", 45.0f), 1.0f, 178.0f);
            const float softness  = clamp_f(tbl_f_default(p, 1, "softness", 0.4f), 0.0f, 0.99f);
            const int32_t scene_id = static_cast<int32_t>(tbl_i_any(p, 1, "scene_id", 0));
            const int32_t timeline = static_cast<int32_t>(tbl_i_any(p, 1, "timeline", 0));
            const int32_t layer    = static_cast<int32_t>(tbl_i_any(p, 1, "layer", 0));
            const uint32_t ref_flag = (tbl_i_any(p, 1, "reference", 0) != 0 || tbl_b_opt(p, 1, "reference", false)) ? 1u : 0u;

            const XMVECTOR pos = XMVectorSet(lx, -ly, -lz, 0.0f) / 256.0f;
            const XMVECTOR aim = XMVectorSet(tx, -ty, -tz, 0.0f) / 256.0f;
            XMVECTOR dir = XMVectorSet(0.0f, -1.0f, 0.0f, 0.0f);
            const float d_len_sq = dx * dx + dy * dy + dz * dz;
            if (d_len_sq > 1e-8f) {
                dir = XMVector3Normalize(XMVectorSet(dx, -dy, -dz, 0.0f));
            } else {
                const XMVECTOR diff = aim - pos;
                if (XMVectorGetX(XMVector3LengthSq(diff)) > 1e-8f) {
                    dir = XMVector3Normalize(diff);
                }
            }

            const XMVECTOR rgb_lin = XMColorSRGBToRGB(XMVectorSet(r, g, b, 1.0f));
            const float power         = (type == 1) ? (intensity * 3.0f) : (intensity * 8.0f);
            const float half_cone_deg = clamp_f(cone_deg * 0.5f, 0.5f, 89.0f);
            const float feather_deg   = half_cone_deg * softness;
            const float inner_deg     = (std::max)(0.0f, half_cone_deg - feather_deg);

            auto store = [](float* dst, FXMVECTOR vec, float w) noexcept {
                XMFLOAT3 tmp{};
                XMStoreFloat3(&tmp, vec);
                dst[0] = tmp.x; dst[1] = tmp.y; dst[2] = tmp.z; dst[3] = w;
            };

            SceneLight light{};
            store(light.pos_or_dir_type, (type == 1) ? -dir : pos, static_cast<float>(type));
            store(light.color_range, rgb_lin * power, range / 256.0f);
            store(light.spot_dir_inner, dir, std::cos(XMConvertToRadians(inner_deg)));
            light.spot_outer_flags[0] = std::cos(XMConvertToRadians(half_cone_deg));
            light.spot_outer_flags[1] = 1.0f;

            GpuRenderer::PublishedSceneLight meta{};
            meta.layer   = (layer > 0) ? (layer - 1) : -1;
            meta.kind    = type;
            meta.pos[0]  = lx; meta.pos[1] = ly; meta.pos[2] = lz;
            if (d_len_sq > 1e-8f && std::abs(tx - lx) < 1e-4f && std::abs(ty - ly) < 1e-4f && std::abs(tz - lz) < 1e-4f) {
                const float inv_d = 1.0f / std::sqrt(d_len_sq);
                const float aim_dist = (std::min)(range, 1000.0f);
                meta.aim[0] = lx + dx * inv_d * aim_dist;
                meta.aim[1] = ly + dy * inv_d * aim_dist;
                meta.aim[2] = lz + dz * inv_d * aim_dist;
            } else {
                meta.aim[0] = tx; meta.aim[1] = ty; meta.aim[2] = tz;
            }
            meta.rgb[0]  = r; meta.rgb[1] = g; meta.rgb[2] = b;
            meta.power   = power;
            meta.reach   = range;
            meta.outer   = half_cone_deg;
            meta.feather = feather_deg;
            meta.area    = 0.0f;

            g_gpu_renderer->publish_external_light(slot, scene_id, timeline, layer, light, meta, ref_flag);
            ok = true;
        }
    }
    if (p && p->push_result_boolean) p->push_result_boolean(ok);
    S3D_MOD_CATCH(p)
}

void mod_prepare_render(SCRIPT_MODULE_PARAM* p) { prepare_request(p,false); }
void mod_prepare_geometry(SCRIPT_MODULE_PARAM* p) { prepare_request(p,true); }

void mod_preload_mesh(SCRIPT_MODULE_PARAM* p) {
    S3D_MOD_TRY
    bool ok = false;
    if (g_gpu_renderer && p && p->get_param_num && p->get_param_num() >= 1 && p->get_param_string) {
        LPCSTR path_utf8 = p->get_param_string(0);
        if (path_utf8 && path_utf8[0] != '\0') {
            ok = g_gpu_renderer->preload_model_cpu(utf8_to_wide(path_utf8));
        }
    }
    if (p && p->push_result_boolean) p->push_result_boolean(ok);
    S3D_MOD_CATCH(p)
}

void mod_get_mesh_info(SCRIPT_MODULE_PARAM* p) {
    S3D_MOD_TRY
    if (!p || !p->push_result_table_int) return;
    MeshInfoSummary info{};
    if (g_gpu_renderer && p->get_param_num && p->get_param_num() >= 1 && p->get_param_string) {
        LPCSTR path_utf8 = p->get_param_string(0);
        if (path_utf8 && path_utf8[0] != '\0') {
            info = g_gpu_renderer->get_mesh_info_cpu(utf8_to_wide(path_utf8));
        }
    }
    static LPCSTR kKeys[] = {
        "vertices", "indices", "triangles", "submeshes",
        "materials", "textures", "bones", "animations", "morphs", "valid"
    };
    int vals[] = {
        info.vertices, info.indices, info.triangles, info.submeshes,
        info.materials, info.textures, info.bones, info.animations, info.morphs, info.valid
    };
    p->push_result_table_int(kKeys, vals, static_cast<int>(sizeof(vals) / sizeof(vals[0])));
    S3D_MOD_CATCH(p)
}

void mod_clear_cache(SCRIPT_MODULE_PARAM* p) {
    S3D_MOD_TRY
    if (g_gpu_renderer) g_gpu_renderer->clear_cache();
    if (p && p->push_result_boolean) p->push_result_boolean(true);
    S3D_MOD_CATCH(p)
}

void mod_render_light_3d(SCRIPT_MODULE_PARAM* p) {
    S3D_MOD_TRY
    bool ok = false;
    if (!g_cfg_enabled.load(std::memory_order_relaxed)) {
        if (p && p->push_result_boolean) p->push_result_boolean(false);
        return;
    }
    if (g_gpu_renderer && p && p->get_param_num && p->get_param_data && p->get_param_int) {
        const int n = p->get_param_num();
        auto* dst = static_cast<PIXEL_RGBA*>(p->get_param_data(0));
        const int w = p->get_param_int(1);
        const int h = p->get_param_int(2);
        if (dst && w > 0 && h > 0 &&
            static_cast<uint32_t>(w) <= kMaxCanvasDim &&
            static_cast<uint32_t>(h) <= kMaxCanvasDim) {
            Light3DParams lp{};
            auto arg_f = [&](int idx, float def) noexcept -> float {
                if (idx >= n || !p->get_param_double) return def;
                return safe_finite_f(p->get_param_double(idx), def);
            };
            auto arg_b = [&](int idx, bool def) noexcept -> bool {
                if (idx >= n) return def;
                if (p->get_param_type) {
                    const auto t = p->get_param_type(idx);
                    if (t == PARAM_TYPE::BOOLEAN && p->get_param_boolean) return p->get_param_boolean(idx);
                    if (t == PARAM_TYPE::NUMBER && p->get_param_double)   return p->get_param_double(idx) != 0.0;
                    if (t == PARAM_TYPE::NIL || t == PARAM_TYPE::NONE)    return def;
                }
                if (p->get_param_double) return p->get_param_double(idx) != 0.0;
                if (p->get_param_boolean) return p->get_param_boolean(idx);
                return def;
            };

            if (n == 4 && is_param_table(p, 3)) {
                lp.kind            = tbl_i_any(p, 3, "kind", 0);
                lp.lx              = tbl_f_any(p, 3, "lx", 0.0f);
                lp.ly              = tbl_f_any(p, 3, "ly", 0.0f);
                lp.lz              = tbl_f_any(p, 3, "lz", 0.0f);
                lp.tx              = tbl_f_any(p, 3, "tx", 0.0f);
                lp.ty              = tbl_f_any(p, 3, "ty", 0.0f);
                lp.tz              = tbl_f_default(p, 3, "tz", 100.0f);
                float lr = tbl_f_any(p, 3, "r", 0.0f);
                float lg = tbl_f_any(p, 3, "g", 0.0f);
                float lb = tbl_f_any(p, 3, "b", 0.0f);
                const bool has_lcol = tbl_has_flag(p, 3, "has_color") ||
                                      tbl_has_flag(p, 3, "has_r") ||
                                      tbl_has_flag(p, 3, "has_g") ||
                                      tbl_has_flag(p, 3, "has_b");
                if (lr <= 0.0f && lg <= 0.0f && lb <= 0.0f && !has_lcol) {
                    lp.r = 1.0f;
                    lp.g = 0.96f;
                    lp.b = 0.88f;
                } else {
                    lp.r = clamp_f(lr, 0.0f, 1.0f);
                    lp.g = clamp_f(lg, 0.0f, 1.0f);
                    lp.b = clamp_f(lb, 0.0f, 1.0f);
                }
                lp.intensity       = tbl_f_default(p, 3, "intensity", 1.4f);
                lp.range           = tbl_f_default(p, 3, "range", 1600.0f);
                lp.cone_deg        = tbl_f_default(p, 3, "cone_deg", 45.0f);
                lp.cam_x           = tbl_f_any(p, 3, "cam_x", 0.0f);
                lp.cam_y           = tbl_f_any(p, 3, "cam_y", 0.0f);
                lp.cam_z           = tbl_f_default(p, 3, "cam_z", -1024.0f);
                lp.cam_tx          = tbl_f_any(p, 3, "cam_tx", 0.0f);
                lp.cam_ty          = tbl_f_any(p, 3, "cam_ty", 0.0f);
                lp.cam_tz          = tbl_f_any(p, 3, "cam_tz", 0.0f);
                lp.cam_ux          = tbl_f_any(p, 3, "cam_ux", 0.0f);
                lp.cam_uy          = tbl_f_default(p, 3, "cam_uy", -1.0f);
                lp.cam_uz          = tbl_f_any(p, 3, "cam_uz", 0.0f);
                lp.cam_fov         = tbl_f_default(p, 3, "cam_fov", 45.0f);
                lp.show_gizmo      = tbl_b_opt(p, 3, "show_gizmo", true);
                lp.show_volumetric = tbl_b_opt(p, 3, "show_volumetric", true);
                ok = g_gpu_renderer->render_light_3d(dst, w, h, lp);
            } else if (n >= 26) {
                lp.kind            = p->get_param_int(3);
                lp.lx              = arg_f(4,  0.0f);
                lp.ly              = arg_f(5,  0.0f);
                lp.lz              = arg_f(6,  0.0f);
                lp.tx              = arg_f(7,  0.0f);
                lp.ty              = arg_f(8,  0.0f);
                lp.tz              = arg_f(9,  100.0f);
                lp.r               = arg_f(10, 1.0f);
                lp.g               = arg_f(11, 0.96f);
                lp.b               = arg_f(12, 0.88f);
                lp.intensity       = arg_f(13, 1.4f);
                lp.range           = arg_f(14, 1600.0f);
                lp.cone_deg        = arg_f(15, 45.0f);
                lp.cam_x           = arg_f(16, 0.0f);
                lp.cam_y           = arg_f(17, 0.0f);
                lp.cam_z           = arg_f(18, -1024.0f);
                lp.cam_tx          = arg_f(19, 0.0f);
                lp.cam_ty          = arg_f(20, 0.0f);
                lp.cam_tz          = arg_f(21, 0.0f);
                lp.cam_ux          = arg_f(22, 0.0f);
                lp.cam_uy          = arg_f(23, -1.0f);
                lp.cam_uz          = arg_f(24, 0.0f);
                lp.cam_fov         = arg_f(25, 45.0f);
                lp.show_gizmo      = arg_b(26, true);
                lp.show_volumetric = arg_b(27, true);
                ok = g_gpu_renderer->render_light_3d(dst, w, h, lp);
            }
        }
    }
    if (p && p->push_result_boolean) p->push_result_boolean(ok);
    S3D_MOD_CATCH(p)
}

void mod_get_capabilities(SCRIPT_MODULE_PARAM* p) {
    S3D_MOD_TRY
    if (!p || !p->push_result_table_int) return;

    DWORD host_v = g_host_version.load(std::memory_order_relaxed);
    int vram_kb  = g_gpu_renderer ? static_cast<int>(g_gpu_renderer->vram_used_bytes() / 1024ULL) : 0;
    int models   = g_gpu_renderer ? g_gpu_renderer->cached_model_count() : 0;
    int msaa     = g_gpu_renderer ? g_gpu_renderer->msaa_sample_count() : 4;
    int pending  = g_cmd_queue    ? g_cmd_queue->pending_count() : 0;

    static LPCSTR kKeys[] = {
        "api_version",
        "host_version",
        "shader_count",
        "msaa_samples",
        "shadow_map_size",
        "max_bones",
        "cached_models",
        "vram_used_kb",
        "queue_pending",
        "has_hidemenu",
        "has_depth_export",
        "has_normal_export",
        "has_hdri_ibl",
        "has_shadow_catcher",
        "has_pcss",
        "has_xegtao",
        "has_vmd",
        "has_morphs",
        "has_min_depth_resolve",
        "hardware_pbr"
    };
    int vals[] = {
        static_cast<int>(kApiVersion),
        static_cast<int>(host_v),
        static_cast<int>(kShaderCount),
        msaa,
        static_cast<int>(kShadowMapSize),
        static_cast<int>(kMaxBones),
        models,
        vram_kb,
        pending,
        (host_v >= kVerHideMenu) ? 1 : 0,
        1,
        1,
        1,
        1,
        1,
        1,
        1,
        1,
        1,
        1
    };
    p->push_result_table_int(kKeys, vals, static_cast<int>(sizeof(vals) / sizeof(vals[0])));
    S3D_MOD_CATCH(p)
}

SCRIPT_MODULE_FUNCTION g_s3d_mod_functions[] = {
    { L"dispatch_status", &aul2_dispatch::query },
    { L"prepare_render",   &mod_prepare_render },
    { L"prepare_geometry", &mod_prepare_geometry },
    { L"capture_view",    &mod_capture_view },
    { L"get_depth_camera",    &mod_get_depth_camera },
    { L"get_scene_light",     &mod_get_scene_light },
    { L"publish_scene_light", &mod_publish_scene_light },
    { L"preload_mesh",        &mod_preload_mesh },
    { L"get_mesh_info",    &mod_get_mesh_info },
    { L"clear_cache",      &mod_clear_cache },
    { L"get_capabilities", &mod_get_capabilities },
    { L"render_light_3d",  &mod_render_light_3d },
    { nullptr,             nullptr }
};

} // namespace

SCRIPT_MODULE_TABLE g_s3d_mod_table = {
    L"Mesh3D Hardware DirectX 11 4xMSAA PBR + HDRI IBL + PCSS + XeGTAO + 512-Bone/VMD Engine v1.0.0",
    g_s3d_mod_functions
};

} // namespace mesh3d
