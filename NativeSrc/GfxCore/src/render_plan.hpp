#pragma once

#include "../../PublicSDK/inline_motion.hpp"
#include "../../PublicSDK/inline_effect.hpp"
#include "../../PublicSDK/gfxcore_render.hpp"
#include "builtin_image.hpp"
#include "builtin_geometry.hpp"

// Persistent dispatches in disposable render copies have no transient Lua
// command token. They are complete, independent effect slots. No registration
// under stock names and no access to the editor's private Lua state.
namespace gfxcore::plan {
struct Filter {
    std::string_view prefix;
    LPCWSTR name, key;
    GpuOp op;
    int limit, minimum=1, kind=0;
    bool angled() const noexcept { return op==GpuOp::DirectionalBlur || op==GpuOp::ChannelShift; }
};
inline constexpr Filter filters[]={
    {"mosaic:",L"モザイク",L"サイズ",GpuOp::Mosaic,1000},
    {"blur:",L"ぼかし",L"範囲",GpuOp::Blur,2000},
    {"lens:",L"レンズブラー",L"範囲",GpuOp::LensBlur,1000},
    {"radial:",L"放射ブラー",L"範囲",GpuOp::RadialBlur,80},
    {"direction:",L"方向ブラー",L"範囲",GpuOp::DirectionalBlur,2000},
    {"shift:",L"色ずれ",L"ずれ幅",GpuOp::ChannelShift,1000,0,11},
    {"mirror:",L"ミラー",L"境目調整",GpuOp::Geometry,2000,-2000,18},
    {"polar:",L"極座標変換",L"中心幅",GpuOp::Geometry,2000,0,20},
};
struct Plan {
    aul2box::motion::Program program;
    const Filter* filter=nullptr;
    int amount=0,angle=0;
    bool parse(std::string_view code) noexcept {
        filter=nullptr;
        if (code.starts_with("motion:"))
            return aul2box::motion::Parser::compile(code.substr(7),program);
        for (const auto& f:filters) {
            if (!code.starts_with(f.prefix)) continue;
            code.remove_prefix(f.prefix.size());
            auto end=code.data()+code.size();
            auto value=std::from_chars(code.data(),end,amount);
            if (value.ec!=std::errc{} || amount<f.minimum || amount>f.limit) return false;
            if (f.angled()) {
                if (value.ptr==end || *value.ptr!=':') return false;
                value=std::from_chars(value.ptr+1,end,angle);
                if (value.ec!=std::errc{} || angle< -360 || angle>360) return false;
            }
            if (value.ptr!=end) return false;
            filter=&f;
            return true;
        }
        return false;
    }
    bool transform(FILTER_PROC_VIDEO& v) const noexcept {
        if (!v.param || !v.object) return false;
        auto& p=*v.param;
        float values[]={p.x,p.y,p.z,p.rx,p.ry,p.rz,p.sx,p.sy,p.sz,p.cx,p.cy,p.cz,p.alpha};
        static_assert(std::size(values)==aul2box::motion::variables);
        if (!program.run(values,v.object->frame,v.object->time,v.object->index)) return false;
        p={values[0],values[1],values[2],values[3],values[4],values[5],values[6],
           values[7],values[8],values[9],values[10],values[11],values[12]};
        return true;
    }
    bool process(FILTER_PROC_VIDEO& v) const {
        if (!filter) return transform(v);
        if (!g_gpu_engine || !v.get_image_texture2d) return false;
        GpuCommand cmd{};
        cmd.op=filter->op;
        if (cmd.op==GpuOp::Geometry) {
            if (!prepare_geometry(cmd,filter->kind,amount,0)) return false;
            // A standalone stock mirror also adjusts obj.cy. The Script2
            // image-only call does not propagate the animation's pose.
            float offset=0;
            if (filter->kind==18) {
                auto* src=v.get_image_texture2d();
                if (!v.param || !src) return false;
                D3D11_TEXTURE2D_DESC d{};
                src->GetDesc(&d);
                if (int(d.Height)+amount<2) return false;
                offset=.5f*d.Height+amount;
            }
            if (!dispatch_geometry(*g_gpu_engine,&v,cmd)) return false;
            if (filter->kind==18) v.param->cy-=offset;
            return true;
        }
        if (cmd.op==GpuOp::ChannelShift)
            return prepare_shift(cmd,filter->kind,amount,angle) && dispatch_pattern(*g_gpu_engine,&v,cmd);
        if (cmd.op==GpuOp::DirectionalBlur)
            return prepare_direction(cmd,amount,angle) && dispatch_pattern(*g_gpu_engine,&v,cmd);
        if (cmd.op==GpuOp::Mosaic || cmd.op==GpuOp::RadialBlur) {
            if (cmd.op==GpuOp::Mosaic) cmd.border_x=int16_t(amount);
            else cmd.radial_centipercent=int16_t(amount*100);
            return dispatch_pattern(*g_gpu_engine,&v,cmd);
        }
        return g_gpu_engine->blur_image(&v,amount,amount,cmd.op);
    }
};

inline bool execute(FILTER_PROC_VIDEO* v,const wchar_t* code) {
    if (!v || !code || !*code || !v->object || !v->edit || !v->object->effect_handle || !v->edit->get_effect_name ||
        v->object->is_filter_object() || v->object->effect_layer!=v->object->layer) return true;
    const auto name=v->edit->get_effect_name(v->object->effect_handle);
    if (!name || std::wcscmp(name,L"GfxCore::Dispatch")) return true;
    // Cache by the exact expression, never by an SDK handle or borrowed text.
    struct Cache { std::wstring source; Plan plan; };
    static thread_local Cache cached;
    if (!*code || cached.source!=code) {
        char ascii[1050];
        auto length=std::wcslen(code);
        if (!length || length>sizeof(ascii)) return true;
        for (size_t i=0;i<length;++i) {
            if (code[i]>127) return true;
            ascii[i]=char(code[i]);
        }
        cached.source.clear();
        if (!cached.plan.parse({ascii,length})) return true;
        cached.source.assign(code,length);
    }
    const auto* filter=cached.plan.filter;
    // Empty targets crash named exec_effect on pre-2.1.25 hosts. Pose-only
    // programs still work without pixels and must not be suppressed.
    if (filter && (v->object->width<=0 || v->object->height<=0)) return true;
    const int amount=cached.plan.amount;
    const int angle=cached.plan.angle;
    if (!cached.plan.process(*v)) {
        // The GPU path publishes only at its final copy. Never retry a
        // committed operation. A rejected plan cannot claim a native draw.
        if (filter && v->exec_effect) {
            char value[16]{};
            std::to_chars(value,value+sizeof(value)-1,amount);
            char degrees[16]{};
            std::to_chars(degrees,degrees+sizeof(degrees)-1,angle);
            EFFECT_ITEM_PARAM items[]={{filter->key,value},{L"角度",degrees}};
            if (v->exec_effect(filter->name,items,filter->angled() ? 2 : 1,nullptr)) return true;
        }
        log_error(L"GfxCore: render plan could not complete");
        return true;
    }
    const auto* api=GfxCore_GetRenderAPI(1,sizeof(GfxCoreRenderAPIv1));
    return !api || !api->finish_native || !api->finish_native(v,L"GfxCore::Dispatch");
}
} // namespace gfxcore::plan

// Emit only a bounded ASCII descriptor. The original project and Lua
// environment are never evaluated or changed by this preflight.
extern "C" int32_t GfxCore_CompileImageCallV1(const char* code,char* dest,uint32_t capacity) noexcept {
    aul2box::inline_effect::Call call;
    if (!code || !dest || !capacity || !aul2box::inline_effect::Call::parse(code,call)) return 0;
    char buf[48];
    auto end=buf+sizeof(buf)-1;
    auto p=std::copy(call.prefix.begin(),call.prefix.end(),buf);
    p=std::to_chars(p,end,call.amount).ptr;
    if (call.angled && p<end) {
        *p++=':';
        p=std::to_chars(p,end,call.angle).ptr;
    }
    if (p==end || size_t(p-buf)>=capacity) return 0;
    *p=0;
    gfxcore::plan::Plan plan;
    if (!plan.parse(buf)) return 0;
    std::memcpy(dest,buf,p-buf+1);
    return 1;
}

// Preflight uses the same grammar as the render thread, with no host or GPU.
extern "C" int32_t GfxCore_CheckPlanV1(const char* code) noexcept {
    gfxcore::plan::Plan plan;
    return code && plan.parse(code) ? 1 : 0;
}
