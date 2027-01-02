#include "common_compkit.hpp"
#include "../../PublicSDK/aul2_dispatch.hpp"
#include "../../PublicSDK/aul2_params.hpp"
#include "command_queue.hpp"
#include "gpu_comp_engine.hpp"

// Script Module Bridge ("CompKit")
// STRICT SAFETY INVARIANT:
//   ZERO ID3D11Device / ID3D11DeviceContext calls anywhere in this file!
//   Supports both Lua table arguments (used by CompKit_ProFX.anm2) and positional numeric arguments.

namespace scomp {

namespace {

bool is_arg0_table(SCRIPT_MODULE_PARAM* p) noexcept {
    if (!p || !p->get_param_num || p->get_param_num() <= 0) return false;
    if (g_host_version.load(std::memory_order_relaxed) >= kVerParamType && p->get_param_type) {
        return p->get_param_type(0) == PARAM_TYPE::TABLE;
    }
    return false;
}

float arg_f(SCRIPT_MODULE_PARAM* p, int idx, float def) noexcept {
    if (!p || !p->get_param_num || idx >= p->get_param_num() || !p->get_param_double) return def;
    double v = p->get_param_double(idx);
    return std::isfinite(v) ? static_cast<float>(v) : def;
}

int arg_i(SCRIPT_MODULE_PARAM* p, int idx, int def) noexcept {
    if (!p || !p->get_param_num || idx >= p->get_param_num() || !p->get_param_int) return def;
    return p->get_param_int(idx);
}

float tbl_f_default(SCRIPT_MODULE_PARAM* p, const char* key, float def) noexcept {
    return aul2_params::number(p, 0, key, def);
}

float tbl_f_any(SCRIPT_MODULE_PARAM* p, const char* key, float def) noexcept {
    return aul2_params::table_float(p, 0, key, def);
}

int tbl_i_any(SCRIPT_MODULE_PARAM* p, const char* key, int def) noexcept {
    return aul2_params::table_int(p, 0, key, def);
}

bool tbl_b_any(SCRIPT_MODULE_PARAM* p, const char* key, bool def) noexcept {
    return aul2_params::table_bool(p, 0, key, def);
}

void unpack_hex(int hex, float& r, float& g, float& b) noexcept {
    r = static_cast<float>((hex >> 16) & 0xFF) / 255.0f;
    g = static_cast<float>((hex >>  8) & 0xFF) / 255.0f;
    b = static_cast<float>( hex        & 0xFF) / 255.0f;
}

bool tbl_has_zero_flag(SCRIPT_MODULE_PARAM* p, const char* key) noexcept {
    if (!p || !key) return false;
    char flag[96] = "has_";
    const size_t n = std::strlen(key);
    if (n >= sizeof(flag) - 4) return false;
    std::memcpy(flag + 4, key, n + 1);
    if (p->get_param_table_double && p->get_param_table_double(0, flag) == 1.0) return true;
    if (p->get_param_table_int && p->get_param_table_int(0, flag) != 0) return true;
    if (p->get_param_table_boolean && p->get_param_table_boolean(0, flag)) return true;
    return false;
}

void tbl_color(SCRIPT_MODULE_PARAM* p,
               const char* hex_key,
               const char* r_key, const char* g_key, const char* b_key,
               float& out_r, float& out_g, float& out_b) noexcept {
    if (!p) return;
    if (hex_key) {
        const int hex = tbl_i_any(p, hex_key, 0);
        if (hex > 0 || (hex == 0 && tbl_has_zero_flag(p, hex_key))) {
            unpack_hex(hex, out_r, out_g, out_b);
            return;
        }
    }
    if (r_key && g_key && b_key) {
        const float r = tbl_f_any(p, r_key, 0.0f);
        const float g = tbl_f_any(p, g_key, 0.0f);
        const float b = tbl_f_any(p, b_key, 0.0f);
        const bool has_r = (r != 0.0f) || tbl_has_zero_flag(p, r_key);
        const bool has_g = (g != 0.0f) || tbl_has_zero_flag(p, g_key);
        const bool has_b = (b != 0.0f) || tbl_has_zero_flag(p, b_key);
        if (has_r || has_g || has_b) {
            out_r = has_r ? r : 0.0f;
            out_g = has_g ? g : 0.0f;
            out_b = has_b ? b : 0.0f;
        }
    }
}

void push_token(SCRIPT_MODULE_PARAM* p, const CompGpuCommand& cmd) {
    if (!g_cmd_queue) {
        if (p && p->set_error) p->set_error("CompKit: plugin not initialized");
        return;
    }
    int32_t tok = g_cmd_queue->enqueue(cmd);
    if (p && p->push_result_int) {
        p->push_result_int(tok);
    }
}

void mod_prepare_rsmb(SCRIPT_MODULE_PARAM* p) {
    SCOMP_MOD_TRY
    CompGpuCommand cmd{};
    cmd.op = CompOp::RsmbBlur;
    if (is_arg0_table(p)) {
        cmd.rsmb.shutter_angle = tbl_f_any(p, "shutter_angle", 180.0f);
        cmd.rsmb.samples       = tbl_i_any(p, "samples", 12);
        if (cmd.rsmb.samples <= 0) cmd.rsmb.samples = 12;
        cmd.rsmb.sensitivity   = tbl_f_default(p, "sensitivity", 1.0f);
        cmd.rsmb.max_blur_px   = tbl_f_default(p, "max_blur_px", 64.0f);
        cmd.rsmb.center_weight = tbl_f_default(p, "center_weight", 1.0f);
        cmd.rsmb.viz_mode      = tbl_i_any(p, "viz_mode", 0);
        int inst = tbl_i_any(p, "instance_id", 0);
        if (inst > 0) cmd.instance_override = static_cast<uint64_t>(inst);
    } else {
        cmd.rsmb.shutter_angle = arg_f(p, 0, 180.0f);
        cmd.rsmb.samples       = arg_i(p, 1, 12);
        cmd.rsmb.sensitivity   = arg_f(p, 2, 1.0f);
        cmd.rsmb.max_blur_px   = arg_f(p, 3, 64.0f);
        cmd.rsmb.center_weight = arg_f(p, 4, 1.0f);
        cmd.rsmb.viz_mode      = arg_i(p, 5, 0);
    }
    push_token(p, cmd);
    SCOMP_MOD_CATCH(p)
}

void mod_prepare_retime_mosh(SCRIPT_MODULE_PARAM* p) {
    SCOMP_MOD_TRY
    CompGpuCommand cmd{};
    cmd.op = CompOp::FlowRetimeMosh;
    if (is_arg0_table(p)) {
        cmd.retime.mode          = tbl_i_any(p, "mode", 0);
        cmd.retime.blend_t       = tbl_f_any(p, "blend_t", 0.5f);
        cmd.retime.advect_scale  = tbl_f_default(p, "advect_scale", 1.2f);
        cmd.retime.refresh_rate  = tbl_f_any(p, "refresh_rate", 0.04f);
        cmd.retime.block_size    = tbl_f_default(p, "block_size", 1.0f);
        cmd.retime.motion_thresh = tbl_f_any(p, "motion_thresh", 0.25f);
        cmd.retime.reset_mosh    = tbl_b_any(p, "reset_mosh", false);
        cmd.retime.motion_profile = tbl_i_any(p, "motion_profile", 0);
        cmd.retime.frame_plus_one = tbl_i_any(p, "frame_plus_one", 0);
        cmd.retime.pan_x = tbl_f_any(p, "pan_x", 0);
        cmd.retime.pan_y = tbl_f_any(p, "pan_y", 0);
        cmd.retime.angle = tbl_f_any(p, "angle", 0);
        cmd.retime.zoom = tbl_f_any(p, "zoom", 0);
        cmd.retime.center_x = tbl_f_any(p, "center_x", 0);
        cmd.retime.center_y = tbl_f_any(p, "center_y", 0);
        cmd.retime.mix = tbl_f_default(p, "mosh_mix", 1);
        cmd.retime.ramp = tbl_f_any(p, "mosh_ramp", 0);
        cmd.retime.speed = tbl_f_default(p, "mosh_speed", 1);
        cmd.retime.amplitude = tbl_f_default(p, "mosh_amplitude", 12);
        cmd.retime.cycles = tbl_f_default(p, "mosh_cycles", 2);
        cmd.retime.phase = tbl_f_any(p, "mosh_phase", 0);
        cmd.retime.seed = tbl_i_any(p, "mosh_seed", 1);
        cmd.retime.tile = tbl_i_any(p, "mosh_tile", 32);
        cmd.retime.hold = tbl_i_any(p, "mosh_hold", 3);
        cmd.retime.donor_layer = tbl_i_any(p, "donor_layer", 0);
        cmd.retime.duration = tbl_i_any(p, "mosh_duration", 0);
        cmd.retime.codec_tear      = tbl_i_any(p, "codec_tear", 0);
        cmd.retime.scatter_density = tbl_f_default(p, "scatter_density", 0.55f);
        cmd.retime.block_vary      = tbl_f_default(p, "block_vary", 0.50f);
        cmd.retime.dir_angle       = tbl_f_any(p, "dir_angle", 0.0f);
        cmd.retime.dir_bias        = tbl_f_any(p, "dir_bias", 0.0f);
        cmd.retime.motion_mix      = tbl_f_any(p, "motion_mix", 0.0f);
        int inst = tbl_i_any(p, "instance_id", 0);
        if (inst > 0) cmd.instance_override = static_cast<uint64_t>(inst);
    } else {
        cmd.retime.mode          = arg_i(p, 0, 0);
        cmd.retime.blend_t       = arg_f(p, 1, 0.5f);
        cmd.retime.advect_scale  = arg_f(p, 2, 1.2f);
        cmd.retime.refresh_rate  = arg_f(p, 3, 0.04f);
        cmd.retime.block_size    = arg_f(p, 4, 1.0f);
        cmd.retime.motion_thresh = arg_f(p, 5, 0.25f);
        cmd.retime.reset_mosh    = (arg_i(p, 6, 0) != 0);
    }
    push_token(p, cmd);
    SCOMP_MOD_CATCH(p)
}

void mod_prepare_svgf(SCRIPT_MODULE_PARAM* p) {
    SCOMP_MOD_TRY
    CompGpuCommand cmd{};
    cmd.op = CompOp::SvgfDenoise;
    if (is_arg0_table(p)) {
        cmd.svgf.temporal_strength = tbl_f_default(p, "temporal_strength", 0.85f);
        cmd.svgf.clamp_sigma       = tbl_f_default(p, "clamp_sigma", 1.75f);
        cmd.svgf.spatial_strength  = tbl_f_any(p, "spatial_strength", 0.75f);
        cmd.svgf.sigma_luma        = tbl_f_default(p, "sigma_luma", 3.5f);
        cmd.svgf.sigma_chroma      = tbl_f_default(p, "sigma_chroma", 0.18f);
        cmd.svgf.deflicker         = tbl_f_any(p, "deflicker", 0.35f);
        cmd.svgf.atrous_passes     = tbl_i_any(p, "atrous_passes", 3);
        cmd.svgf.max_history       = tbl_f_default(p, "max_history", 16.0f);
        int inst = tbl_i_any(p, "instance_id", 0);
        if (inst > 0) cmd.instance_override = static_cast<uint64_t>(inst);
    } else {
        cmd.svgf.temporal_strength = arg_f(p, 0, 0.85f);
        cmd.svgf.clamp_sigma       = arg_f(p, 1, 1.75f);
        cmd.svgf.spatial_strength  = arg_f(p, 2, 0.75f);
        cmd.svgf.sigma_luma        = arg_f(p, 3, 3.5f);
        cmd.svgf.sigma_chroma      = arg_f(p, 4, 0.18f);
        cmd.svgf.deflicker         = arg_f(p, 5, 0.35f);
        cmd.svgf.atrous_passes     = arg_i(p, 6, 3);
        cmd.svgf.max_history       = arg_f(p, 7, 16.0f);
    }
    push_token(p, cmd);
    SCOMP_MOD_CATCH(p)
}

void mod_prepare_ibk_key(SCRIPT_MODULE_PARAM* p) {
    SCOMP_MOD_TRY
    CompGpuCommand cmd{};
    cmd.op = CompOp::IbkKeyer;
    if (is_arg0_table(p)) {
        cmd.ibk.screen_type    = tbl_i_any(p, "screen_type", 0);
        tbl_color(p, "screen_hex", "screen_r", "screen_g", "screen_b",
                  cmd.ibk.screen_r, cmd.ibk.screen_g, cmd.ibk.screen_b);
        cmd.ibk.screen_balance = tbl_f_default(p, "screen_balance", 0.50f);
        cmd.ibk.screen_gain    = tbl_f_default(p, "screen_gain", 1.25f);
        cmd.ibk.clean_plate    = tbl_f_default(p, "clean_plate", 0.85f);
        cmd.ibk.clip_black     = tbl_f_any(p, "clip_black", 0.10f);
        cmd.ibk.clip_white     = tbl_f_default(p, "clip_white", 0.88f);
        cmd.ibk.edge_softness  = tbl_f_any(p, "edge_softness", 1.0f);
        cmd.ibk.despill        = tbl_f_default(p, "despill", 0.90f);
        cmd.ibk.edge_extend    = tbl_f_any(p, "edge_extend", 0.55f);
        cmd.ibk.choke          = tbl_f_any(p, "choke", 0.0f);
        cmd.ibk.light_wrap     = tbl_f_any(p, "light_wrap", 0.25f);
        cmd.ibk.wrap_radius    = tbl_f_default(p, "wrap_radius", 6.0f);
        tbl_color(p, "wrap_hex", "wrap_r", "wrap_g", "wrap_b",
                  cmd.ibk.wrap_r, cmd.ibk.wrap_g, cmd.ibk.wrap_b);
        cmd.ibk.capture_bg     = tbl_b_any(p, "capture_bg", false);
        cmd.ibk.view_mode      = tbl_i_any(p, "view_mode", 0);
        int inst = tbl_i_any(p, "instance_id", 0);
        if (inst > 0) cmd.instance_override = static_cast<uint64_t>(inst);
    } else {
        cmd.ibk.screen_type   = arg_i(p, 0, 0);
        cmd.ibk.clip_black    = arg_f(p, 1, 0.10f);
        cmd.ibk.clip_white    = arg_f(p, 2, 0.88f);
        cmd.ibk.edge_softness = arg_f(p, 3, 1.0f);
        cmd.ibk.despill       = arg_f(p, 4, 0.90f);
        cmd.ibk.choke         = arg_f(p, 5, 0.0f);
        cmd.ibk.light_wrap    = arg_f(p, 6, 0.25f);
        cmd.ibk.view_mode     = arg_i(p, 7, 0);
        cmd.ibk.clean_plate   = arg_f(p, 8, 0.85f);
        cmd.ibk.edge_extend   = arg_f(p, 9, 0.55f);
    }
    push_token(p, cmd);
    SCOMP_MOD_CATCH(p)
}

void mod_prepare_bezier_roto(SCRIPT_MODULE_PARAM* p) {
    SCOMP_MOD_TRY
    CompGpuCommand cmd{};
    cmd.op = CompOp::BezierRoto;
    BezierRotoData& rd = cmd.roto.shape;
    init_default_bezier_polygon(rd, 4);

    if (is_arg0_table(p)) {
        cmd.roto.feather_inner     = tbl_f_any(p, "feather_inner", 4.0f);
        cmd.roto.feather_outer     = tbl_f_any(p, "feather_outer", 6.0f);
        cmd.roto.expansion         = tbl_f_any(p, "expansion", 0.0f);
        cmd.roto.invert            = tbl_b_any(p, "invert", false);
        cmd.roto.view_mode         = tbl_i_any(p, "view_mode", 0);
        cmd.roto.link_planar_track = tbl_b_any(p, "link_planar_track", false);
        int pt_src = tbl_i_any(p, "planar_source_id", 0);
        if (pt_src <= 0) pt_src = tbl_i_any(p, "track_source_id", 0);
        if (pt_src > 0) cmd.roto.planar_source_id = static_cast<uint64_t>(pt_src);
        int inst = tbl_i_any(p, "instance_id", 0);
        if (inst > 0) cmd.instance_override = static_cast<uint64_t>(inst);

        int sc = clamp_i(tbl_i_any(p, "shape_count", 1), 1, BezierRotoData::kMaxShapes);
        rd.shape_count = sc;
        cmd.roto.use_per_shape_fe = true;

        for (int s = 0; s < sc; ++s) {
            char key[48] = {};
            std::snprintf(key, sizeof(key), "s%d_rad", s);
            float rad = tbl_f_default(p, key, (s == 0) ? 0.30f : 0.14f);
            std::snprintf(key, sizeof(key), "s%d_cx", s);
            float cx = tbl_f_any(p, key, 0.0f);
            std::snprintf(key, sizeof(key), "s%d_cy", s);
            float cy = tbl_f_any(p, key, 0.0f);
            std::snprintf(key, sizeof(key), "s%d_op", s);
            int op = clamp_i(tbl_i_any(p, key, 0), 0, 2);
            std::snprintf(key, sizeof(key), "s%d_nodes", s);
            int nc = tbl_i_any(p, key, 4);
            if (nc < 4) nc = 4;

            init_default_roto_shape(rd.shapes[s], nc, cx, cy, rad, op);

            std::snprintf(key, sizeof(key), "s%d_fi", s);
            float fi = tbl_f_default(p, key, cmd.roto.feather_inner);
            std::snprintf(key, sizeof(key), "s%d_fo", s);
            float fo = tbl_f_default(p, key, cmd.roto.feather_outer);
            std::snprintf(key, sizeof(key), "s%d_exp", s);
            float exp_s = tbl_f_default(p, key, cmd.roto.expansion);
            rd.shapes[s].feather_inner = (fi >= 0.0f) ? fi : cmd.roto.feather_inner;
            rd.shapes[s].feather_outer = (fo >= 0.0f) ? fo : cmd.roto.feather_outer;
            rd.shapes[s].expansion     = exp_s;

            std::snprintf(key, sizeof(key), "s%d_ef0", s);
            float ef0 = tbl_f_default(p, key, 1.0f);
            std::snprintf(key, sizeof(key), "s%d_ef2", s);
            float ef2 = tbl_f_default(p, key, 1.0f);
            rd.shapes[s].nodes[0].edge_feather = ef0;
            if (nc > 2) rd.shapes[s].nodes[2].edge_feather = ef2;
        }
    }
    push_token(p, cmd);
    SCOMP_MOD_CATCH(p)
}

void mod_prepare_planar_track(SCRIPT_MODULE_PARAM* p) {
    SCOMP_MOD_TRY
    CompGpuCommand cmd{};
    cmd.op = CompOp::PlanarTrack;
    init_default_planar_quad(cmd.planar.quad);
    if (is_arg0_table(p)) {
        cmd.planar.output_mode = clamp_i(tbl_i_any(p, "output_mode", 2), 0, 2);
        cmd.planar.border_mode = clamp_i(tbl_i_any(p, "border_mode", 0), 0, 2);
        cmd.planar.reset_track = tbl_b_any(p, "reset_track", false);
        float qrad = tbl_f_default(p, "quad_radius", 0.25f);
        cmd.planar.quad.corners[0][0] = tbl_f_default(p, "c0_x", -qrad);
        cmd.planar.quad.corners[0][1] = tbl_f_default(p, "c0_y", -qrad);
        cmd.planar.quad.corners[1][0] = tbl_f_default(p, "c1_x",  qrad);
        cmd.planar.quad.corners[1][1] = tbl_f_default(p, "c1_y", -qrad);
        cmd.planar.quad.corners[2][0] = tbl_f_default(p, "c2_x",  qrad);
        cmd.planar.quad.corners[2][1] = tbl_f_default(p, "c2_y",  qrad);
        cmd.planar.quad.corners[3][0] = tbl_f_default(p, "c3_x", -qrad);
        cmd.planar.quad.corners[3][1] = tbl_f_default(p, "c3_y",  qrad);
        int inst = tbl_i_any(p, "instance_id", 0);
        if (inst > 0) cmd.instance_override = static_cast<uint64_t>(inst);
    } else {
        cmd.planar.output_mode = clamp_i(arg_i(p, 0, 2), 0, 2);
        cmd.planar.border_mode = clamp_i(arg_i(p, 1, 0), 0, 2);
        cmd.planar.reset_track = (arg_i(p, 2, 0) != 0);
        int inst = arg_i(p, 3, 0);
        if (inst > 0) cmd.instance_override = static_cast<uint64_t>(inst);
    }
    push_token(p, cmd);
    SCOMP_MOD_CATCH(p)
}

void mod_prepare_optical_flares(SCRIPT_MODULE_PARAM* p) {
    SCOMP_MOD_TRY
    CompGpuCommand cmd{};
    cmd.op = CompOp::OpticalFlares;
    if (is_arg0_table(p)) {
        cmd.flare.light_x     = tbl_f_any(p, "light_x", 0.25f);
        cmd.flare.light_y     = tbl_f_any(p, "light_y", -0.20f);
        cmd.flare.intensity   = tbl_f_default(p, "intensity", 1.25f);
        cmd.flare.scale       = tbl_f_default(p, "scale", 1.0f);
        cmd.flare.chroma_disp = tbl_f_any(p, "chroma_disp", 0.45f);
        cmd.flare.anamorphic  = tbl_f_any(p, "anamorphic", 0.85f);
        cmd.flare.starburst   = tbl_f_any(p, "starburst", 0.90f);
        cmd.flare.blades      = tbl_i_any(p, "blades", 6);
        if (cmd.flare.blades < 4) cmd.flare.blades = 6;
        cmd.flare.blade_rot   = tbl_f_any(p, "blade_rot", 0.0f);
        cmd.flare.ghost_str   = tbl_f_any(p, "ghost_str", 1.0f);
        cmd.flare.hoop_str    = tbl_f_any(p, "hoop_str", 0.65f);
        cmd.flare.dirt_str    = tbl_f_any(p, "dirt_str", 0.55f);
        tbl_color(p, "tint_hex", "tint_r", "tint_g", "tint_b",
                  cmd.flare.tint_r, cmd.flare.tint_g, cmd.flare.tint_b);
        cmd.flare.flare_only  = tbl_b_any(p, "flare_only", false);
    } else {
        cmd.flare.light_x     = arg_f(p, 0, 0.25f);
        cmd.flare.light_y     = arg_f(p, 1, -0.20f);
        cmd.flare.intensity   = arg_f(p, 2, 1.25f);
        cmd.flare.scale       = arg_f(p, 3, 1.0f);
        cmd.flare.chroma_disp = arg_f(p, 4, 0.45f);
        cmd.flare.anamorphic  = arg_f(p, 5, 0.85f);
        cmd.flare.starburst   = arg_f(p, 6, 0.90f);
        cmd.flare.blades      = arg_i(p, 7, 6);
        cmd.flare.ghost_str   = arg_f(p, 8, 1.0f);
        cmd.flare.hoop_str    = arg_f(p, 9, 0.65f);
        cmd.flare.dirt_str    = arg_f(p, 10, 0.55f);
        cmd.flare.flare_only  = (arg_i(p, 11, 0) != 0);
    }
    push_token(p, cmd);
    SCOMP_MOD_CATCH(p)
}

void mod_prepare_z_defocus(SCRIPT_MODULE_PARAM* p) {
    SCOMP_MOD_TRY
    CompGpuCommand cmd{};
    cmd.op = CompOp::ZDefocus;
    if (is_arg0_table(p)) {
        cmd.zdefocus.depth_source     = tbl_i_any(p, "depth_source", 0);
        cmd.zdefocus.focal_depth      = tbl_f_any(p, "focal_depth", 0.25f);
        cmd.zdefocus.aperture         = tbl_f_default(p, "aperture", 2.0f);
        cmd.zdefocus.max_coc          = tbl_f_default(p, "max_coc", 18.0f);
        cmd.zdefocus.blades           = tbl_i_any(p, "blades", 6);
        cmd.zdefocus.blade_rot        = tbl_f_any(p, "blade_rot", 0.0f);
        cmd.zdefocus.highlight_boost  = tbl_f_any(p, "highlight_boost", 0.85f);
        cmd.zdefocus.depth_scale      = tbl_f_default(p, "depth_scale", 5.0f);
        cmd.zdefocus.invert_depth     = tbl_b_any(p, "invert_depth", false);
        cmd.zdefocus.viz_mode         = tbl_i_any(p, "viz_mode", 0);
        cmd.zdefocus.catseye_strength = tbl_f_any(p, "catseye", 0.0f);
        cmd.zdefocus.barrel_ratio     = tbl_f_default(p, "barrel_ratio", 1.05f);
    } else {
        cmd.zdefocus.depth_source     = arg_i(p, 0, 0);
        cmd.zdefocus.focal_depth      = arg_f(p, 1, 0.25f);
        cmd.zdefocus.aperture         = arg_f(p, 2, 2.0f);
        cmd.zdefocus.max_coc          = arg_f(p, 3, 18.0f);
        cmd.zdefocus.blades           = arg_i(p, 4, 6);
        cmd.zdefocus.highlight_boost  = arg_f(p, 5, 0.85f);
        cmd.zdefocus.invert_depth     = (arg_i(p, 6, 0) != 0);
        cmd.zdefocus.viz_mode         = arg_i(p, 7, 0);
        cmd.zdefocus.catseye_strength = arg_f(p, 8, 0.0f);
        cmd.zdefocus.barrel_ratio     = arg_f(p, 9, 1.05f);
    }
    push_token(p, cmd);
    SCOMP_MOD_CATCH(p)
}

void mod_prepare_stabilizer(SCRIPT_MODULE_PARAM* p) {
    SCOMP_MOD_TRY
    CompGpuCommand cmd{};
    cmd.op = CompOp::PlanarStabilizer;
    if (is_arg0_table(p)) {
        cmd.stab.strength      = tbl_f_default(p, "strength", 0.85f);
        cmd.stab.min_cutoff    = tbl_f_default(p, "min_cutoff", 0.45f);
        cmd.stab.beta          = tbl_f_any(p, "beta", 0.05f);
        cmd.stab.grid_strength = tbl_f_any(p, "grid_strength", 0.f);
        cmd.stab.automatic = tbl_b_any(p, "automatic", false);
        cmd.stab.stab_rotation = tbl_b_any(p, "stab_rotation", true);
        cmd.stab.stab_scale    = tbl_b_any(p, "stab_scale", false);
        cmd.stab.stab_shear    = tbl_b_any(p, "stab_shear", true);
        cmd.stab.auto_zoom     = tbl_b_any(p, "auto_zoom", true);
        cmd.stab.max_zoom      = tbl_f_default(p, "max_zoom", 1.25f);
        cmd.stab.border_mode   = tbl_i_any(p, "border_mode", 0);
        cmd.stab.reset_track   = tbl_b_any(p, "reset_track", false);
        int inst = tbl_i_any(p, "instance_id", 0);
        if (inst > 0) cmd.instance_override = static_cast<uint64_t>(inst);
    } else {
        cmd.stab.strength   = arg_f(p, 0, 0.85f);
        cmd.stab.min_cutoff = arg_f(p, 1, 0.45f);
        cmd.stab.beta       = arg_f(p, 2, 0.05f);
        cmd.stab.stab_shear = (arg_i(p, 3, 1) != 0);
    }
    push_token(p, cmd);
    SCOMP_MOD_CATCH(p)
}

void mod_prepare_smartvector_uv(SCRIPT_MODULE_PARAM* p) {
    SCOMP_MOD_TRY
    CompGpuCommand cmd{};
    cmd.op = CompOp::SmartVectorUv;
    if (is_arg0_table(p)) {
        cmd.smartvec.output_mode     = tbl_i_any(p, "output_mode", 0);
        cmd.smartvec.occ_sigma       = tbl_f_default(p, "occ_sigma", 1.5f);
        cmd.smartvec.blend           = tbl_f_default(p, "blend", 1.0f);
        cmd.smartvec.bilateral_sigma = tbl_f_default(p, "bilateral_sigma", 0.12f);
        cmd.smartvec.uv_decay        = tbl_f_default(p, "uv_decay", 0.995f);
        cmd.smartvec.use_lighting    = tbl_b_any(p, "use_lighting", true);
        cmd.smartvec.reset_ref       = tbl_b_any(p, "reset_ref", false);
        int inst = tbl_i_any(p, "instance_id", 0);
        if (inst > 0) cmd.instance_override = static_cast<uint64_t>(inst);
    } else {
        cmd.smartvec.output_mode     = arg_i(p, 0, 0);
        cmd.smartvec.occ_sigma       = arg_f(p, 1, 1.5f);
        cmd.smartvec.blend           = arg_f(p, 2, 1.0f);
        cmd.smartvec.use_lighting    = (arg_i(p, 3, 1) != 0);
        cmd.smartvec.reset_ref       = (arg_i(p, 4, 0) != 0);
        int inst = arg_i(p, 5, 0);
        if (inst > 0) cmd.instance_override = static_cast<uint64_t>(inst);
    }
    push_token(p, cmd);
    SCOMP_MOD_CATCH(p)
}

void mod_prepare_laplacian_blend(SCRIPT_MODULE_PARAM* p) {
    SCOMP_MOD_TRY
    CompGpuCommand cmd{};
    cmd.op = CompOp::LaplacianBlend;
    if (is_arg0_table(p)) {
        cmd.laplacian.mask_mode   = tbl_i_any(p, "mask_mode", 1);
        int lv = tbl_i_any(p, "levels", 5);
        cmd.laplacian.levels      = (lv >= 2) ? lv : 5;
        cmd.laplacian.param0      = tbl_f_any(p, "param0", 0.50f);
        cmd.laplacian.param1      = tbl_f_any(p, "param1", 0.50f);
        cmd.laplacian.param2      = tbl_f_default(p, "param2", 0.30f);
        cmd.laplacian.param3      = tbl_f_default(p, "param3", 0.08f);
        tbl_color(p, "bg_hex", "bg_r", "bg_g", "bg_b",
                  cmd.laplacian.bg_r, cmd.laplacian.bg_g, cmd.laplacian.bg_b);
        cmd.laplacian.invert_mask = tbl_b_any(p, "invert_mask", false);
        cmd.laplacian.capture_b   = tbl_b_any(p, "capture_b", false);
        int inst = tbl_i_any(p, "instance_id", 0);
        if (inst > 0) cmd.instance_override = static_cast<uint64_t>(inst);
    } else {
        cmd.laplacian.mask_mode   = arg_i(p, 0, 1);
        cmd.laplacian.levels      = arg_i(p, 1, 5);
        cmd.laplacian.param0      = arg_f(p, 2, 0.50f);
        cmd.laplacian.param1      = arg_f(p, 3, 0.50f);
        cmd.laplacian.param2      = arg_f(p, 4, 0.30f);
        cmd.laplacian.param3      = arg_f(p, 5, 0.08f);
        cmd.laplacian.capture_b   = (arg_i(p, 6, 0) != 0);
        int inst = arg_i(p, 7, 0);
        if (inst > 0) cmd.instance_override = static_cast<uint64_t>(inst);
    }
    push_token(p, cmd);
    SCOMP_MOD_CATCH(p)
}

void mod_clear_cache(SCRIPT_MODULE_PARAM* p) {
    SCOMP_MOD_TRY
    uint64_t freed = g_gpu_engine ? g_gpu_engine->request_purge() : 0ULL;
    if (p && p->push_result_int) {
        p->push_result_int(static_cast<int>(freed / 1024ULL));
    }
    SCOMP_MOD_CATCH(p)
}

void mod_get_capabilities(SCRIPT_MODULE_PARAM* p) {
    SCOMP_MOD_TRY
    const DWORD ver = g_host_version.load(std::memory_order_relaxed);
    const bool has_s3d = (GetModuleHandleW(L"Mesh3D.aux2") != nullptr);
    const bool has_sai = (GetModuleHandleW(L"SmartFX.aux2") != nullptr);
    const uint64_t used_kb = g_gpu_engine ? (g_gpu_engine->vram_used_bytes() / 1024ULL) : 0ULL;
    const uint64_t active_budget_mb = g_gpu_engine
        ? (g_gpu_engine->vram_budget_bytes() / (1024ULL * 1024ULL))
        : static_cast<uint64_t>(std::clamp(g_compkit_flow_cache_mb.load(std::memory_order_relaxed), 32, 512));
    const int last_rb = g_gpu_engine ? g_gpu_engine->last_frame_readbacks() : 0;

    LPCSTR keys[22] = {
        "api_version",
        "shader_count",
        "vram_budget_mb",
        "vram_budget_max_mb",
        "vram_used_kb",
        "last_readbacks",
        "has_hidemenu",
        "has_anchor_handle",
        "has_optical_flow",
        "has_mesh3d_depth",
        "has_smartfx_depth",
        "host_version",
        "has_catseye_bokeh",
        "has_smartvector",
        "has_laplacian_blend",
        "has_tilemax_rsmb",
        "has_bidir_retime",
        "has_ibk_cleanplate",
        "has_multispline_roto",
        "has_planar_tracker",
        "has_depth_peel_bokeh",
        "has_async_6dof_stab"
    };
    int vals[22] = {
        static_cast<int>(kApiVersion),
        static_cast<int>(kShaderCount),
        static_cast<int>(active_budget_mb),
        512,
        static_cast<int>((std::min)(used_kb, static_cast<uint64_t>(0x7FFFFFFFu))),
        last_rb,
        (ver >= kVerHideMenu)     ? 1 : 0,
        (ver >= kVerAnchorHandle) ? 1 : 0,
        1,
        has_s3d ? 1 : 0,
        has_sai ? 1 : 0,
        static_cast<int>(ver),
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
    if (p && p->push_result_table_int) {
        p->push_result_table_int(keys, vals, 22);
    }
    SCOMP_MOD_CATCH(p)
}

SCRIPT_MODULE_FUNCTION g_scomp_functions[] = {
    { L"dispatch_status", &aul2_dispatch::query },
    { L"prepare_rsmb",            &mod_prepare_rsmb            },
    { L"prepare_retime_mosh",     &mod_prepare_retime_mosh     },
    { L"prepare_svgf",            &mod_prepare_svgf            },
    { L"prepare_ibk_key",         &mod_prepare_ibk_key         },
    { L"prepare_bezier_roto",     &mod_prepare_bezier_roto     },
    { L"prepare_planar_track",    &mod_prepare_planar_track    },
    { L"prepare_optical_flares",  &mod_prepare_optical_flares  },
    { L"prepare_z_defocus",       &mod_prepare_z_defocus       },
    { L"prepare_stabilizer",      &mod_prepare_stabilizer      },
    { L"prepare_smartvector_uv",  &mod_prepare_smartvector_uv  },
    { L"prepare_laplacian_blend", &mod_prepare_laplacian_blend },
    { L"clear_cache",             &mod_clear_cache             },
    { L"get_capabilities",        &mod_get_capabilities        },
    { nullptr,                    nullptr                      }
};

} // namespace

SCRIPT_MODULE_TABLE g_scomp_mod_table = {
    L"CompKit GPU Optical Flow & Pro Compositing Script Module v1.0.0",
    g_scomp_functions
};

} // namespace scomp
