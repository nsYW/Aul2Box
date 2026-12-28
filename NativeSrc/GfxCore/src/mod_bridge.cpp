#include "common_gfxcore.hpp"
#include "../../PublicSDK/aul2_dispatch.hpp"
#include "../../PublicSDK/aul2_params.hpp"
#include "command_queue.hpp"
#include "gpu_engine.hpp"
#include "../../PublicSDK/gfxcore_render_api.h"
#include "sprite_batch.hpp"
#include "circular_layout.hpp"
#include "grid_entry.hpp"

// Script Module Bridge ("GfxCore_GPU")
// NON-NEGOTIABLE SAFETY RULE:
//   ZERO ID3D11Device / ID3D11DeviceContext calls anywhere in this file!
//   Every prepare_* function strictly validates Lua parameters, enqueues a GpuCommand
//   into CommandQueue under a lightweight mutex, and returns a generational 31-bit int token!

namespace gfxcore {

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

void push_enqueued(SCRIPT_MODULE_PARAM* p, const GpuCommand& cmd) {
    if (!g_cmd_queue) {
        if (p && p->set_error) p->set_error("GfxCore: plugin not initialized");
        return;
    }
    int32_t tok = g_cmd_queue->enqueue(cmd);
    if (p && p->push_result_int) {
        p->push_result_int(tok);
    }
}

// The bridge accepts only named, precompiled suite shaders. Copy all Lua
// strings now. Texture references are resolved only during the video callback.
bool resource_name(const char* s, std::wstring& out, bool writing) {
    if (!s || (!std::strcmp(s,"random") && writing)) return false;
    if (std::strcmp(s,"object") && std::strcmp(s,"tempbuffer") && std::strcmp(s,"framebuffer") &&
        std::strcmp(s,"random") && std::strncmp(s,"cache:",6) && std::strncmp(s,"resource:",9)) return false;
    wchar_t name[512]{};
    if (!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s,-1,name,512)) return false;
    out=name;
    return true;
}

void mod_prepare_shader(SCRIPT_MODULE_PARAM* p) {
    AU2_MOD_TRY
    if (!p || !p->push_result_int) return;
    auto reject = [p] { p->push_result_int(0); };
    const int argc=p->get_param_num ? p->get_param_num() : 0;
    if ((argc<8 || argc>11) || !p->get_param_string ||
        !p->get_param_array_num || !p->get_param_array_string || !p->get_param_array_double ||
        !is_param_table(p,2) || !is_param_table(p,3)) return reject();
    const int n=p->get_param_array_num(2), k=p->get_param_array_num(3);
    const int smp=arg_i(p,4,-1), x=arg_i(p,5,-1), y=arg_i(p,6,-1), z=arg_i(p,7,-1);
    if (n<0 || n>ScriptShader::MaxSources || k<0 || k>int(GpuEngine::kDynamicCbBytes/4) ||
        smp<0 || smp>5 || x<0 || x>65535 || y<0 || y>65535 ||
        (x ? (y==0 || z!=1 || int64_t(x)*y>4194304) : (y!=0 || z!=0))) return reject();
    int index=shader_index(p->get_param_string(0),x!=0);
    if (index<0) return reject();
    auto pass=std::make_shared<ScriptShader>();
    if (!resource_name(p->get_param_string(1),pass->dest,true)) return reject();
    pass->index=index; pass->sampler=UINT(smp);
    pass->groups[0]=UINT(x); pass->groups[1]=UINT(y); pass->groups[2]=UINT(z);
    // 8/10 arguments select a plain/feedback pass. A trailing owner ID
    // requests completion after the entire operation, never between steps.
    if (argc==9 || argc==11) {
        const int owner=argc-1;
        if (pass->dest!=L"object" || !p->get_param_double || !Args::numeric(p,owner)) return reject();
        const double id=p->get_param_double(owner);
        if (!(id>0 && id<=9007199254740991.0) || std::trunc(id)!=id) return reject();
        pass->final_effect=static_cast<int64_t>(id);
    }
    if (argc>=10) {
        if (x || n<1 || !is_param_table(p,9)) return reject();
        const int count=p->get_param_array_num(9);
        const int slot=arg_i(p,8,0);
        if (count<2 || count>32 || slot<1 || slot>k) return reject();
        pass->varying=slot-1;
        pass->steps.reserve(count);
        for (int i=0;i<count;++i) {
            const auto value=static_cast<float>(p->get_param_array_double(9,i));
            if (!std::isfinite(value)) return reject();
            pass->steps.push_back(value);
        }
    }
    pass->sources.resize(n);
    for (int i=0;i<n;++i)
        if (!resource_name(p->get_param_array_string(2,i),pass->sources[i],false)) return reject();
    pass->constants.reserve(k);
    for (int i=0;i<k;++i) {
        const auto v=static_cast<float>(p->get_param_array_double(3,i));
        if (!std::isfinite(v)) return reject();
        pass->constants.push_back(v);
    }
    GpuCommand cmd{};
    cmd.op=GpuOp::ScriptShader;
    cmd.shader=std::move(pass);
    push_enqueued(p,cmd);
    AU2_MOD_CATCH(p)
}

void mod_prepare_quads(SCRIPT_MODULE_PARAM* p) {
    AU2_MOD_TRY
    if (!p || !p->push_result_int) return;
    const int mode=arg_i(p,0,-1), w=arg_i(p,2,0), h=arg_i(p,3,0);
    if (!is_param_table(p,1) || w<1 || w>16384 || h<1 || h>16384 || mode<0 || mode>8 ||
        (mode>=4 && !p->get_param_table_double) ||
        g_host_version.load(std::memory_order_relaxed)<2011500) {
        p->push_result_int(0);
        return;
    }
    auto vertices=std::make_shared<quads::Vertices>();
    const int kind=arg_i(p,4,0);
    bool ok=false;
    switch (mode) {
    case 0: ok=quads::tiles(p,*vertices,w,h,kind,arg_i(p,5,0),arg_i(p,6,0)); break;
    case 1: ok=quads::sprites(p,*vertices,w,h); break;
    case 2: ok=quads::instances(p,*vertices,w,h,kind!=0); break;
    case 3: ok=quads::media(p,*vertices,w,h); break;
    case 4: ok=quads::layout({p},*vertices,w,h,kind); break;
    case 5: ok=quads::sequence({p},*vertices,w,h,kind); break;
    case 6: ok=quads::repeat({p},*vertices,w,h,kind); break;
    case 7: ok=quads::grid_entry(p,*vertices,w,h,kind,arg_i(p,5,0)); break;
    case 8: ok=quads::circular_layout({p},*vertices,w,h,kind); break;
    }
    if (!ok) { p->push_result_int(0); return; }
    if (vertices->empty()) { p->push_result_int(-1); return; }
    GpuCommand cmd{};
    cmd.op=mode==1 ? GpuOp::SpriteBatch : GpuOp::TileBatch;
    cmd.quads=std::move(vertices);
    push_enqueued(p,cmd);
    AU2_MOD_CATCH(p)
}

void mod_prepare_spectrum(SCRIPT_MODULE_PARAM* p) {
    AU2_MOD_TRY
    if (!p || !p->push_result_int) return;
    GpuCommand cmd{};
    cmd.op=GpuOp::Spectrum;
    cmd.spectrum_pulse=arg_f(p,0,0.f);
    cmd.spectrum_mode=arg_i(p,1,0)==1 ? 1u : 0u;
    const float glow=clamp_f(arg_f(p,2,0.f),0.f,16.f);
    if (glow>.01f) {
        auto passes=std::make_shared<std::vector<GpuCommand>>(2);
        (*passes)[0]=cmd;
        auto& next=(*passes)[1];
        next.op=GpuOp::KawaseBloom;
        next.bloom.mip_levels=4;
        next.bloom.radius=1.4f;
        next.bloom.threshold=.22f;
        next.bloom.intensity=glow;
        cmd.chain=std::move(passes);
    }
    push_enqueued(p,cmd);
    AU2_MOD_CATCH(p)
}

void mod_prepare_chain(SCRIPT_MODULE_PARAM* p) {
    AU2_MOD_TRY
    if (!p || !p->push_result_int) return;
    int32_t tokens[CommandQueue::kMaxPasses]{};
    int n=is_param_table(p,0) && p->get_param_array_num ? p->get_param_array_num(0) : 0;
    if (!g_cmd_queue || n<2 || n>CommandQueue::kMaxPasses || !p->get_param_array_int) {
        p->push_result_int(0);
        return;
    }
    for (int i=0;i<n;++i) tokens[i]=p->get_param_array_int(0,i);
    p->push_result_int(g_cmd_queue->combine(tokens,n));
    AU2_MOD_CATCH(p)
}

void mod_prepare_radiance_cascades(SCRIPT_MODULE_PARAM* p) {
    AU2_MOD_TRY
    GpuCommand cmd{};
    cmd.op = GpuOp::RadianceCascades;
    RadianceCascadesParams& r = cmd.rc;

    if (is_param_table(p, 0)) {
        int nc = tbl_i(p, 0, "num_cascades", 6);
        r.num_cascades   = (nc > 0) ? clamp_i(nc, 2, 8) : 6;
        float ib = tbl_f(p, 0, "interval_base", 0.0f);
        if (ib > 0.0f) r.interval_base = clamp_f(ib, 0.5f, 32.0f);
        float gi = tbl_f(p, 0, "gi_intensity", -1.0f);
        if (gi > 0.0f) r.gi_intensity = clamp_f(gi, 0.0f, 16.0f);
        float eb = tbl_f(p, 0, "emission_boost", -1.0f);
        if (eb > 0.0f) r.emission_boost = clamp_f(eb, 0.0f, 32.0f);
        float ab = tbl_f(p, 0, "absorption", -1.0f);
        if (ab > 0.0f) r.absorption = clamp_f(ab, 0.0f, 8.0f);
        r.ambient_r      = clamp_f(tbl_f(p, 0, "ambient_r", r.ambient_r), 0.0f, 16.0f);
        r.ambient_g      = clamp_f(tbl_f(p, 0, "ambient_g", r.ambient_g), 0.0f, 16.0f);
        r.ambient_b      = clamp_f(tbl_f(p, 0, "ambient_b", r.ambient_b), 0.0f, 16.0f);
        r.luma_threshold = clamp_f(tbl_f(p, 0, "threshold", r.luma_threshold), 0.0f, 16.0f);
    } else {
        r.num_cascades   = clamp_i(arg_i(p, 0, r.num_cascades), 2, 8);
        r.interval_base  = clamp_f(arg_f(p, 1, r.interval_base), 0.5f, 32.0f);
        r.gi_intensity   = clamp_f(arg_f(p, 2, r.gi_intensity), 0.0f, 16.0f);
        r.emission_boost = clamp_f(arg_f(p, 3, r.emission_boost), 0.0f, 32.0f);
        r.absorption     = clamp_f(arg_f(p, 4, r.absorption), 0.0f, 8.0f);
        r.ambient_r      = clamp_f(arg_f(p, 5, r.ambient_r), 0.0f, 16.0f);
        r.ambient_g      = clamp_f(arg_f(p, 6, r.ambient_g), 0.0f, 16.0f);
        r.ambient_b      = clamp_f(arg_f(p, 7, r.ambient_b), 0.0f, 16.0f);
        r.luma_threshold = clamp_f(arg_f(p, 8, r.luma_threshold), 0.0f, 16.0f);
    }
    push_enqueued(p, cmd);
    AU2_MOD_CATCH(p)
}

void mod_prepare_fluid_step(SCRIPT_MODULE_PARAM* p) {
    AU2_MOD_TRY
    GpuCommand cmd{};
    cmd.op = GpuOp::FluidStep;
    FluidStepParams& f = cmd.fluid;

    f.sim_id           = static_cast<int64_t>(arg_i(p, 0, 1));
    f.dt               = clamp_f(arg_f(p, 1, f.dt), 0.0005f, 0.1f);
    f.viscosity        = clamp_f(arg_f(p, 2, f.viscosity), 0.0f, 1.0f);
    f.vorticity        = clamp_f(arg_f(p, 3, f.vorticity), 0.0f, 100.0f);
    f.dissipation      = clamp_f(arg_f(p, 4, f.dissipation), 0.5f, 1.0f);
    f.pressure_iters   = clamp_i(arg_i(p, 5, f.pressure_iters), 4, 48);
    f.splat_x          = clamp_f(arg_f(p, 6, f.splat_x), 0.0f, 1.0f);
    f.splat_y          = clamp_f(arg_f(p, 7, f.splat_y), 0.0f, 1.0f);
    f.splat_fx         = clamp_f(arg_f(p, 8, f.splat_fx), -4000.0f, 4000.0f);
    f.splat_fy         = clamp_f(arg_f(p, 9, f.splat_fy), -4000.0f, 4000.0f);
    f.splat_radius     = clamp_f(arg_f(p, 10, f.splat_radius), 0.005f, 0.5f);
    f.dye_r            = clamp_f(arg_f(p, 11, f.dye_r), 0.0f, 100.0f);
    f.dye_g            = clamp_f(arg_f(p, 12, f.dye_g), 0.0f, 100.0f);
    f.dye_b            = clamp_f(arg_f(p, 13, f.dye_b), 0.0f, 100.0f);
    f.blend            = clamp_f(arg_f(p, 14, f.blend), 0.0f, 8.0f);
    f.reset            = arg_b(p, 15, f.reset);
    f.use_src_obstacle = arg_b(p, 16, f.use_src_obstacle);
    f.paired = arg_b(p, 17, false);
    f.multigrid = f.paired && !f.use_src_obstacle && arg_b(p, 19, false);
    if (is_param_table(p, 18) && p->get_param_array_num && p->get_param_array_double) {
        const int n = p->get_param_array_num(18);
        if (n < 0 || n > 7 * 1000000 || n % 7) { p->set_error("Invalid splat replay"); return; }
        auto data = std::make_shared<std::vector<FluidStepParams::Splat>>();
        data->reserve(n/7);
        auto get = [&](int i) { return safe_finite_f(p->get_param_array_double(18, i), 0); };
        for (int i = 0; i < n; i += 7)
            data->push_back({get(i),get(i+1),get(i+2),get(i+3),get(i+4),get(i+5),get(i+6)});
        f.replay = std::move(data);
    }

    push_enqueued(p, cmd);
    AU2_MOD_CATCH(p)
}

void mod_prepare_kawase_bloom(SCRIPT_MODULE_PARAM* p) {
    AU2_MOD_TRY
    GpuCommand cmd{};
    cmd.op = GpuOp::KawaseBloom;
    KawaseBloomParams& b = cmd.bloom;

    b.threshold  = clamp_f(arg_f(p, 0, b.threshold), 0.0f, 65000.0f);
    b.soft_knee  = clamp_f(arg_f(p, 1, b.soft_knee), 0.01f, 2.0f);
    b.intensity  = clamp_f(arg_f(p, 2, b.intensity), 0.0f, 16.0f);
    b.radius     = clamp_f(arg_f(p, 3, b.radius), 0.25f, 4.0f);
    b.mip_levels = clamp_i(arg_i(p, 4, b.mip_levels), 2, 7);
    b.scatter    = clamp_f(arg_f(p, 5, b.scatter), 0.05f, 0.98f);
    b.tint_r     = clamp_f(arg_f(p, 6, b.tint_r), 0.0f, 16.0f);
    b.tint_g     = clamp_f(arg_f(p, 7, b.tint_g), 0.0f, 16.0f);
    b.tint_b     = clamp_f(arg_f(p, 8, b.tint_b), 0.0f, 16.0f);

    push_enqueued(p, cmd);
    AU2_MOD_CATCH(p)
}

void mod_prepare_kuwahara(SCRIPT_MODULE_PARAM* p) {
    AU2_MOD_TRY
    GpuCommand cmd{};
    cmd.op = GpuOp::Kuwahara;
    KuwaharaParams& k = cmd.kuwahara;

    k.radius       = clamp_i(arg_i(p, 0, k.radius), 1, 10);
    k.sharpness    = clamp_f(arg_f(p, 1, k.sharpness), 1.0f, 20.0f);
    k.eccentricity = clamp_f(arg_f(p, 2, k.eccentricity), 0.0f, 1.0f);
    k.alpha_aniso  = clamp_f(arg_f(p, 3, k.alpha_aniso), 0.2f, 4.0f);

    push_enqueued(p, cmd);
    AU2_MOD_CATCH(p)
}

void mod_prepare_jfa_sdf(SCRIPT_MODULE_PARAM* p) {
    AU2_MOD_TRY
    GpuCommand cmd{};
    cmd.op = GpuOp::JfaSdf;
    JfaSdfParams& j = cmd.jfa;

    j.alpha_threshold = clamp_f(arg_f(p, 0, j.alpha_threshold), 0.001f, 0.999f);
    j.max_dist        = clamp_f(arg_f(p, 1, j.max_dist), 1.0f, 4096.0f);
    j.output_mode     = clamp_i(arg_i(p, 2, j.output_mode), 0, 2);
    j.glow_strength   = clamp_f(arg_f(p, 3, j.glow_strength), 0.0f, 32.0f);
    j.outline_width   = clamp_f(arg_f(p, 4, j.outline_width), 0.0f, 128.0f);
    j.glow_r          = clamp_f(arg_f(p, 5, j.glow_r), 0.0f, 100.0f);
    j.glow_g          = clamp_f(arg_f(p, 6, j.glow_g), 0.0f, 100.0f);
    j.glow_b          = clamp_f(arg_f(p, 7, j.glow_b), 0.0f, 100.0f);

    push_enqueued(p, cmd);
    AU2_MOD_CATCH(p)
}

void mod_prepare_lut3d_impl(SCRIPT_MODULE_PARAM* p, float def_lut_strength, float def_dispersion, int def_agx) {
    AU2_MOD_TRY
    GpuCommand cmd{};
    cmd.op = GpuOp::AgxLut3dSpectral;
    AgxSpectralParams& a = cmd.agx;

    a.lut_slot     = clamp_i(arg_i(p, 0, 0), 0, GpuEngine::kMaxLutSlots - 1);
    a.lut_strength = clamp_f(arg_f(p, 1, def_lut_strength), 0.0f, 1.0f);
    a.exposure_ev  = clamp_f(arg_f(p, 2, 0.0f), -12.0f, 12.0f);
    a.enable_agx   = clamp_i(arg_i(p, 3, def_agx), 0, 3);
    a.dispersion   = clamp_f(arg_f(p, 4, def_dispersion), -0.25f, 0.25f);
    a.vignette     = clamp_f(arg_f(p, 5, 0.0f), 0.0f, 4.0f);
    a.grain        = clamp_f(arg_f(p, 6, 0.0f), 0.0f, 1.0f);
    a.contrast     = clamp_f(arg_f(p, 7, 1.0f), 0.1f, 4.0f);
    a.saturation   = clamp_f(arg_f(p, 8, 1.0f), 0.0f, 4.0f);
    a.halation           = clamp_f(arg_f(p, 9, 0.0f), 0.0f, 4.0f);
    a.halation_tail      = clamp_f(arg_f(p, 10, 0.55f), 0.0f, 2.0f);
    a.halation_threshold = clamp_f(arg_f(p, 11, 0.85f), 0.0f, 16.0f);
    a.halation_radius    = clamp_f(arg_f(p, 12, 1.0f), 0.25f, 4.0f);
    a.halation_tint_r    = clamp_f(arg_f(p, 13, 1.00f), 0.0f, 4.0f);
    a.halation_tint_g    = clamp_f(arg_f(p, 14, 0.36f), 0.0f, 4.0f);
    a.halation_tint_b    = clamp_f(arg_f(p, 15, 0.03f), 0.0f, 4.0f);
    a.film_stock         = clamp_i(arg_i(p, 16, 0), 0, 3);
    a.gate_weave         = clamp_f(arg_f(p, 17, 0.0f), 0.0f, 1.0f);

    push_enqueued(p, cmd);
    AU2_MOD_CATCH(p)
}

void mod_prepare_lut3d(SCRIPT_MODULE_PARAM* p) {
    mod_prepare_lut3d_impl(p, 1.0f, 0.0f, 1);
}

void mod_prepare_agx_spectral(SCRIPT_MODULE_PARAM* p) {
    mod_prepare_lut3d_impl(p, 0.0f, 0.015f, 2);
}

void mod_set_lut3d(SCRIPT_MODULE_PARAM* p) {
    AU2_MOD_TRY
    if (!g_gpu_engine || !p || !p->get_param_num || p->get_param_num() < 3 ||
        !p->get_param_int || !p->get_param_array_num || !p->get_param_array_double) {
        if (p && p->push_result_boolean) p->push_result_boolean(false);
        return;
    }

    int slot = p->get_param_int(0);
    int size = p->get_param_int(1);
    if (slot < 0 || slot >= GpuEngine::kMaxLutSlots || size < 2 || size > 65) {
        if (p->set_error) p->set_error("GfxCore.set_lut3d: invalid slot (0..15) or size (2..65)");
        return;
    }

    int arr_len = p->get_param_array_num(2);
    if (arr_len <= 0) {
        if (p->set_error) p->set_error("GfxCore.set_lut3d: float_array must be a non-empty array");
        return;
    }
    size_t voxels = static_cast<size_t>(size) * static_cast<size_t>(size) * static_cast<size_t>(size);
    int stride = 0;
    if (static_cast<size_t>(arr_len) >= voxels * 4u) {
        stride = 4;
    } else if (static_cast<size_t>(arr_len) >= voxels * 3u) {
        stride = 3;
    } else {
        if (p->set_error) p->set_error("GfxCore.set_lut3d: float_array length < size^3 * 3");
        return;
    }

    std::vector<float> rgba(voxels * 4u, 1.0f);
    for (size_t i = 0; i < voxels; ++i) {
        int base = static_cast<int>(i * static_cast<size_t>(stride));
        rgba[i * 4u + 0u] = clamp_f(safe_finite_f(p->get_param_array_double(2, base + 0), 0.0f), 0.0f, 65000.0f);
        rgba[i * 4u + 1u] = clamp_f(safe_finite_f(p->get_param_array_double(2, base + 1), 0.0f), 0.0f, 65000.0f);
        rgba[i * 4u + 2u] = clamp_f(safe_finite_f(p->get_param_array_double(2, base + 2), 0.0f), 0.0f, 65000.0f);
        rgba[i * 4u + 3u] = (stride == 4)
            ? clamp_f(safe_finite_f(p->get_param_array_double(2, base + 3), 1.0f), 0.0f, 1.0f)
            : 1.0f;
    }

    bool ok = g_gpu_engine->set_lut3d_cpu(slot, size, std::move(rgba));
    if (p->push_result_boolean) p->push_result_boolean(ok);
    AU2_MOD_CATCH(p)
}

void mod_clear_vram_cache(SCRIPT_MODULE_PARAM* p) {
    AU2_MOD_TRY
    if (g_cmd_queue) g_cmd_queue->clear();
    if (g_gpu_engine) g_gpu_engine->clear_vram_cache();
    if (p && p->push_result_boolean) p->push_result_boolean(true);
    AU2_MOD_CATCH(p)
}

void mod_get_capabilities(SCRIPT_MODULE_PARAM* p) {
    AU2_MOD_TRY
    if (!p || !p->push_result_table_int) return;

    DWORD host_v = g_host_version.load(std::memory_order_relaxed);
    int vram_kb  = g_gpu_engine ? static_cast<int>(g_gpu_engine->vram_used_bytes() / 1024ULL) : 0;
    int fluids   = g_gpu_engine ? g_gpu_engine->active_fluid_count() : 0;
    int luts     = g_gpu_engine ? g_gpu_engine->loaded_lut_count() : 0;
    int pending  = g_cmd_queue  ? g_cmd_queue->pending_count() : 0;
    int last_rc  = g_gpu_engine ? static_cast<int>(g_gpu_engine->last_rc_cascades()) : 0;

    GfxCoreRenderStatsV1 totals{};
    totals.size=sizeof(totals);
    const auto* renderer=GfxCore_GetRenderAPI(1,sizeof(GfxCoreRenderAPIv1));
    const int revision=renderer && renderer->read_stats(&totals) ? 1 : 0;
    auto counter=[](uint64_t n) { return static_cast<int>(std::min<uint64_t>(n,2147483647)); };
    static LPCSTR kKeys[] = {
        "api_version",
        "host_version",
        "shader_count",
        "max_vram_mb",
        "vram_used_kb",
        "active_fluid_sims",
        "loaded_luts",
        "has_hidemenu",
        "queue_capacity",
        "queue_pending",
        "zero_copy_hdr",
        "last_rc_cascades",
        "script_shader_count",
        "render_api", "native_draws", "script_draws", "standard_draws",
        "render_fallbacks", "texture_draws", "raw_shader_passes"
    };
    int vals[] = {
        static_cast<int>(kGfxCoreApiVersion),
        static_cast<int>(host_v),
        static_cast<int>(GpuEngine::kShaderCount),
        static_cast<int>(kDefaultMaxVramBytes / (1024ULL * 1024ULL)),
        vram_kb,
        fluids,
        luts,
        (host_v >= kVerHideMenu) ? 1 : 0,
        static_cast<int>(CommandQueue::kCapacity),
        pending,
        1,
        last_rc,
        script_shader_count(),
        revision,counter(totals.native_draws),counter(totals.script_draws),
        counter(totals.standard_draws),counter(totals.fallbacks),
        counter(totals.texture_draws),counter(totals.shader_passes)
    };
    p->push_result_table_int(kKeys, vals, static_cast<int>(sizeof(vals) / sizeof(vals[0])));
    AU2_MOD_CATCH(p)
}

void mod_fluid_frame(SCRIPT_MODULE_PARAM* p) {
    AU2_MOD_TRY
    if (!p || !p->push_result_int) return;
    const int w = arg_i(p, 1, 0), h = arg_i(p, 2, 0);
    p->push_result_int(g_gpu_engine && w > 0 && h > 0
        ? g_gpu_engine->fluid_frame(arg_i(p, 0, 1), uint32_t(w), uint32_t(h), arg_b(p, 3, false), arg_b(p, 4, false)) : -1);
    AU2_MOD_CATCH(p)
}

SCRIPT_MODULE_FUNCTION g_gfxcore_mod_functions[] = {
    { L"fluid_frame", &mod_fluid_frame },
    { L"dispatch_status", &aul2_dispatch::query },
    { L"prepare_shader", &mod_prepare_shader },
    { L"prepare_spectrum", &mod_prepare_spectrum },
    { L"prepare_chain", &mod_prepare_chain },
    { L"prepare_quads", &mod_prepare_quads },
    { L"prepare_radiance_cascades", &mod_prepare_radiance_cascades },
    { L"prepare_fluid_step",        &mod_prepare_fluid_step },
    { L"prepare_kawase_bloom",      &mod_prepare_kawase_bloom },
    { L"prepare_kuwahara",          &mod_prepare_kuwahara },
    { L"prepare_jfa_sdf",           &mod_prepare_jfa_sdf },
    { L"prepare_lut3d",             &mod_prepare_lut3d },
    { L"prepare_agx_spectral",      &mod_prepare_agx_spectral },
    { L"set_lut3d",                 &mod_set_lut3d },
    { L"clear_vram_cache",          &mod_clear_vram_cache },
    { L"get_capabilities",          &mod_get_capabilities },
    { nullptr,                      nullptr }
};

}

SCRIPT_MODULE_TABLE g_gfxcore_mod_table = {
    L"GfxCore_GPU Zero-Copy HDR GPU Command Hub v1.0.0",
    g_gfxcore_mod_functions
};

}
