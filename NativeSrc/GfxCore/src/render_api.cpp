#include "gpu_engine.hpp"
#include "../../PublicSDK/gfxcore_render.hpp"
#include <cmath>

namespace gfxcore {
const char* describe_shader(uint32_t, uint32_t*) noexcept;
namespace {
struct Counters {
    std::atomic<uint64_t> native{}, script{}, standard{}, fallback{}, texture{}, shader{};
} calls;

int32_t stats(GfxCoreRenderStatsV1* out) noexcept {
    if (!out || out->size!=sizeof(*out)) return 0;
    *out={sizeof(*out),0,calls.native.load(),calls.script.load(),calls.standard.load(),
          calls.fallback.load(),calls.texture.load(),calls.shader.load()};
    return 1;
}
int32_t record(std::atomic<uint64_t>& counter,bool committed) noexcept {
    (committed ? counter : calls.fallback).fetch_add(1,std::memory_order_relaxed);
    return committed;
}
template<class Fn, class... Args>
int32_t finish(std::atomic<uint64_t>& counter,const char* symbol,FILTER_PROC_VIDEO* v,Args... args) noexcept {
    // Mesh3D uses the host's continue/stop convention. The public API
    // reports a committed draw instead. Never resubmit after a decline.
    bool committed=false;
    if (v && g_host_version.load(std::memory_order_relaxed)>=2011800) {
        if (auto f=aul2box_bus::resolve_symbol<Fn>(aul2box_bus::kModMesh3D,symbol))
            committed=!f(v,args...);
    }
    return record(counter,committed);
}
int32_t native(FILTER_PROC_VIDEO* v,const wchar_t* owner) noexcept {
    return finish<bool(*)(FILTER_PROC_VIDEO*,LPCWSTR) noexcept>(calls.native,"Mesh3D_FinishFrameV1",v,owner);
}
int32_t script(FILTER_PROC_VIDEO* v,int64_t owner) noexcept {
    return finish<bool(*)(FILTER_PROC_VIDEO*,int64_t) noexcept>(calls.script,"Mesh3D_FinishScriptV1",v,owner);
}
int32_t standard(FILTER_PROC_VIDEO* v) noexcept {
    return finish<bool(*)(FILTER_PROC_VIDEO*) noexcept>(calls.standard,"Mesh3D_FinishStandardV1",v);
}
int32_t composite(const GfxCoreLayerV1* layer) noexcept {
    using Fn=int32_t (*)(const GfxCoreLayerV1*) noexcept;
    if (!layer || layer->size!=sizeof(*layer)) return 0;
    auto f=aul2box_bus::resolve_symbol<Fn>(aul2box_bus::kModMesh3D,"Mesh3D_CompositeV1");
    if (!f || !f(layer)) return 0;
    calls.texture.fetch_add(1,std::memory_order_relaxed);
    return 1;
}

int32_t execute(const GfxCorePassV1* p) noexcept {
    try {
        if (!g_gpu_engine || !p || p->size!=sizeof(*p) || !p->destination ||
            !p->name || p->sampler>5 || p->source_count>ScriptShader::MaxSources ||
            p->constant_count>GpuEngine::kDynamicCbBytes/sizeof(float) ||
            (p->source_count && !p->sources) || (p->constant_count && !p->constants) ||
            p->groups_x>65535 || p->groups_y>65535 ||
            ((!p->groups_x)!=(!p->groups_y)) || uint64_t(p->groups_x)*p->groups_y>4194304) return 0;
        ScriptShader pass;
        pass.index=shader_index(p->name,p->groups_x!=0);
        if (pass.index<0) return 0;
        pass.sampler=p->sampler;
        pass.groups[0]=p->groups_x;
        pass.groups[1]=p->groups_y;
        pass.groups[2]=1;
        for (uint32_t i=0;i<p->constant_count;++i)
            if (!std::isfinite(p->constants[i])) return 0;
        if (!g_gpu_engine->execute_script(nullptr,pass,p)) return 0;
        calls.shader.fetch_add(1,std::memory_order_relaxed);
        return 1;
    } catch (...) { return 0; }
}
const GfxCoreRenderAPIv1 api{1,sizeof(GfxCoreRenderAPIv1),native,script,standard,composite,
                             execute,describe_shader,stats};
} // namespace
} // namespace gfxcore

extern "C" int32_t GfxCore_DrawStandardV1(FILTER_PROC_VIDEO* video,aul2box::StandardFinish draw) noexcept {
    if (!gfxcore::g_gpu_engine) return 0;
    // Borrowed from the calling Mesh3D module. That code performs the
    // same group and effect ownership checks as the public API.
    const bool committed=video && draw && gfxcore::g_host_version.load(std::memory_order_relaxed)>=2011800 &&
                         !draw(video);
    return gfxcore::record(gfxcore::calls.standard,committed);
}

extern "C" const GfxCoreRenderAPIv1* GfxCore_GetRenderAPI(uint32_t version,uint32_t size) {
    if (version!=1 || size!=sizeof(GfxCoreRenderAPIv1) || !gfxcore::g_gpu_engine) return nullptr;
    return &gfxcore::api;
}
