#include "common_colorio.hpp"
#include "../../PublicSDK/aul2_dispatch.hpp"
#include "../../PublicSDK/aul2_params.hpp"
#include "command_queue.hpp"
#include "gpu_engine.hpp"
#include "hdr_codecs.hpp"
#include "../../PublicSDK/aul2box_bus.hpp"

namespace scio {

namespace {

using Args = aul2_params::Arguments<g_host_ver, kVerParamType>;

float arg_f(SCRIPT_MODULE_PARAM* p, int idx, float def) noexcept {
    return Args::numeric(p,idx) && p->get_param_double ? safe_finite_f(p->get_param_double(idx), def) : def;
}

int arg_i(SCRIPT_MODULE_PARAM* p, int idx, int def) noexcept {
    return Args::integer(p,idx,def);
}

bool arg_b(SCRIPT_MODULE_PARAM* p, int idx, bool def) noexcept {
    return Args::boolean(p,idx,def);
}

std::string arg_s(SCRIPT_MODULE_PARAM* p, int idx) {
    if (!p || !p->get_param_num || !p->get_param_string || idx >= p->get_param_num()) return {};
    if (g_host_ver.load(std::memory_order_relaxed) >= kVerParamType && p->get_param_type) {
        PARAM_TYPE t = p->get_param_type(idx);
        if (t != PARAM_TYPE::STRING) return {};
    }
    LPCSTR s = p->get_param_string(idx);
    return (s && s[0] != '\0') ? std::string(s) : std::string{};
}

void push_enqueued(SCRIPT_MODULE_PARAM* p, const ColorGpuCommand& cmd) {
    if (!g_cmd_queue) {
        if (p && p->set_error) p->set_error("ColorIO: plugin not initialized");
        return;
    }
    int32_t tok = g_cmd_queue->enqueue(cmd);
    if (p && p->push_result_int) {
        p->push_result_int(tok);
    }
}

void mod_prepare_aces_grade(SCRIPT_MODULE_PARAM* p) {
    SCIO_MOD_TRY
    ColorGpuCommand cmd{};
    cmd.op                 = ColorOp::AcesLogGrade;
    if (Args::typed(p) && p->get_param_num && p->get_param_num() == 3 &&
        p->get_param_type(0) == PARAM_TYPE::STRING) {
        const int look = clamp_i(arg_i(p, 2, 0), 0, 3);
        cmd.aces.look_only = static_cast<uint32_t>(look + 1);
        cmd.aces.lut_strength = clamp_f(arg_f(p, 1, 1.0f), 0.0f, 1.0f);
        if (look == 0) {
            cmd.aces.lut_path = utf8_to_wide(arg_s(p, 0).c_str());
            if (cmd.aces.lut_path.empty()) {
                if (p->push_result_int) p->push_result_int(0);
                return;
            }
        }
        push_enqueued(p, cmd);
        return;
    }
    cmd.aces.idt_mode      = clamp_i(arg_i(p, 0,  0), 0, 9);
    cmd.aces.odt_mode      = clamp_i(arg_i(p, 1,  2), 0, static_cast<int>(kMaxOdtMode));
    cmd.aces.exposure_ev   = clamp_f(arg_f(p, 2,  0.0f), -12.0f, 12.0f);
    cmd.aces.temperature   = clamp_f(arg_f(p, 3,  0.0f),  -1.0f,  1.0f);
    cmd.aces.tint          = clamp_f(arg_f(p, 4,  0.0f),  -1.0f,  1.0f);
    cmd.aces.contrast      = clamp_f(arg_f(p, 5,  1.0f),   0.05f, 4.0f);
    cmd.aces.shadow_bal    = clamp_f(arg_f(p, 6,  0.0f),  -4.0f,  4.0f);
    cmd.aces.midtone_bal   = clamp_f(arg_f(p, 7,  0.0f),  -4.0f,  4.0f);
    cmd.aces.highlight_bal = clamp_f(arg_f(p, 8,  0.0f),  -4.0f,  4.0f);
    cmd.aces.saturation    = clamp_f(arg_f(p, 9,  1.0f),   0.0f,  4.0f);

    cmd.aces.lift_r        = clamp_f(arg_f(p, 10, 0.0f), -1.0f, 1.0f);
    cmd.aces.lift_g        = clamp_f(arg_f(p, 11, 0.0f), -1.0f, 1.0f);
    cmd.aces.lift_b        = clamp_f(arg_f(p, 12, 0.0f), -1.0f, 1.0f);
    cmd.aces.lift_master   = clamp_f(arg_f(p, 13, 0.0f), -1.0f, 1.0f);

    cmd.aces.gamma_r       = clamp_f(arg_f(p, 14, 1.0f), 0.1f, 5.0f);
    cmd.aces.gamma_g       = clamp_f(arg_f(p, 15, 1.0f), 0.1f, 5.0f);
    cmd.aces.gamma_b       = clamp_f(arg_f(p, 16, 1.0f), 0.1f, 5.0f);
    cmd.aces.gamma_master  = clamp_f(arg_f(p, 17, 1.0f), 0.1f, 5.0f);

    cmd.aces.gain_r        = clamp_f(arg_f(p, 18, 1.0f), 0.0f, 8.0f);
    cmd.aces.gain_g        = clamp_f(arg_f(p, 19, 1.0f), 0.0f, 8.0f);
    cmd.aces.gain_b        = clamp_f(arg_f(p, 20, 1.0f), 0.0f, 8.0f);
    cmd.aces.gain_master   = clamp_f(arg_f(p, 21, 1.0f), 0.0f, 8.0f);

    for (int i = 0; i < 6; ++i) {
        cmd.aces.hvh[i] = clamp_f(arg_f(p, 22 + i, 0.0f), -180.0f, 180.0f);
        cmd.aces.hvs[i] = clamp_f(arg_f(p, 28 + i, 0.0f),   -1.0f,   2.0f);
    }
    cmd.aces.sat_shadow    = clamp_f(arg_f(p, 34, 0.0f), -1.0f, 2.0f);
    cmd.aces.sat_highlight = clamp_f(arg_f(p, 35, 0.0f), -1.0f, 2.0f);
    cmd.aces.mix           = clamp_f(arg_f(p, 36, 1.0f),  0.0f, 1.0f);

    // Optional v2 extended arguments (100% backward compatible with 37-arg calls)
    cmd.aces.offset_r      = clamp_f(arg_f(p, 37, 0.0f), -1.0f, 1.0f);
    cmd.aces.offset_g      = clamp_f(arg_f(p, 38, 0.0f), -1.0f, 1.0f);
    cmd.aces.offset_b      = clamp_f(arg_f(p, 39, 0.0f), -1.0f, 1.0f);
    cmd.aces.offset_master = clamp_f(arg_f(p, 40, 0.0f), -1.0f, 1.0f);
    // Missing peak on pre-v2 calls retains automatic HDR. Explicit numbers are literal.
    cmd.measure_graded = arg_i(p,46,0)!=0;
    cmd.scopes.use_oklab_vector = arg_i(p,47,0)!=0;
    cmd.scopes.is_linear_in = cmd.aces.odt_mode==0;
    cmd.aces.legacy_peak   = arg_i(p, 45, 0) != 0;
    cmd.aces.peak_nits     = clamp_f(arg_f(p, 41, 1000.0f), 100.0f, 10000.0f);

    std::string lut_utf8   = arg_s(p, 42);
    if (!lut_utf8.empty()) {
        cmd.aces.lut_path = utf8_to_wide(lut_utf8.c_str());
    }
    cmd.aces.lut_strength  = clamp_f(arg_f(p, 43, 0.0f), 0.0f, 1.0f);
    cmd.aces.lut_space     = clamp_i(arg_i(p, 44, 0), 0, 1);

    push_enqueued(p, cmd);
    SCIO_MOD_CATCH(p)
}

void mod_prepare_scopes(SCRIPT_MODULE_PARAM* p) {
    SCIO_MOD_TRY
    ColorGpuCommand cmd{};
    cmd.op                      = ColorOp::GpuScopes;
    cmd.scopes.use_oklab_vector = arg_b(p, 0, false);
    cmd.scopes.is_linear_in     = arg_b(p, 1, false);
    cmd.scopes.hdr_ceiling      = clamp_f(arg_f(p, 2, 1.25f), 1.0f, 16.0f);
    cmd.scopes.stride           = clamp_i(arg_i(p, 3, 1), 1, 8);
    cmd.scopes.display_mode     = clamp_i(arg_i(p, 4, -1), -1, 4);

    push_enqueued(p, cmd);
    SCIO_MOD_CATCH(p)
}

void mod_get_capabilities(SCRIPT_MODULE_PARAM* p) {
    SCIO_MOD_TRY
    if (!p || !p->push_result_table_int) return;

    const DWORD ver = g_host_ver.load(std::memory_order_relaxed);
    const int pool_kb = g_gpu_engine ? static_cast<int>(g_gpu_engine->pool_used_bytes() / 1024ULL) : 0;
    const auto bus = aul2box_bus::probe_capabilities();

    static LPCSTR kKeys[] = {
        "api_version",
        "host_version",
        "shader_count",
        "idt_count",
        "odt_count",
        "pool_kb",
        "has_hidemenu",
        "has_exr_rle",
        "has_exr_zip",
        "has_exr_tiled",
        "has_exr_aov",
        "has_cube_lut3d",
        "has_aces2_jmh",
        "has_async_scopes",
        "has_hdr_rgbe",
        "has_pfm",
        "has_opt_bus",
        "has_shared_depth",
        "has_shared_flow",
        "zero_copy_hdr",
        "has_direct_look",
        "has_graded_scopes"
    };
    int vals[] = {
        static_cast<int>(kApiVersion),
        static_cast<int>(ver),
        static_cast<int>(ColorGpuEngine::kShaderCount),
        10,
        static_cast<int>(kMaxOdtMode + 1u),
        pool_kb,
        (ver >= kVerHideMenu) ? 1 : 0,
        1,
        1,
        1,
        1,
        1,
        1,
        1,
        1,
        1,
        bus.has_opt_memory_bus ? 1 : 0,
        (bus.has_3d_depth || bus.has_ai_depth) ? 1 : 0,
        bus.has_comp_flow ? 1 : 0,
        1,
        Args::typed(p) ? 1 : 0,
        1
    };
    static_assert(sizeof(vals) / sizeof(vals[0]) == sizeof(kKeys) / sizeof(kKeys[0]));
    p->push_result_table_int(kKeys, vals, static_cast<int>(sizeof(vals) / sizeof(vals[0])));
    SCIO_MOD_CATCH(p)
}

void mod_clear_cache(SCRIPT_MODULE_PARAM* p) {
    SCIO_MOD_TRY
    if (g_cmd_queue) g_cmd_queue->clear();
    if (g_gpu_engine) g_gpu_engine->request_purge();
    if (p && p->push_result_boolean) p->push_result_boolean(true);
    SCIO_MOD_CATCH(p)
}

void mod_get_last_scope_stats(SCRIPT_MODULE_PARAM* p) {
    SCIO_MOD_TRY
    if (!p || !p->push_result_table_double) return;
    ScopeSnapshot s = g_gpu_engine ? g_gpu_engine->latest_scopes() : ScopeSnapshot{};

    int wf_nz = 0, pr_nz = 0, pg_nz = 0, pb_nz = 0, vec_nz = 0, cie_nz = 0;
    for (uint32_t v : s.waveform)    if (v > 0u) ++wf_nz;
    for (uint32_t v : s.parade_r)    if (v > 0u) ++pr_nz;
    for (uint32_t v : s.parade_g)    if (v > 0u) ++pg_nz;
    for (uint32_t v : s.parade_b)    if (v > 0u) ++pb_nz;
    for (uint32_t v : s.vectorscope) if (v > 0u) ++vec_nz;
    for (uint32_t v : s.cie1931)     if (v > 0u) ++cie_nz;

    static LPCSTR kKeys[] = {
        "valid",
        "total_pixels",
        "hdr_over100_pixels",
        "clip_zero_pixels",
        "non_finite_pixels",
        "max_luma",
        "max_r",
        "max_g",
        "max_b",
        "mean_luma",
        "waveform_nonzero",
        "parade_r_nonzero",
        "parade_g_nonzero",
        "parade_b_nonzero",
        "vector_nonzero",
        "cie_nonzero",
        "frame_seq"
    };
    double vals[] = {
        s.valid ? 1.0 : 0.0,
        static_cast<double>(s.total_pixels),
        static_cast<double>(s.hdr_over100_pixels),
        static_cast<double>(s.clip_zero_pixels),
        static_cast<double>(s.non_finite_pixels),
        static_cast<double>(s.max_luma),
        static_cast<double>(s.max_r),
        static_cast<double>(s.max_g),
        static_cast<double>(s.max_b),
        s.mean_luma,
        static_cast<double>(wf_nz),
        static_cast<double>(pr_nz),
        static_cast<double>(pg_nz),
        static_cast<double>(pb_nz),
        static_cast<double>(vec_nz),
        static_cast<double>(cie_nz),
        static_cast<double>(s.frame_seq)
    };
    p->push_result_table_double(kKeys, vals, static_cast<int>(sizeof(vals) / sizeof(vals[0])));
    SCIO_MOD_CATCH(p)
}

void mod_get_project_prefs(SCRIPT_MODULE_PARAM* p) {
    SCIO_MOD_TRY
    if (!p || !p->push_result_table_int) return;
    ProjectColorPrefs pr = get_project_prefs();
    static LPCSTR kKeys[] = {
        "default_idt",
        "default_odt",
        "scope_mode",
        "scope_vector_oklab",
        "exr_compression",
        "exr_half_float"
    };
    int vals[] = {
        pr.default_idt,
        pr.default_odt,
        pr.scope_mode,
        pr.scope_vector_oklab ? 1 : 0,
        pr.exr_compression,
        pr.exr_half_float ? 1 : 0
    };
    p->push_result_table_int(kKeys, vals, static_cast<int>(sizeof(vals) / sizeof(vals[0])));
    SCIO_MOD_CATCH(p)
}

void mod_set_exr_aov_layer(SCRIPT_MODULE_PARAM* p) {
    SCIO_MOD_TRY
    std::string layer = arg_s(p, 0);
    ProjectColorPrefs pr = get_project_prefs();
    pr.exr_aov_layer = layer.empty() ? "RGB" : layer;
    set_project_prefs(pr);
    if (p && p->push_result_boolean) p->push_result_boolean(true);
    SCIO_MOD_CATCH(p)
}

void mod_list_exr_layers(SCRIPT_MODULE_PARAM* p) {
    SCIO_MOD_TRY
    std::string path_u8 = arg_s(p, 0);
    std::vector<std::string> layers;
    if (!path_u8.empty()) {
        list_exr_layers(utf8_to_wide(path_u8.c_str()).c_str(), layers);
    }
    std::string joined;
    for (size_t i = 0; i < layers.size(); ++i) {
        if (i > 0) joined.push_back(',');
        joined += layers[i];
    }
    if (p && p->push_result_string) p->push_result_string(joined.c_str());
    SCIO_MOD_CATCH(p)
}

SCRIPT_MODULE_FUNCTION g_scio_mod_functions[] = {
    { L"dispatch_status", &aul2_dispatch::query },
    { L"prepare_aces_grade",   &mod_prepare_aces_grade },
    { L"prepare_scopes",       &mod_prepare_scopes },
    { L"get_capabilities",     &mod_get_capabilities },
    { L"clear_cache",          &mod_clear_cache },
    { L"get_last_scope_stats", &mod_get_last_scope_stats },
    { L"get_project_prefs",    &mod_get_project_prefs },
    { L"set_exr_aov_layer",    &mod_set_exr_aov_layer },
    { L"list_exr_layers",      &mod_list_exr_layers },
    { nullptr,                 nullptr }
};

} // namespace

SCRIPT_MODULE_TABLE g_scio_mod_table = {
    L"ColorIO ACES 2.0 / Wide-Gamut AP1 / .cube 3D LUT / Async GPU Scopes & EXR ZIP+AOV Module v1.0.0",
    g_scio_mod_functions
};

} // namespace scio
