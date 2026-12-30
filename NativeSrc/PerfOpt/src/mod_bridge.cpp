#include "common_opt.hpp"
#include "../../PublicSDK/aul2_dispatch.hpp"
#include "../../PublicSDK/aul2_params.hpp"
#include "command_queue.hpp"
#include "dock_panel.hpp"
#include "gpu_engine.hpp"
#include "telemetry_hub.hpp"
#include "memory_governor.hpp"

// Layer 2B: Registered Script Module "PerfOpt"
// STRICT D3D11 SAFETY RULE:
//   ZERO ID3D11DeviceContext calls anywhere in this file!
//   All prepare_* functions only validate Lua args, enqueue POD commands into OptCommandQueue,
//   and return a generational 31-bit int token for obj.effect("PerfOpt::Dispatch", "token", tok)!

namespace sopt {

namespace {

using Args = aul2_params::Arguments<g_host_ver, kVerParamType>;

float arg_f(SCRIPT_MODULE_PARAM* p, int idx, float def) noexcept {
    return Args::numeric(p,idx) && p->get_param_double ? safe_finite_f(p->get_param_double(idx), def) : def;
}

double arg_d(SCRIPT_MODULE_PARAM* p, int idx, double def) noexcept {
    if (!p || !p->get_param_num || !p->get_param_double || idx >= p->get_param_num()) return def;
    if (g_host_ver.load(std::memory_order_relaxed) >= kVerParamType && p->get_param_type) {
        PARAM_TYPE t = p->get_param_type(idx);
        if (t == PARAM_TYPE::NIL || t == PARAM_TYPE::NONE) return def;
    }
    return safe_finite(p->get_param_double(idx), def);
}

int arg_i(SCRIPT_MODULE_PARAM* p, int idx, int def) noexcept {
    return Args::integer(p,idx,def);
}

bool arg_b(SCRIPT_MODULE_PARAM* p, int idx, bool def) noexcept {
    return Args::boolean(p,idx,def);
}

const char* arg_s(SCRIPT_MODULE_PARAM* p, int idx, const char* def) noexcept {
    if (!p || !p->get_param_num || !p->get_param_string || idx >= p->get_param_num()) return def;
    if (g_host_ver.load(std::memory_order_relaxed) >= kVerParamType && p->get_param_type) {
        PARAM_TYPE t = p->get_param_type(idx);
        if (t == PARAM_TYPE::NIL || t == PARAM_TYPE::NONE) return def;
    }
    LPCSTR s = p->get_param_string(idx);
    return (s && s[0] != '\0') ? s : def;
}

void push_enqueued(SCRIPT_MODULE_PARAM* p, const OptGpuCommand& cmd) {
    if (!g_cmd_queue) {
        if (p && p->set_error) p->set_error("PerfOpt: plugin not initialized");
        return;
    }
    int32_t tok = g_cmd_queue->enqueue(cmd);
    if (p && p->push_result_int) {
        p->push_result_int(tok);
    }
}

void mod_qpc_us(SCRIPT_MODULE_PARAM* p) {
    SOPT_MOD_TRY
    const bool enabled = arg_i(p, 0, 0) != 1 || PerfDockPanel::sampling_enabled();
    const double us = enabled && g_telemetry ? g_telemetry->qpc_us() : 0.0;
    if (p && p->push_result_double) p->push_result_double(us);
    SOPT_MOD_CATCH(p)
}

void mod_record_metric(SCRIPT_MODULE_PARAM* p) {
    SOPT_MOD_TRY
    if (g_telemetry) {
        const char* name = arg_s(p, 0, "lua_script");
        double us        = arg_d(p, 1, 0.0);
        double gc_kb     = arg_d(p, 2, 0.0);
        int    draws     = arg_i(p, 3, 0);
        int    readbacks = arg_i(p, 4, 0);
        g_telemetry->record_metric(name, us, gc_kb, draws, readbacks);
    }
    if (p && p->push_result_boolean) p->push_result_boolean(true);
    SOPT_MOD_CATCH(p)
}

void mod_record_alert(SCRIPT_MODULE_PARAM* p) {
    SOPT_MOD_TRY
    if (g_telemetry) {
        int sev = arg_i(p, 0, 1);
        const char* txt = arg_s(p, 1, "");
        g_telemetry->record_alert(sev, txt);
    }
    if (p && p->push_result_boolean) p->push_result_boolean(true);
    SOPT_MOD_CATCH(p)
}

void mod_get_metrics(SCRIPT_MODULE_PARAM* p) {
    SOPT_MOD_TRY
    if (!p || !p->push_result_table_double) return;

    TelemetrySnapshot ts = g_telemetry ? g_telemetry->snapshot(0, false) : TelemetrySnapshot{};
    MemorySnapshot    ms = g_mem_gov   ? g_mem_gov->poll(false)   : MemorySnapshot{};
    double pool_kb       = g_gpu_engine ? (static_cast<double>(g_gpu_engine->pool_used_bytes()) / 1024.0) : 0.0;
    double tr_hits       = g_gpu_engine ? static_cast<double>(g_gpu_engine->transient_ring_hits()) : 0.0;
    double tr_creates    = g_gpu_engine ? static_cast<double>(g_gpu_engine->transient_ring_creates()) : 0.0;

    static LPCSTR kKeys[] = {
        "fps_est",
        "last_us",
        "ema_us",
        "p95_us",
        "max_us",
        "vram_used_mb",
        "vram_budget_mb",
        "ram_mb",
        "pool_kb",
        "evictions",
        "cache_gen",
        "total_draws",
        "total_readbacks",
        "alert_count",
        "pressure_level",
        "shader_count",
        "gpu_last_ms",
        "gpu_ema_ms",
        "gpu_p95_ms",
        "gpu_max_ms",
        "registered_plugins",
        "dxgi_trims",
        "transient_hits",
        "transient_creates"
    };
    double vals[] = {
        ts.fps_est,
        ts.last_us,
        ts.ema_us,
        ts.p95_us,
        ts.max_us,
        ms.vram_used_mb,
        ms.vram_budget_mb,
        ms.ram_working_set_mb,
        pool_kb,
        static_cast<double>(ms.evictions),
        static_cast<double>(ts.cache_gen),
        static_cast<double>(ts.total_draws),
        static_cast<double>(ts.total_readbacks),
        static_cast<double>(ts.alert_count),
        static_cast<double>(static_cast<int>(ms.pressure)),
        static_cast<double>(OptGpuEngine::kShaderCount),
        ts.last_gpu_ms,
        ts.ema_gpu_ms,
        ts.p95_gpu_ms,
        ts.max_gpu_ms,
        static_cast<double>(ts.registered_plugins),
        static_cast<double>(ms.dxgi_trims),
        tr_hits,
        tr_creates
    };
    p->push_result_table_double(kKeys, vals, static_cast<int>(sizeof(vals) / sizeof(vals[0])));
    SOPT_MOD_CATCH(p)
}

void mod_prepare_fast_blur(SCRIPT_MODULE_PARAM* p) {
    SOPT_MOD_TRY
    OptGpuCommand cmd{};
    cmd.op              = OptOp::FastBlur;
    cmd.blur.radius     = clamp_f(arg_f(p, 0, cmd.blur.radius), 0.0f, 500.0f);
    cmd.blur.aspect     = clamp_f(arg_f(p, 1, cmd.blur.aspect), -1.0f, 1.0f);
    cmd.blur.quality    = clamp_i(arg_i(p, 2, cmd.blur.quality), 0, 2);
    cmd.blur.legacy_radius = arg_b(p, 4, false);
    cmd.blur.keep_alpha = arg_b(p, 3, cmd.blur.keep_alpha);
    push_enqueued(p, cmd);
    SOPT_MOD_CATCH(p)
}

void mod_prepare_fast_glow(SCRIPT_MODULE_PARAM* p) {
    SOPT_MOD_TRY
    OptGpuCommand cmd{};
    cmd.op              = OptOp::FastGlow;
    cmd.glow.threshold  = clamp_f(arg_f(p, 0, cmd.glow.threshold), 0.0f, 65000.0f);
    cmd.glow.soft_knee  = clamp_f(arg_f(p, 1, cmd.glow.soft_knee), 0.01f, 2.0f);
    cmd.glow.intensity  = clamp_f(arg_f(p, 2, cmd.glow.intensity), 0.0f, 16.0f);
    cmd.glow.legacy_radius = arg_b(p, 9, false);
    cmd.glow.radius     = clamp_f(arg_f(p, 3, cmd.glow.radius), 1.0f, 200.0f);
    cmd.glow.blend_mode = clamp_i(arg_i(p, 4, cmd.glow.blend_mode), 0, 2);
    cmd.glow.tint_r     = clamp_f(arg_f(p, 5, cmd.glow.tint_r), 0.0f, 16.0f);
    cmd.glow.tint_g     = clamp_f(arg_f(p, 6, cmd.glow.tint_g), 0.0f, 16.0f);
    cmd.glow.tint_b     = clamp_f(arg_f(p, 7, cmd.glow.tint_b), 0.0f, 16.0f);
    cmd.glow.anamorphic = clamp_f(arg_f(p, 8, cmd.glow.anamorphic), -1.0f, 1.0f);
    push_enqueued(p, cmd);
    SOPT_MOD_CATCH(p)
}

void mod_prepare_fast_outline(SCRIPT_MODULE_PARAM* p) {
    SOPT_MOD_TRY
    OptGpuCommand cmd{};
    cmd.op                    = OptOp::FastOutline;
    cmd.outline.outline_width = clamp_f(arg_f(p, 0, cmd.outline.outline_width), 0.0f, 500.0f);
    cmd.outline.ol_r          = clamp_f(arg_f(p, 1, cmd.outline.ol_r), 0.0f, 16.0f);
    cmd.outline.ol_g          = clamp_f(arg_f(p, 2, cmd.outline.ol_g), 0.0f, 16.0f);
    cmd.outline.ol_b          = clamp_f(arg_f(p, 3, cmd.outline.ol_b), 0.0f, 16.0f);
    cmd.outline.ol_a          = clamp_f(arg_f(p, 4, cmd.outline.ol_a), 0.0f, 1.0f);
    cmd.outline.shadow_off_x  = clamp_f(arg_f(p, 5, cmd.outline.shadow_off_x), -500.0f, 500.0f);
    cmd.outline.shadow_off_y  = clamp_f(arg_f(p, 6, cmd.outline.shadow_off_y), -500.0f, 500.0f);
    cmd.outline.shadow_blur   = clamp_f(arg_f(p, 7, cmd.outline.shadow_blur), 0.0f, 200.0f);
    cmd.outline.sh_r          = clamp_f(arg_f(p, 8, cmd.outline.sh_r), 0.0f, 16.0f);
    cmd.outline.sh_g          = clamp_f(arg_f(p, 9, cmd.outline.sh_g), 0.0f, 16.0f);
    cmd.outline.sh_b          = clamp_f(arg_f(p, 10, cmd.outline.sh_b), 0.0f, 16.0f);
    cmd.outline.sh_a          = clamp_f(arg_f(p, 11, cmd.outline.sh_a), 0.0f, 1.0f);
    cmd.outline.alpha_thresh  = clamp_f(arg_f(p, 12, cmd.outline.alpha_thresh), 0.005f, 0.995f);
    push_enqueued(p, cmd);
    SOPT_MOD_CATCH(p)
}

void mod_prepare_anime4k(SCRIPT_MODULE_PARAM* p) {
    SOPT_MOD_TRY
    OptGpuCommand cmd{};
    cmd.op               = OptOp::ResizeAnime4K;
    cmd.a4k.scale        = clamp_f(arg_f(p, 0, cmd.a4k.scale), 0.1f, 4.0f);
    cmd.a4k.filter_mode  = clamp_i(arg_i(p, 1, cmd.a4k.filter_mode), 0, 3);
    cmd.a4k.a4k_strength = clamp_f(arg_f(p, 2, cmd.a4k.a4k_strength), 0.0f, 2.0f);
    cmd.a4k.line_thin    = clamp_f(arg_f(p, 3, cmd.a4k.line_thin), 0.0f, 1.0f);
    cmd.a4k.anti_ring    = clamp_f(arg_f(p, 4, cmd.a4k.anti_ring), 0.0f, 1.0f);
    cmd.a4k.cas_hdr_mode = arg_b(p, 5, true);
    push_enqueued(p, cmd);
    SOPT_MOD_CATCH(p)
}

void mod_prepare_cas(SCRIPT_MODULE_PARAM* p) {
    SOPT_MOD_TRY
    OptGpuCommand cmd{};
    cmd.op               = OptOp::ResizeAnime4K;
    cmd.a4k.filter_mode  = 3;
    cmd.a4k.a4k_strength = clamp_f(arg_f(p, 0, 0.85f), 0.0f, 1.0f);
    cmd.a4k.cas_hdr_mode = arg_b(p, 1, true);
    cmd.a4k.scale        = clamp_f(arg_f(p, 2, 1.0f), 0.1f, 4.0f);
    push_enqueued(p, cmd);
    SOPT_MOD_CATCH(p)
}

void mod_prepare_oklab_key(SCRIPT_MODULE_PARAM* p) {
    SOPT_MOD_TRY
    OptGpuCommand cmd{};
    cmd.op             = OptOp::OklabKey;
    cmd.key.key_r      = clamp_f(arg_f(p, 0, cmd.key.key_r), 0.0f, 16.0f);
    cmd.key.key_g      = clamp_f(arg_f(p, 1, cmd.key.key_g), 0.0f, 16.0f);
    cmd.key.key_b      = clamp_f(arg_f(p, 2, cmd.key.key_b), 0.0f, 16.0f);
    cmd.key.tolerance  = clamp_f(arg_f(p, 3, cmd.key.tolerance), 0.005f, 1.0f);
    cmd.key.softness   = clamp_f(arg_f(p, 4, cmd.key.softness), 0.001f, 0.5f);
    cmd.key.despill    = clamp_f(arg_f(p, 5, cmd.key.despill), 0.0f, 1.0f);
    cmd.key.feather    = clamp_f(arg_f(p, 6, cmd.key.feather), 0.0f, 8.0f);
    cmd.key.choke      = clamp_f(arg_f(p, 7, cmd.key.choke), -4.0f, 4.0f);
    cmd.key.view_matte = arg_b(p, 8, cmd.key.view_matte);
    push_enqueued(p, cmd);
    SOPT_MOD_CATCH(p)
}

void mod_prepare_noise_grain(SCRIPT_MODULE_PARAM* p) {
    SOPT_MOD_TRY
    OptGpuCommand cmd{};
    cmd.op             = OptOp::NoiseGrain;
    cmd.noise.mode     = clamp_i(arg_i(p, 0, cmd.noise.mode), 0, 4);
    if (cmd.noise.mode == 4) cmd.noise.strength = 1.0f;
    cmd.noise.strength = clamp_f(arg_f(p, 1, cmd.noise.strength), 0.0f, 4.0f);
    cmd.noise.scale    = clamp_f(arg_f(p, 2, cmd.noise.scale), 1.0f, 512.0f);
    cmd.noise.octaves  = clamp_i(arg_i(p, 3, cmd.noise.octaves), 1, 6);
    cmd.noise.speed    = clamp_f(arg_f(p, 4, cmd.noise.speed), 0.0f, 20.0f);
    cmd.noise.chroma   = clamp_f(arg_f(p, 5, cmd.noise.chroma), 0.0f, 1.0f);
    cmd.noise.seed     = arg_i(p, 6, cmd.noise.seed);
    if (cmd.noise.mode == 4) {
        auto& n = cmd.noise;
        n.kind        = arg_i(p, 7, n.kind);
        n.output      = arg_i(p, 8, n.output);
        n.roughness   = arg_f(p, 9, n.roughness);
        n.evolution   = arg_f(p, 10, n.evolution);
        n.loop_frames = arg_i(p, 11, n.loop_frames);
        n.stretch     = arg_f(p, 12, n.stretch);
        n.offset_x    = arg_f(p, 13, n.offset_x);
        n.offset_y    = arg_f(p, 14, n.offset_y);
        n.contrast    = arg_f(p, 15, n.contrast);
        n.threshold   = arg_f(p, 16, n.threshold);
        n.softness    = arg_f(p, 17, n.softness);
        n.invert      = arg_b(p, 18, n.invert);
    }
    push_enqueued(p, cmd);
    SOPT_MOD_CATCH(p)
}

void mod_prepare_stats(SCRIPT_MODULE_PARAM* p) {
    SOPT_MOD_TRY
    OptGpuCommand cmd{};
    cmd.op                    = OptOp::ReduceStats;
    cmd.stats.alpha_threshold = clamp_f(arg_f(p, 0, cmd.stats.alpha_threshold), 0.0f, 1.0f);
    push_enqueued(p, cmd);
    SOPT_MOD_CATCH(p)
}

void mod_get_last_stats(SCRIPT_MODULE_PARAM* p) {
    SOPT_MOD_TRY
    GpuStatsResult st = g_gpu_engine ? g_gpu_engine->last_stats() : GpuStatsResult{};

    if (p && p->push_result_table_double) {
        static LPCSTR kKeys[] = {
            "min_x",
            "min_y",
            "max_x",
            "max_y",
            "mean_luma",
            "max_luma",
            "alpha_pixels",
            "total_pixels",
            "non_finite_pixels",
            "valid"
        };
        double vals[] = {
            static_cast<double>(st.min_x),
            static_cast<double>(st.min_y),
            static_cast<double>(st.max_x),
            static_cast<double>(st.max_y),
            st.mean_luma,
            st.max_luma,
            static_cast<double>(st.alpha_pixels),
            static_cast<double>(st.total_pixels),
            static_cast<double>(st.non_finite_pixels),
            st.valid ? 1.0 : 0.0
        };
        p->push_result_table_double(kKeys, vals, static_cast<int>(sizeof(vals) / sizeof(vals[0])));
    }
    if (p && p->push_result_array_int) {
        int hist_i[256];
        for (int i = 0; i < 256; ++i) {
            hist_i[i] = static_cast<int>(st.hist[static_cast<size_t>(i)]);
        }
        p->push_result_array_int(hist_i, 256);
    }
    SOPT_MOD_CATCH(p)
}

void mod_get_last_histogram(SCRIPT_MODULE_PARAM* p) {
    SOPT_MOD_TRY
    GpuStatsResult st = g_gpu_engine ? g_gpu_engine->last_stats() : GpuStatsResult{};
    if (p && p->push_result_array_int) {
        int hist_i[256];
        for (int i = 0; i < 256; ++i) {
            hist_i[i] = static_cast<int>(st.hist[static_cast<size_t>(i)]);
        }
        p->push_result_array_int(hist_i, 256);
    }
    SOPT_MOD_CATCH(p)
}

// 14. purge_caches() -> safe VRAM pool eviction (arms ClearState()+Flush()) + notifies cooperative bus
void mod_purge_caches(SCRIPT_MODULE_PARAM* p) {
    SOPT_MOD_TRY
    perform_coordinated_purge(2);
    if (p && p->push_result_boolean) p->push_result_boolean(true);
    SOPT_MOD_CATCH(p)
}

void mod_get_capabilities(SCRIPT_MODULE_PARAM* p) {
    SOPT_MOD_TRY
    if (!p || !p->push_result_table_int) return;
    DWORD ver = g_host_ver.load(std::memory_order_relaxed);
    int pool_kb = g_gpu_engine ? static_cast<int>(g_gpu_engine->pool_used_bytes() / 1024ULL) : 0;

    static LPCSTR kKeys[] = {
        "api_version",
        "host_version",
        "shader_count",
        "max_vram_mb",
        "pool_kb",
        "has_hidemenu",
        "has_read_section",
        "has_event_listener",
        "has_d3d_device",
        "zero_copy_hdr",
        "has_fractal_noise"
    };
    int vals[] = {
        static_cast<int>(kApiVersion),
        static_cast<int>(ver),
        static_cast<int>(OptGpuEngine::kShaderCount),
        static_cast<int>(kDefaultVramCap / (1024ULL * 1024ULL)),
        pool_kb,
        (ver >= kVerHideMenu)      ? 1 : 0,
        (ver >= kVerReadSection)   ? 1 : 0,
        (ver >= kVerEventListener) ? 1 : 0,
        (ver >= kVerGetD3DDevice)  ? 1 : 0,
        1,
        1
    };
    static_assert(std::size(kKeys) == std::size(vals));
    p->push_result_table_int(kKeys, vals, static_cast<int>(sizeof(vals) / sizeof(vals[0])));
    SOPT_MOD_CATCH(p)
}

SCRIPT_MODULE_FUNCTION g_sopt_mod_functions[] = {
    { L"dispatch_status", &aul2_dispatch::query },
    { L"qpc_us",               &mod_qpc_us },
    { L"record_metric",        &mod_record_metric },
    { L"record_alert",         &mod_record_alert },
    { L"get_metrics",          &mod_get_metrics },
    { L"prepare_fast_blur",    &mod_prepare_fast_blur },
    { L"prepare_fast_glow",    &mod_prepare_fast_glow },
    { L"prepare_fast_outline", &mod_prepare_fast_outline },
    { L"prepare_anime4k",      &mod_prepare_anime4k },
    { L"prepare_cas",          &mod_prepare_cas },
    { L"prepare_oklab_key",    &mod_prepare_oklab_key },
    { L"prepare_noise_grain",  &mod_prepare_noise_grain },
    { L"prepare_stats",        &mod_prepare_stats },
    { L"get_last_stats",       &mod_get_last_stats },
    { L"get_last_histogram",   &mod_get_last_histogram },
    { L"purge_caches",         &mod_purge_caches },
    { L"get_capabilities",     &mod_get_capabilities },
    { nullptr,                 nullptr }
};

}

SCRIPT_MODULE_TABLE g_sopt_mod_table = {
    L"PerfOpt Zero-Hook Performance Runtime & GPU Fast-Path Module v1.0.0",
    g_sopt_mod_functions
};

}
