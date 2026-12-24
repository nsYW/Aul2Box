#include "common_smartfx.hpp"
#include "command_queue.hpp"
#include "gpu_engine.hpp"

// Script Module Bridge ("SmartFX" v1.0.0)
// NON-NEGOTIABLE SAFETY RULE:
//   ZERO ID3D11Device / ID3D11DeviceContext calls anywhere in this file!
//   Every prepare_* function validates Lua arguments, enqueues an AiCommand into CommandQueue,
//   and returns a generational 31-bit integer token for SmartFX::Dispatch!

namespace sai {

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
        if (t == PARAM_TYPE::NIL || t == PARAM_TYPE::NONE || t == PARAM_TYPE::STRING) return def;
    }
    return safe_finite_f(p->get_param_double(idx), def);
}

int arg_i(SCRIPT_MODULE_PARAM* p, int idx, int def) noexcept {
    if (!p || !p->get_param_num || !p->get_param_int) return def;
    if (idx >= p->get_param_num()) return def;
    if (g_host_version.load(std::memory_order_relaxed) >= kVerParamType && p->get_param_type) {
        PARAM_TYPE t = p->get_param_type(idx);
        if (t == PARAM_TYPE::NIL || t == PARAM_TYPE::NONE || t == PARAM_TYPE::STRING) return def;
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

std::wstring arg_wstr(SCRIPT_MODULE_PARAM* p, int idx) {
    if (!p || !p->get_param_num || !p->get_param_string) return {};
    if (idx >= p->get_param_num()) return {};
    if (g_host_version.load(std::memory_order_relaxed) >= kVerParamType && p->get_param_type) {
        if (p->get_param_type(idx) != PARAM_TYPE::STRING) return {};
    }
    LPCSTR s = p->get_param_string(idx);
    return utf8_to_wide(s);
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

std::wstring tbl_wstr(SCRIPT_MODULE_PARAM* p, int idx, const char* key) {
    if (!p || !p->get_param_table_string) return {};
    return utf8_to_wide(p->get_param_table_string(idx, key));
}

void push_enqueued(SCRIPT_MODULE_PARAM* p, AiCommand&& cmd) {
    if (!g_cmd_queue) {
        if (p && p->set_error) p->set_error("SmartFX: plugin not initialized");
        return;
    }
    int32_t tok = g_cmd_queue->enqueue(std::move(cmd));
    if (p && p->push_result_int) {
        p->push_result_int(tok);
    }
}

void mod_prepare_anime4k(SCRIPT_MODULE_PARAM* p) {
    SAI_MOD_TRY
    AiCommand cmd{};
    cmd.op = AiOp::Anime4K;
    Anime4KParams& a = cmd.anime4k;

    if (is_param_table(p, 0)) {
        a.strength     = clamp_f(tbl_f(p, 0, "strength", a.strength), 0.0f, 4.0f);
        a.line_thin    = clamp_f(tbl_f(p, 0, "line_thin", a.line_thin), 0.0f, 2.0f);
        a.deblur       = clamp_f(tbl_f(p, 0, "deblur", a.deblur), 0.0f, 3.0f);
        a.anti_ring    = clamp_f(tbl_f(p, 0, "anti_ring", a.anti_ring), 0.0f, 1.0f);
        int passes     = tbl_i(p, 0, "passes", 0);
        if (passes > 0) a.passes = clamp_i(passes, 1, 2);
        int ts         = tbl_i(p, 0, "tile_size", 0);
        if (ts > 0) a.tile_size = clamp_i(ts, 64, 1024);
        int ov         = tbl_i(p, 0, "tile_overlap", -1);
        if (ov >= 0) a.tile_overlap = clamp_i(ov, 0, 128);
        a.force_tiled  = (tbl_i(p, 0, "force_tiled", 0) != 0);
        a.onnx_path    = tbl_wstr(p, 0, "onnx_path");
    } else {
        a.strength     = clamp_f(arg_f(p, 0, a.strength), 0.0f, 4.0f);
        a.line_thin    = clamp_f(arg_f(p, 1, a.line_thin), 0.0f, 2.0f);
        a.deblur       = clamp_f(arg_f(p, 2, a.deblur), 0.0f, 3.0f);
        a.anti_ring    = clamp_f(arg_f(p, 3, a.anti_ring), 0.0f, 1.0f);
        a.passes       = clamp_i(arg_i(p, 4, a.passes), 1, 2);
        a.onnx_path    = arg_wstr(p, 5);
        a.tile_size    = clamp_i(arg_i(p, 6, a.tile_size), 64, 1024);
        a.tile_overlap = clamp_i(arg_i(p, 7, a.tile_overlap), 0, 128);
        a.force_tiled  = arg_b(p, 8, false);
    }

    push_enqueued(p, std::move(cmd));
    SAI_MOD_CATCH(p)
}

void mod_prepare_depth_relight(SCRIPT_MODULE_PARAM* p) {
    SAI_MOD_TRY
    AiCommand cmd{};
    cmd.op = AiOp::DepthRelight;
    DepthRelightParams& d = cmd.depth;

    if (is_param_table(p, 0)) {
        d.output_mode     = clamp_i(tbl_i(p, 0, "output_mode", d.output_mode), 0, 3);
        float ds          = tbl_f(p, 0, "depth_scale", 0.0f);
        if (ds > 0.0f) d.depth_scale = clamp_f(ds, 0.1f, 4.0f);
        d.normal_strength = clamp_f(tbl_f(p, 0, "normal_strength", d.normal_strength), 0.0f, 24.0f);
        d.light_x         = clamp_f(tbl_f(p, 0, "light_x", d.light_x), -10.0f, 10.0f);
        d.light_y         = clamp_f(tbl_f(p, 0, "light_y", d.light_y), -10.0f, 10.0f);
        float lz          = tbl_f(p, 0, "light_z", 0.0f);
        if (lz > 0.0f) d.light_z = clamp_f(lz, 0.05f, 10.0f);
        d.light_r         = clamp_f(tbl_f(p, 0, "light_r", d.light_r), 0.0f, 16.0f);
        d.light_g         = clamp_f(tbl_f(p, 0, "light_g", d.light_g), 0.0f, 16.0f);
        d.light_b         = clamp_f(tbl_f(p, 0, "light_b", d.light_b), 0.0f, 16.0f);
        d.light_intensity = clamp_f(tbl_f(p, 0, "light_intensity", d.light_intensity), 0.0f, 16.0f);
        d.rim_light       = clamp_f(tbl_f(p, 0, "rim_light", d.rim_light), 0.0f, 8.0f);
        d.ambient_floor   = clamp_f(tbl_f(p, 0, "ambient_floor", d.ambient_floor), 0.0f, 4.0f);
        d.fog_density     = clamp_f(tbl_f(p, 0, "fog_density", d.fog_density), 0.0f, 8.0f);
        d.fog_r           = clamp_f(tbl_f(p, 0, "fog_r", d.fog_r), 0.0f, 16.0f);
        d.fog_g           = clamp_f(tbl_f(p, 0, "fog_g", d.fog_g), 0.0f, 16.0f);
        d.fog_b           = clamp_f(tbl_f(p, 0, "fog_b", d.fog_b), 0.0f, 16.0f);
        d.temporal_stab   = clamp_f(tbl_f(p, 0, "temporal_stab", d.temporal_stab), 0.0f, 0.90f);
        d.onnx_path       = tbl_wstr(p, 0, "onnx_path");
    } else {
        d.output_mode     = clamp_i(arg_i(p, 0, d.output_mode), 0, 3);
        d.depth_scale     = clamp_f(arg_f(p, 1, d.depth_scale), 0.1f, 4.0f);
        d.normal_strength = clamp_f(arg_f(p, 2, d.normal_strength), 0.0f, 24.0f);
        d.light_x         = clamp_f(arg_f(p, 3, d.light_x), -10.0f, 10.0f);
        d.light_y         = clamp_f(arg_f(p, 4, d.light_y), -10.0f, 10.0f);
        d.light_z         = clamp_f(arg_f(p, 5, d.light_z), 0.05f, 10.0f);
        d.light_r         = clamp_f(arg_f(p, 6, d.light_r), 0.0f, 16.0f);
        d.light_g         = clamp_f(arg_f(p, 7, d.light_g), 0.0f, 16.0f);
        d.light_b         = clamp_f(arg_f(p, 8, d.light_b), 0.0f, 16.0f);
        d.light_intensity = clamp_f(arg_f(p, 9, d.light_intensity), 0.0f, 16.0f);
        d.rim_light       = clamp_f(arg_f(p, 10, d.rim_light), 0.0f, 8.0f);
        d.ambient_floor   = clamp_f(arg_f(p, 11, d.ambient_floor), 0.0f, 4.0f);
        d.fog_density     = clamp_f(arg_f(p, 12, d.fog_density), 0.0f, 8.0f);
        d.fog_r           = clamp_f(arg_f(p, 13, d.fog_r), 0.0f, 16.0f);
        d.fog_g           = clamp_f(arg_f(p, 14, d.fog_g), 0.0f, 16.0f);
        d.fog_b           = clamp_f(arg_f(p, 15, d.fog_b), 0.0f, 16.0f);
        d.onnx_path       = arg_wstr(p, 16);
        d.temporal_stab   = clamp_f(arg_f(p, 17, d.temporal_stab), 0.0f, 0.90f);
    }

    push_enqueued(p, std::move(cmd));
    SAI_MOD_CATCH(p)
}

void mod_prepare_matting(SCRIPT_MODULE_PARAM* p) {
    SAI_MOD_TRY
    AiCommand cmd{};
    cmd.op = AiOp::SmartMatting;
    SmartMattingParams& m = cmd.matting;

    if (is_param_table(p, 0)) {
        m.output_mode      = clamp_i(tbl_i(p, 0, "output_mode", m.output_mode), 0, 2);
        float sens         = tbl_f(p, 0, "sensitivity", 0.0f);
        if (sens > 0.0f) m.sensitivity = clamp_f(sens, 0.05f, 8.0f);
        float th           = tbl_f(p, 0, "threshold", 0.0f);
        if (th > 0.0f) m.threshold = clamp_f(th, 0.02f, 0.95f);
        float sf           = tbl_f(p, 0, "softness", 0.0f);
        if (sf > 0.0f) m.softness = clamp_f(sf, 0.01f, 0.80f);
        int gr             = tbl_i(p, 0, "guided_radius", 0);
        if (gr > 0) m.guided_radius = clamp_i(gr, 1, 6);
        m.edge_refine      = clamp_f(tbl_f(p, 0, "edge_refine", m.edge_refine), 0.0f, 1.0f);
        m.center_prior     = clamp_f(tbl_f(p, 0, "center_prior", m.center_prior), 0.0f, 1.0f);
        m.decontaminate    = clamp_f(tbl_f(p, 0, "decontaminate", m.decontaminate), 0.0f, 1.0f);
        m.temporal_stab    = clamp_f(tbl_f(p, 0, "temporal_stab", m.temporal_stab), 0.0f, 0.90f);
        m.use_prompt       = (tbl_i(p, 0, "use_prompt", 0) != 0);
        m.prompt_x         = clamp_f(tbl_f(p, 0, "prompt_x", m.prompt_x), 0.0f, 1.0f);
        m.prompt_y         = clamp_f(tbl_f(p, 0, "prompt_y", m.prompt_y), 0.0f, 1.0f);
        m.prompt_label     = clamp_f(tbl_f(p, 0, "prompt_label", m.prompt_label), 0.0f, 1.0f);
        m.prompt_box_w     = clamp_f(tbl_f(p, 0, "prompt_box_w", m.prompt_box_w), 0.0f, 1.0f);
        m.prompt_box_h     = clamp_f(tbl_f(p, 0, "prompt_box_h", m.prompt_box_h), 0.0f, 1.0f);
        m.downsample_ratio = clamp_f(tbl_f(p, 0, "downsample_ratio", m.downsample_ratio), 0.0f, 1.0f);
        m.reset_recurrent  = (tbl_i(p, 0, "reset_recurrent", 0) != 0);
        m.onnx_path        = tbl_wstr(p, 0, "onnx_path");
    } else {
        m.output_mode      = clamp_i(arg_i(p, 0, m.output_mode), 0, 2);
        m.sensitivity      = clamp_f(arg_f(p, 1, m.sensitivity), 0.05f, 8.0f);
        m.threshold        = clamp_f(arg_f(p, 2, m.threshold), 0.02f, 0.95f);
        m.softness         = clamp_f(arg_f(p, 3, m.softness), 0.01f, 0.80f);
        m.guided_radius    = clamp_i(arg_i(p, 4, m.guided_radius), 1, 6);
        m.edge_refine      = clamp_f(arg_f(p, 5, m.edge_refine), 0.0f, 1.0f);
        m.center_prior     = clamp_f(arg_f(p, 6, m.center_prior), 0.0f, 1.0f);
        m.decontaminate    = clamp_f(arg_f(p, 7, m.decontaminate), 0.0f, 1.0f);
        m.onnx_path        = arg_wstr(p, 8);
        m.temporal_stab    = clamp_f(arg_f(p, 9, m.temporal_stab), 0.0f, 0.90f);
        m.use_prompt       = arg_b(p, 10, false);
        m.prompt_x         = clamp_f(arg_f(p, 11, m.prompt_x), 0.0f, 1.0f);
        m.prompt_y         = clamp_f(arg_f(p, 12, m.prompt_y), 0.0f, 1.0f);
        m.prompt_label     = clamp_f(arg_f(p, 13, m.prompt_label), 0.0f, 1.0f);
        m.prompt_box_w     = clamp_f(arg_f(p, 14, m.prompt_box_w), 0.0f, 1.0f);
        m.prompt_box_h     = clamp_f(arg_f(p, 15, m.prompt_box_h), 0.0f, 1.0f);
        m.reset_recurrent  = arg_b(p, 16, false);
    }

    push_enqueued(p, std::move(cmd));
    SAI_MOD_CATCH(p)
}

void mod_prepare_denoise(SCRIPT_MODULE_PARAM* p) {
    SAI_MOD_TRY
    AiCommand cmd{};
    cmd.op = AiOp::JointDenoise;
    JointDenoiseParams& d = cmd.denoise;

    if (is_param_table(p, 0)) {
        d.strength        = clamp_f(tbl_f(p, 0, "strength", d.strength), 0.0f, 3.0f);
        float sy          = tbl_f(p, 0, "sigma_luma", 0.0f);
        if (sy > 0.0f) d.sigma_luma = clamp_f(sy, 0.01f, 2.0f);
        float sc          = tbl_f(p, 0, "sigma_chroma", 0.0f);
        if (sc > 0.0f) d.sigma_chroma = clamp_f(sc, 0.01f, 2.5f);
        int sr            = tbl_i(p, 0, "search_radius", 0);
        if (sr > 0) d.search_radius = clamp_i(sr, 1, 3);
        d.detail_preserve = clamp_f(tbl_f(p, 0, "detail_preserve", d.detail_preserve), 0.0f, 1.0f);
        d.onnx_path       = tbl_wstr(p, 0, "onnx_path");
    } else {
        d.strength        = clamp_f(arg_f(p, 0, d.strength), 0.0f, 3.0f);
        d.sigma_luma      = clamp_f(arg_f(p, 1, d.sigma_luma), 0.01f, 2.0f);
        d.sigma_chroma    = clamp_f(arg_f(p, 2, d.sigma_chroma), 0.01f, 2.5f);
        d.search_radius   = clamp_i(arg_i(p, 3, d.search_radius), 1, 3);
        d.detail_preserve = clamp_f(arg_f(p, 4, d.detail_preserve), 0.0f, 1.0f);
        d.onnx_path       = arg_wstr(p, 5);
    }

    push_enqueued(p, std::move(cmd));
    SAI_MOD_CATCH(p)
}

void mod_prepare_frame_interp(SCRIPT_MODULE_PARAM* p) {
    SAI_MOD_TRY
    AiCommand cmd{};
    cmd.op = AiOp::FrameInterp;
    FrameInterpParams& f = cmd.interp;

    if (is_param_table(p, 0)) {
        f.timestep      = clamp_f(tbl_f(p, 0, "timestep", f.timestep), 0.0f, 1.0f);
        f.reset_history = (tbl_i(p, 0, "reset_history", 0) != 0);
        f.onnx_path     = tbl_wstr(p, 0, "onnx_path");
    } else {
        f.timestep      = clamp_f(arg_f(p, 0, f.timestep), 0.0f, 1.0f);
        f.onnx_path     = arg_wstr(p, 1);
        f.reset_history = arg_b(p, 2, false);
    }

    push_enqueued(p, std::move(cmd));
    SAI_MOD_CATCH(p)
}

void mod_prepare_inpaint(SCRIPT_MODULE_PARAM* p) {
    SAI_MOD_TRY
    AiCommand cmd{};
    cmd.op = AiOp::Inpaint;
    InpaintParams& inp = cmd.inpaint;

    if (is_param_table(p, 0)) {
        inp.mask_mode    = clamp_i(tbl_i(p, 0, "mask_mode", inp.mask_mode), 0, 2);
        inp.box_x        = clamp_f(tbl_f(p, 0, "box_x", inp.box_x), 0.0f, 1.0f);
        inp.box_y        = clamp_f(tbl_f(p, 0, "box_y", inp.box_y), 0.0f, 1.0f);
        inp.box_w        = clamp_f(tbl_f(p, 0, "box_w", inp.box_w), 0.01f, 1.0f);
        inp.box_h        = clamp_f(tbl_f(p, 0, "box_h", inp.box_h), 0.01f, 1.0f);
        int it           = tbl_i(p, 0, "refine_iters", 0);
        if (it > 0) inp.refine_iters = clamp_i(it, 1, 8);
        inp.onnx_path    = tbl_wstr(p, 0, "onnx_path");
    } else {
        inp.mask_mode    = clamp_i(arg_i(p, 0, inp.mask_mode), 0, 2);
        inp.box_x        = clamp_f(arg_f(p, 1, inp.box_x), 0.0f, 1.0f);
        inp.box_y        = clamp_f(arg_f(p, 2, inp.box_y), 0.0f, 1.0f);
        inp.box_w        = clamp_f(arg_f(p, 3, inp.box_w), 0.01f, 1.0f);
        inp.box_h        = clamp_f(arg_f(p, 4, inp.box_h), 0.01f, 1.0f);
        inp.refine_iters = clamp_i(arg_i(p, 5, inp.refine_iters), 1, 8);
        inp.onnx_path    = arg_wstr(p, 6);
    }

    push_enqueued(p, std::move(cmd));
    SAI_MOD_CATCH(p)
}

void mod_inspect_model(SCRIPT_MODULE_PARAM* p) {
    SAI_MOD_TRY
    if (!p || !p->push_result_table_int) return;
    std::wstring path = arg_wstr(p, 0);
    OrtModelSpec spec{};
    const bool ok = (!path.empty() && g_gpu_engine) ? g_gpu_engine->inspect_model_spec(path, spec) : false;

    static LPCSTR kKeys[] = {
        "valid",
        "archetype",
        "input_count",
        "output_count",
        "in_channels",
        "in_width",
        "in_height",
        "in_is_fp16",
        "out_channels",
        "out_is_fp16",
        "has_secondary_in",
        "secondary_is_mask",
        "has_recurrent",
        "has_prompts",
        "has_timestep",
        "using_zerocopy"
    };
    int vals[] = {
        ok ? 1 : 0,
        static_cast<int>(spec.archetype),
        static_cast<int>(spec.input_count),
        static_cast<int>(spec.output_count),
        static_cast<int>(spec.in_channels),
        static_cast<int>(spec.in_width),
        static_cast<int>(spec.in_height),
        spec.in_is_fp16 ? 1 : 0,
        static_cast<int>(spec.out_channels),
        spec.out_is_fp16 ? 1 : 0,
        spec.has_secondary_in ? 1 : 0,
        spec.secondary_is_mask ? 1 : 0,
        spec.has_recurrent ? 1 : 0,
        spec.has_prompts ? 1 : 0,
        spec.has_timestep ? 1 : 0,
        spec.using_zerocopy ? 1 : 0
    };
    p->push_result_table_int(kKeys, vals, static_cast<int>(sizeof(vals) / sizeof(vals[0])));
    SAI_MOD_CATCH(p)
}

void mod_clear_cache(SCRIPT_MODULE_PARAM* p) {
    SAI_MOD_TRY
    if (g_cmd_queue) g_cmd_queue->clear();
    if (g_gpu_engine) g_gpu_engine->clear_vram_cache();
    if (p && p->push_result_boolean) p->push_result_boolean(true);
    SAI_MOD_CATCH(p)
}

void mod_get_capabilities(SCRIPT_MODULE_PARAM* p) {
    SAI_MOD_TRY
    if (!p || !p->push_result_table_int) return;

    DWORD host_v = g_host_version.load(std::memory_order_relaxed);
    int vram_kb  = g_gpu_engine ? static_cast<int>(g_gpu_engine->vram_used_bytes() / 1024ULL) : 0;
    int pending  = g_cmd_queue  ? g_cmd_queue->pending_count() : 0;
    int gpu_us   = g_gpu_engine ? static_cast<int>(std::llround(g_gpu_engine->last_gpu_time_ms() * 1000.0)) : 0;
    OrtCapabilities ort = g_gpu_engine ? g_gpu_engine->ort_capabilities() : OrtCapabilities{};

    static LPCSTR kKeys[] = {
        "api_version",
        "host_version",
        "shader_count",
        "has_directml",
        "has_d3d12",
        "has_ort",
        "has_dml_ep",
        "has_zerocopy_interop",
        "has_avx2_f16c",
        "last_ort_zerocopy",
        "ort_api_version",
        "cached_sessions",
        "max_vram_mb",
        "vram_used_kb",
        "gpu_time_us",
        "has_hidemenu",
        "queue_capacity",
        "queue_pending",
        "has_depth_srv",
        "has_normal_srv",
        "has_matte_srv",
        "bus_sdk_version",
        "zero_copy_hdr"
    };
    int vals[] = {
        static_cast<int>(kSmartFxApiVersion),
        static_cast<int>(host_v),
        static_cast<int>(GpuEngine::kShaderCount),
        ort.has_directml ? 1 : 0,
        ort.has_d3d12 ? 1 : 0,
        ort.has_ort ? 1 : 0,
        ort.has_dml_ep ? 1 : 0,
        ort.has_zerocopy_interop ? 1 : 0,
        ort.has_avx2_f16c ? 1 : 0,
        (g_gpu_engine && g_gpu_engine->last_ort_used_zerocopy()) ? 1 : 0,
        static_cast<int>(ort.ort_api_version),
        static_cast<int>(ort.cached_sessions),
        static_cast<int>(kDefaultMaxVramBytes / (1024ULL * 1024ULL)),
        vram_kb,
        gpu_us,
        (host_v >= kVerHideMenu) ? 1 : 0,
        static_cast<int>(CommandQueue::kCapacity),
        pending,
        (g_gpu_engine && g_gpu_engine->has_last_depth_srv()) ? 1 : 0,
        (g_gpu_engine && g_gpu_engine->has_last_normal_srv()) ? 1 : 0,
        (g_gpu_engine && g_gpu_engine->has_last_matte_srv()) ? 1 : 0,
        static_cast<int>(aul2box_bus::kBusSdkVersion),
        1
    };
    p->push_result_table_int(kKeys, vals, static_cast<int>(sizeof(vals) / sizeof(vals[0])));
    SAI_MOD_CATCH(p)
}

SCRIPT_MODULE_FUNCTION g_sai_mod_functions[] = {
    { L"prepare_anime4k",       &mod_prepare_anime4k },
    { L"prepare_depth_relight", &mod_prepare_depth_relight },
    { L"prepare_matting",       &mod_prepare_matting },
    { L"prepare_denoise",       &mod_prepare_denoise },
    { L"prepare_frame_interp",  &mod_prepare_frame_interp },
    { L"prepare_inpaint",       &mod_prepare_inpaint },
    { L"inspect_model",         &mod_inspect_model },
    { L"get_capabilities",      &mod_get_capabilities },
    { L"clear_cache",           &mod_clear_cache },
    { nullptr,                  nullptr }
};

} // namespace

SCRIPT_MODULE_TABLE g_sai_mod_table = {
    L"SmartFX Zero-Copy D3D11/D3D12 DirectML Neural Video VFX Hub v1.0.0",
    g_sai_mod_functions
};

} // namespace sai
