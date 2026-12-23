#include "common_smartfx.hpp"
#include "command_queue.hpp"
#include "gpu_engine.hpp"

// Script Module Bridge ("SmartFX")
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
        a.strength  = clamp_f(tbl_f(p, 0, "strength", a.strength), 0.0f, 4.0f);
        a.line_thin = clamp_f(tbl_f(p, 0, "line_thin", a.line_thin), 0.0f, 2.0f);
        a.deblur    = clamp_f(tbl_f(p, 0, "deblur", a.deblur), 0.0f, 3.0f);
        a.anti_ring = clamp_f(tbl_f(p, 0, "anti_ring", a.anti_ring), 0.0f, 1.0f);
        int passes  = tbl_i(p, 0, "passes", 0);
        if (passes > 0) a.passes = clamp_i(passes, 1, 2);
        a.onnx_path = tbl_wstr(p, 0, "onnx_path");
    } else {
        a.strength  = clamp_f(arg_f(p, 0, a.strength), 0.0f, 4.0f);
        a.line_thin = clamp_f(arg_f(p, 1, a.line_thin), 0.0f, 2.0f);
        a.deblur    = clamp_f(arg_f(p, 2, a.deblur), 0.0f, 3.0f);
        a.anti_ring = clamp_f(arg_f(p, 3, a.anti_ring), 0.0f, 1.0f);
        a.passes    = clamp_i(arg_i(p, 4, a.passes), 1, 2);
        a.onnx_path = arg_wstr(p, 5);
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
        m.output_mode   = clamp_i(tbl_i(p, 0, "output_mode", m.output_mode), 0, 2);
        float sens      = tbl_f(p, 0, "sensitivity", 0.0f);
        if (sens > 0.0f) m.sensitivity = clamp_f(sens, 0.05f, 8.0f);
        float th        = tbl_f(p, 0, "threshold", 0.0f);
        if (th > 0.0f) m.threshold = clamp_f(th, 0.02f, 0.95f);
        float sf        = tbl_f(p, 0, "softness", 0.0f);
        if (sf > 0.0f) m.softness = clamp_f(sf, 0.01f, 0.80f);
        int gr          = tbl_i(p, 0, "guided_radius", 0);
        if (gr > 0) m.guided_radius = clamp_i(gr, 1, 6);
        m.edge_refine   = clamp_f(tbl_f(p, 0, "edge_refine", m.edge_refine), 0.0f, 1.0f);
        m.center_prior  = clamp_f(tbl_f(p, 0, "center_prior", m.center_prior), 0.0f, 1.0f);
        m.decontaminate = clamp_f(tbl_f(p, 0, "decontaminate", m.decontaminate), 0.0f, 1.0f);
        m.onnx_path     = tbl_wstr(p, 0, "onnx_path");
    } else {
        m.output_mode   = clamp_i(arg_i(p, 0, m.output_mode), 0, 2);
        m.sensitivity   = clamp_f(arg_f(p, 1, m.sensitivity), 0.05f, 8.0f);
        m.threshold     = clamp_f(arg_f(p, 2, m.threshold), 0.02f, 0.95f);
        m.softness      = clamp_f(arg_f(p, 3, m.softness), 0.01f, 0.80f);
        m.guided_radius = clamp_i(arg_i(p, 4, m.guided_radius), 1, 6);
        m.edge_refine   = clamp_f(arg_f(p, 5, m.edge_refine), 0.0f, 1.0f);
        m.center_prior  = clamp_f(arg_f(p, 6, m.center_prior), 0.0f, 1.0f);
        m.decontaminate = clamp_f(arg_f(p, 7, m.decontaminate), 0.0f, 1.0f);
        m.onnx_path     = arg_wstr(p, 8);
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
    OrtCapabilities ort = g_gpu_engine ? g_gpu_engine->ort_capabilities() : OrtCapabilities{};

    static LPCSTR kKeys[] = {
        "api_version",
        "host_version",
        "shader_count",
        "has_directml",
        "has_ort",
        "has_dml_ep",
        "ort_api_version",
        "cached_sessions",
        "max_vram_mb",
        "vram_used_kb",
        "has_hidemenu",
        "queue_capacity",
        "queue_pending",
        "has_depth_srv",
        "has_normal_srv",
        "has_matte_srv",
        "zero_copy_hdr"
    };
    int vals[] = {
        static_cast<int>(kSmartFxApiVersion),
        static_cast<int>(host_v),
        static_cast<int>(GpuEngine::kShaderCount),
        ort.has_directml ? 1 : 0,
        ort.has_ort ? 1 : 0,
        ort.has_dml_ep ? 1 : 0,
        static_cast<int>(ort.ort_api_version),
        static_cast<int>(ort.cached_sessions),
        static_cast<int>(kDefaultMaxVramBytes / (1024ULL * 1024ULL)),
        vram_kb,
        (host_v >= kVerHideMenu) ? 1 : 0,
        static_cast<int>(CommandQueue::kCapacity),
        pending,
        (g_gpu_engine && g_gpu_engine->has_last_depth_srv()) ? 1 : 0,
        (g_gpu_engine && g_gpu_engine->has_last_normal_srv()) ? 1 : 0,
        (g_gpu_engine && g_gpu_engine->has_last_matte_srv()) ? 1 : 0,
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
    { L"get_capabilities",      &mod_get_capabilities },
    { L"clear_cache",           &mod_clear_cache },
    { nullptr,                  nullptr }
};

}

SCRIPT_MODULE_TABLE g_sai_mod_table = {
    L"SmartFX Zero-Cloud On-Device GPU AI Visual Processing Hub v1.0.0",
    g_sai_mod_functions
};

}
