#pragma once

#include "gpu_engine.hpp"
#include <charconv>
#include <cstdio>

namespace gfxcore {

inline bool prepare_direction(GpuCommand& cmd,double radius,double degrees) {
    if (g_host_version.load(std::memory_order_relaxed)<2011500 ||
        !std::isfinite(radius) || !std::isfinite(degrees) ||
        radius<0 || radius>2000 || std::abs(degrees)>360) return false;
    cmd.op=GpuOp::DirectionalBlur;
    cmd.direction_radius=int16_t(std::round(radius));
    const int degrees100=int(std::round(degrees*100.));
    const float angle=float(degrees100*.01*(3.14159265358979323846/180.));
    cmd.direction_axis=degrees100%9000 ? 0 : degrees100%18000 ? 1 : -1;
    // The host includes the FP32 one-pixel fringe at 90 degrees.
    cmd.shift_x=float(std::sin(double(angle)))*cmd.direction_radius;
    cmd.shift_y=float(-std::cos(double(angle)))*cmd.direction_radius;
    cmd.border_x=int16_t(std::ceil(std::abs(cmd.shift_x)));
    cmd.border_y=int16_t(std::ceil(std::abs(cmd.shift_y)));
    return true;
}

inline bool prepare_shift(GpuCommand& cmd,int kind,double a,double b) {
    if (kind<11 || kind>16 || !std::isfinite(a) || !std::isfinite(b) ||
        a<0 || a>2000 || std::abs(b)>360 ||
        g_host_version.load(std::memory_order_relaxed)<2011500) return false;
    const double angle=std::round(b*100.)*.01*(3.14159265358979323846/180.);
    const double offset=std::round(a*10.)*.1;
    cmd.op=GpuOp::ChannelShift;
    cmd.shift_pair=uint8_t(kind-11);
    cmd.shift_x=float(std::sin(angle)*offset);
    cmd.shift_y=float(-std::cos(angle)*offset);
    // Cardinal directions must not add a phantom row from sin(pi).
    cmd.border_x=int16_t(std::ceil(std::abs(cmd.shift_x)-1.e-8));
    cmd.border_y=int16_t(std::ceil(std::abs(cmd.shift_y)-1.e-8));
    return true;
}

inline bool prepare_geometry(GpuCommand& cmd, int kind, double a, double b) {
    if (g_host_version.load(std::memory_order_relaxed)<2011500 || b!=0 ||
        !std::isfinite(a) || std::trunc(a)!=a) return false;
    if (kind==18) {
        if (std::abs(a)>2000) return false;
    } else if (kind==19) {
        if (a<1 || a>4000) return false;
    } else if (kind==20) {
        if (a<0 || a>2000) return false;
    } else return false;
    cmd.op=GpuOp::Geometry;
    cmd.border_x=int16_t(kind);
    cmd.border_y=int16_t(a);
    return true;
}

// Retain the per-object random wave, but never apply the host filter to the
// source. A two-pixel white stripe gives both limits of the scanline integral.
// All writes, including the GPU pass, stay on private resources until commit.
inline bool random_raster(GpuEngine& engine, FILTER_PROC_VIDEO* video, const GpuCommand& cmd,
                          const D3D11_TEXTURE2D_DESC& d) {
    if (uint64_t(d.Width)*d.Height<3840u*2160u ||
        !video->object || video->object->is_filter_object() || !video->param ||
        !video->clear_image_resource || !video->draw_poly_to_resource || !video->exec_effect) return false;
    const bool vertical=cmd.border_x==35;
    const UINT rows=vertical ? d.Width : d.Height;
    const UINT padding=2*UINT(cmd.border_y);
    const UINT w=d.Width+(vertical ? 0 : padding), h=d.Height+(vertical ? padding : 0);
    if (w>kMaxTextureDim || h>kMaxTextureDim || uint64_t(w)*h>kMaxTexturePixels) return false;
    ScriptShader pass;
    pass.index=shader_index("aul2_random_raster",true);
    constexpr wchar_t marker[]=L"resource:gfxcore_random_raster_marker";
    constexpr wchar_t scratch[]=L"resource:gfxcore_random_raster_result";
    if (pass.index<0 || video->get_image_resource_texture2d(marker) ||
        video->get_image_resource_texture2d(scratch)) return false;
    // A random wave can overshoot the nominal amplitude. Transparent ends
    // prevent clipping the stripe and biasing the recovered filter width.
    const UINT guard=(UINT(cmd.border_y)+1)/2, span=2+guard*2;
    video->create_image_resource(marker,nullptr,vertical ? rows : span,vertical ? span : rows);
    if (!video->clear_image_resource(marker,{0,0,0,0})) return false;
    const float x=vertical ? float(rows)*.5f : 1.f, y=vertical ? 1.f : float(rows)*.5f;
    VERTEX_COLOR stripe[]={{-x,-y,0,1,1,1,1},{x,-y,0,1,1,1,1},
                           {x,y,0,1,1,1,1},{-x,y,0,1,1,1,1}};
    if (!video->draw_poly_to_resource(marker,VERTEX_TYPE::QUAD_COLOR,stripe,4,nullptr)) return false;
    char width[16], wave[16], cycle[16];
    std::snprintf(width,sizeof(width),"%d",int(cmd.border_y));
    std::snprintf(wave,sizeof(wave),"%d",int(cmd.border_right));
    std::snprintf(cycle,sizeof(cycle),"%d.%02d",cmd.border_bottom/100,cmd.border_bottom%100);
    EFFECT_ITEM_PARAM args[]={{L"横幅",width},{L"高さ",wave},{L"周期",cycle},
                              {L"縦ラスター",vertical ? "1" : "0"},{L"ランダム振幅","1"}};
    const auto saved=*video->param;
    const bool ok=video->exec_effect(L"ラスター",args,5,marker);
    *video->param=saved;
    if (!ok) return false;
    video->create_image_resource(scratch,nullptr,w,h);
    auto* dst=video->get_image_resource_texture2d(scratch);
    auto* strip=video->get_image_resource_texture2d(marker);
    auto* src=video->get_image_texture2d();
    if (!dst || !src || !strip || dst==strip || src==dst || src==strip) return false;
    D3D11_TEXTURE2D_DESC desc{};
    dst->GetDesc(&desc);
    if (desc.Width!=w || desc.Height!=h) return false;
    strip->GetDesc(&desc);
    if (desc.Width!=(vertical ? rows : span+padding) || desc.Height!=(vertical ? span+padding : rows)) return false;
    src->GetDesc(&desc);
    if (desc.Width!=d.Width || desc.Height!=d.Height) return false;
    pass.groups[0]=rows;
    pass.groups[1]=pass.groups[2]=1;
    pass.writes_all=true;
    const float constants[]={float(vertical),float(guard)};
    ID3D11Texture2D* inputs[]={src,strip};
    GfxCorePassV1 raw{};
    raw.size=sizeof(raw);
    raw.sources=inputs;
    raw.source_count=2;
    raw.destination=dst;
    raw.constants=constants;
    raw.constant_count=2;
    return engine.execute_script(video,pass,&raw) && video->copy_image_resource(L"object",scratch);
}

// With period Y = 0 the host's seeded noise field is identical on every
// scanline. Evaluate only a private two-row strip, then apply that field on
// the GPU to the full premultiplied source. No project caches are touched.
inline bool column_noise(GpuEngine& engine, FILTER_PROC_VIDEO* video, const GpuCommand& cmd,
                         const D3D11_TEXTURE2D_DESC& d) {
    if (d.Height<1024 || uint64_t(d.Width)*d.Height<4000000u ||
        !video->param || !video->object || video->object->is_filter_object() ||
        !video->clear_image_resource || !video->exec_effect) return false;
    constexpr wchar_t marker[]=L"resource:gfxcore_column_noise";
    ScriptShader pass;
    pass.index=shader_index("aul2_column_noise",false);
    if (pass.index<0 || video->get_image_resource_texture2d(marker)) return false;
    char value[32]{}, speed[32]{};
    if (std::to_chars(value,value+31,cmd.shift_x).ec!=std::errc{} ||
        std::to_chars(speed,speed+31,cmd.shift_y).ec!=std::errc{}) return false;
    // Script2's legacy zero-based "type" is a named combo in the native SDK.
    EFFECT_ITEM_PARAM args[]={{L"ノイズの種類","Type3"},{L"周期X","50"},{L"周期Y","0"},
                              {L"しきい値",value},{L"速度Y",speed}};
    video->create_image_resource(marker,nullptr,d.Width,2);
    if (!video->clear_image_resource(marker,{255,255,255,255})) return false;
    const auto saved=*video->param;
    const bool ok=video->exec_effect(L"ノイズ",args,5,marker);
    *video->param=saved;
    if (!ok) return false;
    auto* strip=video->get_image_resource_texture2d(marker);
    auto* src=video->get_image_texture2d();
    if (!strip || !src || strip==src) return false;
    D3D11_TEXTURE2D_DESC profile{};
    strip->GetDesc(&profile);
    if (profile.Width!=d.Width || profile.Height!=2 || profile.Format!=d.Format) return false;
    ID3D11Texture2D* inputs[]={src,strip};
    GfxCorePassV1 raw{};
    raw.size=sizeof(raw);
    raw.sources=inputs;
    raw.source_count=2;
    raw.destination=src;
    return engine.execute_script(video,pass,&raw);
}

inline bool dispatch_geometry(GpuEngine& engine, FILTER_PROC_VIDEO* video, const GpuCommand& cmd) {
    if (cmd.border_x==33)
        return engine.blur_image(video,cmd.border_y,cmd.border_y,
                                 cmd.shift_pair ? GpuOp::BlurFixed : GpuOp::Blur,&cmd);
    if (!video || !video->get_image_texture2d || !video->get_image_resource_texture2d ||
        !video->create_image_resource || !video->copy_image_resource) return false;
    auto* src=video->get_image_texture2d();
    if (!src) return false;
    D3D11_TEXTURE2D_DESC d{};
    src->GetDesc(&d);
    if (d.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT || d.Usage!=D3D11_USAGE_DEFAULT ||
        d.SampleDesc.Count!=1 || d.ArraySize!=1 || d.MipLevels!=1 ||
        !d.Width || !d.Height || uint64_t(d.Width)*d.Height>kMaxTexturePixels) return false;

    const int kind=cmd.border_x, amount=cmd.border_y;
    if (kind==36) return column_noise(engine,video,cmd,d);
    if (kind==34 || kind==35) return random_raster(engine,video,cmd,d);
    if (kind==19) {
        // The host rasterizes the circle. This preserves its asymmetric
        // antialiasing coverage, including odd-sized masks on an even image.
        auto* mask=video->get_image_resource_texture2d(L"cache:aul2_builtin_mask");
        if (!mask || mask==src || src!=video->get_image_texture2d()) return false;
        D3D11_TEXTURE2D_DESC m{};
        mask->GetDesc(&m);
        if (m.Width!=UINT(amount) || m.Height!=UINT(amount) || m.Format!=d.Format) return false;
        ScriptShader mask_pass;
        mask_pass.index=shader_index("aul2_builtin_mask",false);
        mask_pass.sampler=1; // transparent border
        ID3D11Texture2D* inputs[]={src,mask};
        GfxCorePassV1 mask_raw{};
        mask_raw.size=sizeof(mask_raw);
        mask_raw.sources=inputs;
        mask_raw.source_count=2;
        mask_raw.destination=src;
        return engine.execute_script(video,mask_pass,&mask_raw);
    }
    const bool vertical=kind==27;
    const bool raster=kind==25 || vertical;
    if (kind!=18 && kind!=20 && !raster) return false;
    const bool polar=kind==20;
    // The host rounds only the canvas diameter. Keep the subpixel pole
    // independent of the rounded canvas origin, even for an odd diameter.
    const double radius=(d.Width+d.Height)/3.14159265358979323846+amount;
    const int w=polar ? int(std::ceil(2*radius)) : int(d.Width)+(raster && !vertical ? 2*amount : 0);
    const int h=polar ? w : raster ? int(d.Height)+(vertical ? 2*amount : 0) : 2*(int(d.Height)+amount);
    if (w<1 || h<1 || UINT(w)>kMaxTextureDim || UINT(h)>kMaxTextureDim ||
        uint64_t(w)*h>kMaxTexturePixels) return false;
    ScriptShader pass;
    pass.index=shader_index(raster ? "aul2_builtin_raster" : polar ? "aul2_builtin_polar" : "aul2_builtin_geometry",raster);
    if (raster) {
        pass.groups[0]=UINT((vertical ? h : w)+255)/256;
        pass.groups[1]=UINT((vertical ? w : h)+7)/8;
        pass.groups[2]=1;
    }
    if (polar) pass.sampler=1;
    pass.writes_all=true;
    // Sequential waves can have different destination dimensions. A named
    // scratch allocated for an earlier pass must never be mistaken for this one.
    const wchar_t* scratch=raster && cmd.shift_pair ?
        (vertical ? L"resource:gfxcore_wave_y" : L"resource:gfxcore_wave_x") :
        L"resource:gfxcore_builtin_geometry";
    if (pass.index<0 || video->get_image_resource_texture2d(scratch)) return false;
    video->create_image_resource(scratch,nullptr,w,h);
    auto* dst=video->get_image_resource_texture2d(scratch);
    if (!dst || dst==src || video->get_image_texture2d()!=src) return false;
    D3D11_TEXTURE2D_DESC desc{};
    dst->GetDesc(&desc);
    if (desc.Width!=UINT(w) || desc.Height!=UINT(h)) return false;
    const float constants[]={raster ? cmd.shift_x : polar ? float(radius) : float(h),
                             raster ? cmd.shift_y : float(amount),float(amount),float(vertical),
                             float(cmd.shift_pair)};
    GfxCorePassV1 raw{};
    raw.size=sizeof(raw);
    raw.sources=&src;
    raw.source_count=1;
    raw.destination=dst;
    raw.constants=constants;
    raw.constant_count=raster ? 5 : polar ? 2 : 1;
    return engine.execute_script(video,pass,&raw) && video->copy_image_resource(L"object",scratch);
}

} // namespace gfxcore
