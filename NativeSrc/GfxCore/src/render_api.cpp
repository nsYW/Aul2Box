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
        if (!g_gfxcore_enabled.load(std::memory_order_relaxed)) return 0;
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
bool draw_script_polys(FILTER_PROC_VIDEO* v,const GpuCommand& cmd) {
    if (!v || !v->object || !g_gpu_engine) return false;
    if (v->get_camera_mode && v->get_camera_mode()!=CAMERA_MODE::OFF) {
        if (bool(cmd.colors)==bool(cmd.quads)) return false;
        using Draw=bool(*)(FILTER_PROC_VIDEO*,int64_t,unsigned,unsigned,const void*,unsigned,unsigned) noexcept;
        auto draw=aul2box_bus::resolve_symbol<Draw>(aul2box_bus::kModMesh3D,"Mesh3D_DrawScriptCameraV1");
        unsigned flags=(cmd.force_blend ? 1u : 0u)|(cmd.continuation ? 2u : 0u)|(cmd.sprite_billboard<<5)|
                       (cmd.camera_order ? 128u : 0u);
        const void* data=nullptr;
        unsigned count=0;
        if (!cmd.image || cmd.sprite_cull || cmd.sprite_sampler>1) {
            flags|=(cmd.colors ? 4u : 0u)|(cmd.triangles ? 8u : 0u)|(cmd.sprite_cull ? 16u : 0u);
            data=cmd.colors ? static_cast<const void*>(cmd.colors->data()) : cmd.quads->data();
            count=unsigned(cmd.colors ? cmd.colors->size() : cmd.quads->size());
        }
        const unsigned sampler=cmd.image && !cmd.sprite_sampler ? 1u : cmd.sprite_sampler;
        return record(calls.script,draw && draw(v,cmd.draw.owner,cmd.sprite_blend,flags,data,count,sampler))!=0;
    }
    using Fn=bool(*)(FILTER_PROC_VIDEO*,int64_t,OBJECT_IMAGE_PARAM*) noexcept;
    OBJECT_IMAGE_PARAM pose{};
    using PoseV2=bool(*)(FILTER_PROC_VIDEO*,int64_t,OBJECT_IMAGE_PARAM*,DirectX::XMFLOAT4X4*,unsigned*) noexcept;
    auto resolve2=aul2box_bus::resolve_symbol<PoseV2>(aul2box_bus::kModMesh3D,"Mesh3D_ScriptPoseV2");
    auto resolve=resolve2 ? nullptr : aul2box_bus::resolve_symbol<Fn>(aul2box_bus::kModMesh3D,"Mesh3D_ScriptPoseV1");
    DirectX::XMFLOAT4X4 group{};
    unsigned output_blend=0;
    const bool ready=resolve2 ? resolve2(v,cmd.draw.owner,&pose,&group,&output_blend)
                              : resolve && resolve(v,cmd.draw.owner,&pose);
    // Even an identity group changes which translation is projected.
    const bool grouped=ready && resolve2 && v->object->is_group_target();
    if (grouped && v->get_group_control_object) {
        if (!v->get_group_control_object(cmd.outer_depth) ||
            v->get_group_control_object(cmd.outer_depth+1)) return false;
    } else if (cmd.outer_depth) return false;
    const bool drawn=ready && g_gpu_engine->draw_sprites(v,cmd,&pose,grouped ? &group : nullptr,output_blend);
    if (drawn && v->set_default_anchor) v->set_default_anchor(v->object->width,v->object->height);
    return record(calls.script,drawn)!=0;
}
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
