#pragma once

#include "gpu_engine.hpp"

namespace gfxcore {

// The Lua caller updates the crop anchor only after commit. Do not resize
// the object in place: set_image_data invalidates its D3D resource and would
// leave no input for the ordinary effect on a later allocation failure.
inline bool GpuEngine::resize_canvas(FILTER_PROC_VIDEO* video, const GpuCommand& cmd) {
    const int dx=cmd.border_x, dy=cmd.border_y, right=cmd.border_right, bottom=cmd.border_bottom;
    const bool expand=dx>0 || dy>0 || right>0 || bottom>0;
    const bool crop=dx<0 || dy<0 || right<0 || bottom<0;
    if (g_host_version.load(std::memory_order_relaxed)<2011500 ||
        !video || !video->get_image_texture2d || !video->create_image_resource ||
        !video->get_image_resource_texture2d || !video->copy_image_resource ||
        (crop && (expand || cmd.extend_edges))) return false;
    auto* source=video->get_image_texture2d();
    if (!source) return false;
    D3D11_TEXTURE2D_DESC in{};
    source->GetDesc(&in);
    if (in.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT || in.SampleDesc.Count!=1 ||
        in.ArraySize!=1 || in.MipLevels!=1 || in.Usage!=D3D11_USAGE_DEFAULT) return false;
    const auto w=int64_t(in.Width)+dx+right, h=int64_t(in.Height)+dy+bottom;
    if (w<1 || h<1 || w>kMaxTextureDim || h>kMaxTextureDim ||
        uint64_t(w*h)>kMaxTexturePixels) return false;
    if (!expand && !crop) return true;

    // "resource:" names are scoped to this filter invocation. Neither
    // tempbuffer nor persistent cache entries belong to this command.
    constexpr wchar_t scratch[]=L"resource:gfxcore_builtin_canvas";
    if (video->get_image_resource_texture2d(scratch)) return false;
    video->create_image_resource(scratch,nullptr,int(w),int(h));
    auto* target=video->get_image_resource_texture2d(scratch);
    if (!target || target==source || source!=video->get_image_texture2d()) return false;
    D3D11_TEXTURE2D_DESC out{};
    target->GetDesc(&out);
    if (out.Width!=UINT(w) || out.Height!=UINT(h) || out.Format!=in.Format ||
        out.MipLevels!=1 || out.ArraySize!=1 || out.SampleDesc.Count!=1 ||
        out.Usage!=D3D11_USAGE_DEFAULT) return false;
    using Microsoft::WRL::ComPtr;
    ComPtr<ID3D11Device> device, owner;
    target->GetDevice(&device);
    source->GetDevice(&owner);
    if (!device || device!=owner) return false;
    ComPtr<ID3D11DeviceContext> ctx;
    device->GetImmediateContext(&ctx);
    if (!ctx) return false;

    // Clear and copy leave the pipeline bindings unchanged. A crop writes
    // the whole target, so it does not require an RTV or a clear.
    if (cmd.extend_edges) {
        // A clamp in integer texel space extends corners as well as sides.
        // Avoids one D3D copy per row/column and keeps alpha and HDR intact.
        ScriptShader pass;
        pass.index=shader_index("aul2_builtin_extend",false);
        pass.writes_all=true;
        const float offsets[]={float(dx),float(dy)};
        GfxCorePassV1 raw{};
        raw.size=sizeof(raw);
        raw.sources=&source;
        raw.source_count=1;
        raw.destination=target;
        raw.constants=offsets;
        raw.constant_count=2;
        return execute_script(video,pass,&raw) && video->copy_image_resource(L"object",scratch);
    }
    ComPtr<ID3D11RenderTargetView> rtv;
    if (expand && (!(out.BindFlags&D3D11_BIND_RENDER_TARGET) ||
        FAILED(device->CreateRenderTargetView(target,nullptr,&rtv)))) return false;
    const UINT left=expand ? 0u : UINT(-dx), top=expand ? 0u : UINT(-dy);
    const D3D11_BOX box{left,top,0,in.Width-UINT(expand ? 0 : -right),in.Height-UINT(expand ? 0 : -bottom),1};
    {
        // Serialize the immediate context with GfxCore's shader passes, but
        // never invoke a host resource callback while holding this lock.
        std::lock_guard<std::mutex> lock(m_gpu_mtx);
        constexpr float clear[4]{};
        if (rtv) ctx->ClearRenderTargetView(rtv.Get(),clear);
        ctx->CopySubresourceRegion(target,0,expand ? UINT(dx) : 0u,expand ? UINT(dy) : 0u,
                                   0,source,0,&box);
    }
    // The only operation that can update the object is the final SDK copy.
    return video->copy_image_resource(L"object",scratch);
}

// The dimensions are resolved in proc_video, after earlier effects have run.
// Reuse the regular shader path (including the alias-safe frame pool).
inline bool dispatch_pattern(GpuEngine& engine,FILTER_PROC_VIDEO* video,const GpuCommand& cmd) {
    if (!video || !video->get_image_texture2d) return false;
    auto* src=video->get_image_texture2d();
    if (!src) return false;
    D3D11_TEXTURE2D_DESC d{};
    src->GetDesc(&d);
    if (d.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT || d.Usage!=D3D11_USAGE_DEFAULT ||
        d.SampleDesc.Count!=1 || d.ArraySize!=1 || d.MipLevels!=1 ||
        !d.Width || !d.Height || uint64_t(d.Width)*d.Height>kMaxTexturePixels) return false;
    const bool mosaic=cmd.op==GpuOp::Mosaic;
    const bool direction=cmd.op==GpuOp::DirectionalBlur;
    const bool radial=cmd.op==GpuOp::RadialBlur;
    if ((direction && !cmd.direction_radius) || (radial && !cmd.radial_centipercent)) return true;
    ScriptShader pass;
    pass.writes_all=true;
    pass.index=shader_index(mosaic ? "aul2_builtin_mosaic" : radial ? "aul2_builtin_radial" :
        direction ? "aul2_builtin_direction" : "aul2_builtin_shift",mosaic || direction || radial);
    if (pass.index<0) return false;
    GfxCorePassV1 raw{};
    raw.size=sizeof(raw);
    raw.sources=&src;
    raw.source_count=1;
    if (mosaic) {
        const int n=cmd.border_x;
        if (n<1 || n>1000) return false;
        if (n==1) return true;
        const auto tiles=[n](UINT len) {
            const int center=int(len/2);
            return (center+n-1)/n+(int(len)-center+n-1)/n;
        };
        const UINT span=n<8 ? 8 : 1;
        pass.groups[0]=(tiles(d.Width)+span-1)/span;
        pass.groups[1]=(tiles(d.Height)+span-1)/span;
        pass.groups[2]=1;
        const float size=float(n);
        raw.destination=src;
        raw.constants=&size;
        raw.constant_count=1;
        return engine.execute_script(video,pass,&raw);
    }
    int x=cmd.border_x,y=cmd.border_y;
    int right=x,bottom=y;
    if (radial) {
        const int strength=cmd.radial_centipercent;
        if (strength<=0 || strength>8000) return false;
        const int div=10000-strength;
        // Independently round each edge. A focus outside the input only
        // extends the opposite side, never crops the original texture.
        auto margin=[&](int span) { return (std::max(span,0)*strength+div)/(2*div); };
        x=margin(int(d.Width)+2*int(cmd.shift_x));
        y=margin(int(d.Height)+2*int(cmd.shift_y));
        right=margin(int(d.Width)-2*int(cmd.shift_x));
        bottom=margin(int(d.Height)-2*int(cmd.shift_y));
    }
    if (x<0 || y<0 || (!radial && (x>2000 || y>2000)) ||
        g_host_version.load(std::memory_order_relaxed)<2011500 ||
        !video->get_image_resource_texture2d || !video->create_image_resource ||
        !video->copy_image_resource) return false;
    const UINT w=d.Width+x+right,h=d.Height+y+bottom;
    const wchar_t* scratch=radial ? L"resource:gfxcore_builtin_radial" :
        direction ? L"resource:gfxcore_builtin_direction" : L"resource:gfxcore_builtin_shift";
    if (w>kMaxTextureDim || h>kMaxTextureDim || uint64_t(w)*h>kMaxTexturePixels ||
        video->get_image_resource_texture2d(scratch)) return false;
    video->create_image_resource(scratch,nullptr,int(w),int(h));
    raw.destination=video->get_image_resource_texture2d(scratch);
    if (!raw.destination || raw.destination==src || video->get_image_texture2d()!=src) return false;
    D3D11_TEXTURE2D_DESC out{};
    raw.destination->GetDesc(&out);
    if (out.Width!=w || out.Height!=h) return false;
    float constants[]={cmd.shift_x,cmd.shift_y,float(x),float(y),float(cmd.shift_pair),0,0};
    raw.constants=constants;
    if (direction || radial) {
        const int radius=cmd.direction_radius;
        // Restart the moment recurrence at regular intervals to bound drift.
        const int run=radial || radius<16 ? 0 : (radius<64 ? 16 : radius<256 ? 32 : 64)*cmd.direction_axis;
        unsigned taps{};
        if (radial) {
            taps=std::max(10u,UINT(std::min(std::hypot(double(std::max(x,right)),double(std::max(y,bottom))),
                                             std::hypot(double(d.Width),double(d.Height)))));
            constants[0]=float(cmd.radial_centipercent*.0001);
            constants[1]=float(taps);
            constants[4]=cmd.shift_x;
            constants[5]=cmd.shift_y;
        } else {
            // Avoid an approximate reciprocal in the per-tap shader. One ULP
            // at a half-pixel boundary can change an entire row of texels.
            const double taps_per_side=std::max(radius,5);
            constants[0]=float(cmd.shift_x/taps_per_side);
            constants[1]=float(cmd.shift_y/taps_per_side);
            constants[4]=float(radius);
            constants[5]=float(run);
            taps=UINT(2*std::max(radius,5)-1);
        }
        raw.constant_count=7;
        const unsigned span=8*std::max(1,std::abs(run));
        pass.groups[0]=((run>0 ? h : w)+7)/8;
        pass.groups[1]=((run>0 ? w : h)+span-1)/span;
        pass.groups[2]=1;
        if (!run) {
            // Bound work for a single oblique or radial dispatch. Each
            // slice writes disjoint rows of the same private destination.
            // A radial sample is one point load, rather than a weighted
            // bidirectional pair. Allow more rows per constant-buffer update.
            const uint64_t work=radial ? 1ull<<28 : 1ull<<26;
            const UINT slice=std::max(1u,UINT(work/(pass.groups[0]*64ull*taps)));
            if (slice<pass.groups[1]) {
                pass.varying=6;
                pass.batch_rows=slice;
            }
        }
    } else {
        pass.sampler=1; // bilinear, transparent border
        raw.constant_count=5;
    }
    return engine.execute_script(video,pass,&raw) && video->copy_image_resource(L"object",scratch);
}

} // namespace gfxcore
