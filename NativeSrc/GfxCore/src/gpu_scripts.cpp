#include "gpu_engine.hpp"
#include "frame_pool.hpp"
#include "lens_contour.hpp"
#include "lens_preview.hpp"
#include "../../PublicSDK/aul2box_bus.hpp"
#include "../../PublicSDK/d3d11_state_guard.hpp"
#include "sprite_vs_dxbc.hpp"
#include "sprite_ps_dxbc.hpp"
#include "sprite_color_ps_dxbc.hpp"
#include "builtin_blur_dxbc.hpp"
#include "lens_stack_cinema_dxbc.hpp"
#include "builtin_glow.hpp"
#include <cstring>
#include <DirectXMath.h>
#include <optional>
#include <string_view>

namespace gfxcore {
namespace {
using Microsoft::WRL::ComPtr;
struct BuiltinShader {
    const char* name;
    const uint32_t* code;
    size_t bytes;
    bool compute;
};
#include "script_shaders.inc"

ID3D11Texture2D* texture(FILTER_PROC_VIDEO* video, const std::wstring& name) {
    if (name==L"object") return video->get_image_texture2d();
    if (name==L"framebuffer")
        return video->get_framebuffer_texture2d ? video->get_framebuffer_texture2d() : nullptr;
    if (g_host_version.load(std::memory_order_relaxed)<2011500 || !video->get_image_resource_texture2d)
        return nullptr;
    return video->get_image_resource_texture2d(name.c_str());
}

struct Output {
    aul2box::ScratchSurface surface{sizeof(aul2box::ScratchSurface),0,0,nullptr,nullptr,nullptr};
    ID3D11RenderTargetView* rtv{};
    ~Output() {
        if (surface.serial) frame_pool.exchange(nullptr,0,0,DXGI_FORMAT_UNKNOWN,surface);
    }
};

// Reuse an isolated binding set on D3D11.1. On older drivers preserve the
// host through the full SDK guard instead. No ClearState or GPU wait.
class ScriptScope {
    std::optional<D3D11StateGuard> fallback;
    ComPtr<ID3D11DeviceContext1> immediate;
    ComPtr<ID3DDeviceContextState> host;
    ID3D11DeviceContext* ctx;
    bool compute;
    UINT inputs;
public:
    ScriptScope(ID3D11DeviceContext* context,ID3DDeviceContextState* state,
                bool cs,UINT count) noexcept : ctx(context),compute(cs),inputs(count) {
        if (state && SUCCEEDED(ctx->QueryInterface(IID_PPV_ARGS(immediate.GetAddressOf()))))
            immediate->SwapDeviceContextState(state,&host);
        if (!host) fallback.emplace(ctx);
    }
    // Unbind just the resources that belong to this draw. Feedback may
    // have replaced the first input. The remaining slots never change.
    void finish() noexcept {
        ID3D11ShaderResourceView* empty[ScriptShader::MaxSources]{};
        if (compute) {
            ID3D11UnorderedAccessView* none=nullptr;
            ctx->CSSetUnorderedAccessViews(0,1,&none,nullptr);
            if (inputs) ctx->CSSetShaderResources(0,inputs,empty);
        } else {
            ctx->OMSetRenderTargets(0,nullptr,nullptr);
            if (inputs) ctx->PSSetShaderResources(0,inputs,empty);
        }
        ctx=nullptr;
    }
    ~ScriptScope() noexcept {
        if (ctx) finish();
        if (host) immediate->SwapDeviceContextState(host.Get(),nullptr);
    }
};
}

int script_shader_count() noexcept { return int(std::size(shaders)); }

bool lens::init_preview(Preview& p) {
    return p.init(bytecode_0,sizeof(bytecode_0),g_lens_stack_cinema_ps_dxbc,sizeof(g_lens_stack_cinema_ps_dxbc));
}

int shader_index(const char* name, bool compute) noexcept {
    if (!name) return -1;
    const std::string_view full(name);
    const auto key=full.substr(0,full.find('@'));
    if (key.empty()) return -1;
    // Lua animation effects repeat a small, stable set of names across
    // frames. Store only indices into the immutable shader library.
    static thread_local unsigned recent[64]{};
    auto& hint=recent[(key.size()*17u+unsigned(key.back()))%64u];
    if (hint && key==shaders[hint-1].name)
        return shaders[hint-1].compute==compute ? int(hint-1) : -1;
    const auto it=std::lower_bound(std::begin(shaders),std::end(shaders),key,
        [](const BuiltinShader& a, std::string_view b) {return a.name<b;});
    if (it==std::end(shaders) || key!=it->name || compute!=it->compute) return -1;
    hint=unsigned(it-std::begin(shaders))+1;
    return int(hint-1);
}

const char* describe_shader(uint32_t index,uint32_t* compute) noexcept {
    if (index>=std::size(shaders)) return nullptr;
    if (compute) *compute=shaders[index].compute ? 1u : 0u;
    return shaders[index].name;
}

void GpuEngine::ensure_script_scope_locked(ID3D11Device* dev) {
    if (scripts_.tried_isolation) return;
    scripts_.tried_isolation=true;
    ComPtr<ID3D11Device1> device1;
    if (SUCCEEDED(dev->QueryInterface(IID_PPV_ARGS(device1.GetAddressOf())))) {
        const D3D_FEATURE_LEVEL level=dev->GetFeatureLevel();
        const UINT flags=(dev->GetCreationFlags()&D3D11_CREATE_DEVICE_SINGLETHREADED)
            ? UINT(D3D11_1_CREATE_DEVICE_CONTEXT_STATE_SINGLETHREADED) : 0u;
        device1->CreateDeviceContextState(flags,&level,1,D3D11_SDK_VERSION,
            __uuidof(ID3D11Device),nullptr,&scripts_.isolated);
    }
}

// A row of the lens is a stack of nested, uniformly weighted intervals.
// The boundary of the rasterized aperture carries all partial coverages.
// Each interval costs two prefix reads, independent of its length.
struct alignas(16) LensAperture {
    uint32_t radius,batches,first_group_y;
    float norm;
    uint32_t stride,diameter,reserved[2];
    uint32_t spans[1016];
    bool prepare(int r) {
        if (r<1 || r>1000) return false;
        stride=1+unsigned(r/40);
        // A sparse aperture counts complete intervals across the inclusive
        // diameter. For pitch >=4 this differs from rounding 2*r/pitch.
        // Since r <= 40*stride-1, the resulting n never exceeds 79.
        const int n=stride==1 ? 2*r : (2*r+1)/int(stride);
        if (n<2 || n>79 || n>int(std::size(lens::offsets))) return false;
        diameter=unsigned(n);
        const auto* edge=lens::contour+lens::offsets[n-2];
        const auto* end=lens::contour+lens::offsets[n-1];
        const int inner=(n-2)*(n-2),outer=(n+2)*(n+2);
        unsigned count=0,area=0;
        for (int y=0;y<=n;++y) {
            unsigned row[80]{};
            for (int x=0;x<=n;++x) {
                const int u=2*x-n,v=2*y-n,d=u*u+v*v;
                if (d<inner) row[x]=255;
                else if (d<=outer) {
                    if (edge>=end) return false;
                    row[x]=*edge++;
                }
            }
            int a=0,b=n;
            unsigned level=0;
            for (;;) {
                while (a<=b && row[a]<=level) ++a;
                while (a<=b && row[b]<=level) --b;
                if (a>b) break;
                if (count==std::size(spans)) return false;
                const unsigned q=std::min(row[a],row[b])-level;
                spans[count++]=unsigned(a)|(unsigned(b)<<8)|(unsigned(y)<<16)|((q-1)<<24);
                area+=unsigned(b+1-a)*q;
                level+=q;
            }
        }
        if (edge!=end || !area) return false;
        radius=unsigned(r);
        norm=1.f/float(area);
        while (count%4) spans[count++]=1; // empty interval
        batches=count/4;
        return true;
    }
};

bool GpuEngine::run_lens(ID3D11Device* dev,ID3D11DeviceContext* ctx,ID3D11ShaderResourceView* src,
                         ID3D11Texture2D* dst,const D3D11_TEXTURE2D_DESC& d,int radius) {
    static_assert(sizeof(LensAperture)==kDynamicCbBytes);
    LensAperture aperture{};
    if (!aperture.prepare(radius)) return false;
    const UINT s=aperture.stride;
    const int reduce=s==1 ? -1 : shader_index("aul2_builtin_lens_reduce",true);
    const int scan=shader_index("aul2_builtin_lens_prefix",true);
    const int gather=shader_index("aul2_builtin_lens",true);
    if ((s>1 && reduce<0) || scan<0 || gather<0) return false;
    const UINT w=d.Width+UINT(2*radius),h=d.Height+UINT(2*radius);
    const UINT rw=(d.Width+s-1)/s,rh=(d.Height+s-1)/s;
    // Interleave horizontal phases so neighboring gather threads read
    // consecutive prefixes. Height is independent of the number of phases.
    const UINT pw=s==1 ? d.Width : (rw+2)*s,ph=s==1 ? d.Height : d.Height+2*s;
    if (pw>kMaxTextureDim || ph>kMaxTextureDim || uint64_t(pw)*ph>kMaxTexturePixels) return false;
    const UINT nx=(w+7)/8,ny=(h+7)/8;
    // Split long gathers into independent bands of at most ~67M reads.
    const UINT band=std::max(1u,UINT((1ull<<26)/(nx*512ull*aperture.batches)));
    const auto started=qpc_now_us();
    {
        std::lock_guard<std::mutex> lock(m_gpu_mtx);
        if (!ensure_device_locked(dev)) return false;
        for (const int index : {reduce,scan,gather}) {
            if (index<0) continue;
            auto& shader=scripts_.compute[index];
            if (!shader && FAILED(dev->CreateComputeShader(shaders[index].code,shaders[index].bytes,
                                                           nullptr,&shader))) return false;
        }
        Output reduced,prefix,output;
        if (!frame_pool.exchange(dev,pw,ph,DXGI_FORMAT_R32G32B32A32_FLOAT,prefix.surface))
            return false;
        if (!ensure_sampler_locked(dev,1) ||
            (s>1 && !frame_pool.exchange(dev,rw,rh,DXGI_FORMAT_R32G32B32A32_FLOAT,reduced.surface)))
            return false;
        ComPtr<ID3D11UnorderedAccessView> direct;
        D3D11_TEXTURE2D_DESC out{};
        dst->GetDesc(&out);
        if (out.BindFlags&D3D11_BIND_UNORDERED_ACCESS)
            dev->CreateUnorderedAccessView(dst,nullptr,&direct);
        if (!direct && !frame_pool.exchange(dev,w,h,d.Format,output.surface)) return false;
        ensure_script_scope_locked(dev);
        ScriptScope guard(ctx,scripts_.isolated.Get(),true,1);
        const UINT info[]={d.Width,d.Height,s,aperture.diameter};
        if (!upload_cb_locked(ctx,info,sizeof(info))) return false;
        ctx->CSSetConstantBuffers(0,1,m_cb_dynamic.GetAddressOf());
        ctx->CSSetShaderResources(0,1,&src);
        if (s>1) {
            ctx->CSSetShader(scripts_.compute[reduce].Get(),nullptr,0);
            ctx->CSSetUnorderedAccessViews(0,1,&reduced.surface.uav,nullptr);
            ctx->Dispatch((rw+7)/8,(rh+7)/8,1);
        }
        ctx->CSSetShader(scripts_.compute[scan].Get(),nullptr,0);
        ctx->CSSetUnorderedAccessViews(0,1,&prefix.surface.uav,nullptr);
        ctx->CSSetSamplers(0,1,scripts_.samplers[1].GetAddressOf());
        if (s>1) {
            ctx->CSSetShaderResources(0,1,&reduced.surface.srv);
        }
        ctx->Dispatch(s,ph,1);
        ctx->CSSetUnorderedAccessViews(0,1,direct ? direct.GetAddressOf() : &output.surface.uav,nullptr);
        ctx->CSSetShaderResources(0,1,&prefix.surface.srv);
        ctx->CSSetShader(scripts_.compute[gather].Get(),nullptr,0);
        ctx->CSSetConstantBuffers(0,1,m_cb_dynamic.GetAddressOf());
        for (UINT y=0;y<ny;y+=band) {
            aperture.first_group_y=y;
            if (!upload_cb_locked(ctx,&aperture,sizeof(aperture))) return false;
            ctx->Dispatch(nx,std::min(band,ny-y),1);
        }
        guard.finish();
        if (!direct) ctx->CopyResource(dst,output.surface.texture);
    }
    aul2box_bus::report_gpu_metrics("GfxCore",qpc_now_us()-started,0,0,1+UINT(s>1)+(ny+band-1)/band);
    return true;
}

bool GpuEngine::blur_image(FILTER_PROC_VIDEO* video,int rx,int ry,GpuOp op,const GpuCommand* glow) {
    const bool fixed=op==GpuOp::BlurFixed;
    if (!video || !video->get_image_texture2d || rx<0 || rx>2000 || ry<0 || ry>2000) return false;
    if (op==GpuOp::LensBlur && (rx!=ry || rx>1000)) return false;
    if (glow && (rx!=ry || rx<10 || rx>800 || (op!=GpuOp::Blur && !fixed))) return false;
    auto* src=video->get_image_texture2d();
    if (!src) return false;
    if (!rx && !ry) return true;
    D3D11_TEXTURE2D_DESC d{};
    src->GetDesc(&d);
    const UINT w=d.Width+UINT(fixed ? 0 : 2*rx),h=d.Height+UINT(fixed ? 0 : 2*ry);
    if (!w || !h || w>kMaxTextureDim || h>kMaxTextureDim || uint64_t(w)*h>kMaxTexturePixels ||
        d.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT || d.Usage!=D3D11_USAGE_DEFAULT ||
        d.ArraySize!=1 || d.SampleDesc.Count!=1 || d.MipLevels!=1 ||
        !(d.BindFlags&D3D11_BIND_SHADER_RESOURCE)) return false;
    ComPtr<ID3D11Device> dev;
    src->GetDevice(&dev);
    if (!dev) return false;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11ShaderResourceView> srv;
    dev->GetImmediateContext(&ctx);
    if (!ctx || FAILED(dev->CreateShaderResourceView(src,nullptr,&srv))) return false;
    // Only the final copy may replace an object. Host resource callbacks
    // stay outside the context lock, including creation of a larger output.
    constexpr wchar_t scratch[]=L"resource:gfxcore_builtin_blur";
    auto* dst=src;
    UINT output_flags=d.BindFlags;
    if (!fixed) {
        if (g_host_version.load(std::memory_order_relaxed)<2011500 ||
            !video->get_image_resource_texture2d || !video->create_image_resource ||
            !video->copy_image_resource || video->get_image_resource_texture2d(scratch)) return false;
        video->create_image_resource(scratch,nullptr,int(w),int(h));
        dst=video->get_image_resource_texture2d(scratch);
        if (!dst || dst==src || src!=video->get_image_texture2d()) return false;
        ComPtr<ID3D11Device> owner;
        D3D11_TEXTURE2D_DESC out{};
        dst->GetDevice(&owner);
        dst->GetDesc(&out);
        output_flags=out.BindFlags;
        if (owner!=dev || out.Width!=w || out.Height!=h || out.Format!=d.Format ||
            out.Usage!=D3D11_USAGE_DEFAULT || out.ArraySize!=1 || out.MipLevels!=1 ||
            out.SampleDesc.Count!=1) return false;
    }
    if (op==GpuOp::LensBlur)
        return run_lens(dev.Get(),ctx.Get(),srv.Get(),dst,d,rx) && video->copy_image_resource(L"object",scratch);
    const BoxFilterPlan plan(int(d.Width),int(d.Height),rx,ry,fixed,glow);
    const int count=plan.count;
    const auto started=qpc_now_us();
    {
        std::lock_guard<std::mutex> lock(m_gpu_mtx);
        if (!ensure_device_locked(dev.Get())) return false;
        if (!scripts_.blur && FAILED(dev->CreateComputeShader(g_builtin_blur_cs_dxbc,
            sizeof(g_builtin_blur_cs_dxbc),nullptr,&scripts_.blur))) return false;
        ComPtr<ID3D11UnorderedAccessView> direct;
        if ((dst!=src || count>1) && (output_flags&D3D11_BIND_UNORDERED_ACCESS))
            dev->CreateUnorderedAccessView(dst,nullptr,&direct);
        Output temp[3];
        const int needed=glow ? 3 : std::min(count-int(bool(direct)),2);
        for (int i=0;i<needed;++i)
            if (!frame_pool.exchange(dev.Get(),w,h,d.Format,temp[i].surface)) return false;
        ensure_script_scope_locked(dev.Get());
        ScriptScope guard(ctx.Get(),scripts_.isolated.Get(),true,2);
        ctx->CSSetShader(scripts_.blur.Get(),nullptr,0);
        ctx->CSSetConstantBuffers(0,1,m_cb_dynamic.GetAddressOf());
        auto input=[&](int slot) {
            return slot==BoxFilterPlan::Source ? srv.Get() : temp[slot].surface.srv;
        };
        for (int i=0;i<count;++i) {
            const auto& pass=plan.passes[i];
            const auto& r=pass.area;
            if (!upload_cb_locked(ctx.Get(),&r,sizeof(r))) return false;
            ID3D11ShaderResourceView* inputs[]={input(pass.input),input(pass.accumulation)};
            auto* output=(i+1==count && direct) ? direct.Get() : temp[pass.output].surface.uav;
            ctx->CSSetShaderResources(0,2,inputs);
            ctx->CSSetUnorderedAccessViews(0,1,&output,nullptr);
            ctx->Dispatch(UINT(r.lines+7)/8,UINT((r.length_out+r.run*8-1)/(r.run*8)),1);
            ID3D11UnorderedAccessView* no_output=nullptr;
            ID3D11ShaderResourceView* no_input[2]{};
            ctx->CSSetUnorderedAccessViews(0,1,&no_output,nullptr);
            ctx->CSSetShaderResources(0,2,no_input);
        }
        guard.finish();
        if (!direct) ctx->CopyResource(dst,temp[plan.passes[count-1].output].surface.texture);
    }
    aul2box_bus::report_gpu_metrics("GfxCore",qpc_now_us()-started,0,0,UINT(count),0);
    return fixed || video->copy_image_resource(L"object",scratch);
}

bool GpuEngine::ensure_sprite_buffers_locked(ID3D11Device* dev,bool colored,bool triangles,unsigned blend) {
    auto& s=scripts_;
    if (!s.sprite_vs && FAILED(dev->CreateVertexShader(g_sprite_vs_dxbc,sizeof(g_sprite_vs_dxbc),
            nullptr,&s.sprite_vs))) return false;
    auto& ps=s.sprite_ps[colored];
    if (!ps && FAILED(dev->CreatePixelShader(colored ? g_sprite_color_ps_dxbc : g_sprite_ps_dxbc,
            colored ? sizeof(g_sprite_color_ps_dxbc) : sizeof(g_sprite_ps_dxbc),nullptr,&ps))) return false;
    auto& layout=s.sprite_layout[colored];
    if (!layout) {
        static_assert(sizeof(VERTEX_TEXTURE)==24 && offsetof(VERTEX_TEXTURE,u)==12);
        static_assert(sizeof(VERTEX_COLOR)==28 && offsetof(VERTEX_COLOR,r)==12);
        const auto attr=colored ? DXGI_FORMAT_R32G32B32A32_FLOAT : DXGI_FORMAT_R32G32B32_FLOAT;
        const D3D11_INPUT_ELEMENT_DESC elems[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,attr,0,12,D3D11_INPUT_PER_VERTEX_DATA,0}};
        if (FAILED(dev->CreateInputLayout(elems,2,g_sprite_vs_dxbc,sizeof(g_sprite_vs_dxbc),
                &layout))) return false;
    }
    if (blend<6 && !s.sprite_over[blend]) {
        D3D11_BLEND_DESC bd{};
        auto& t=bd.RenderTarget[0];
        t.BlendEnable=TRUE;
        t.SrcBlend=t.SrcBlendAlpha=D3D11_BLEND_ONE;
        t.DestBlend=t.DestBlendAlpha=D3D11_BLEND_INV_SRC_ALPHA;
        t.BlendOp=t.BlendOpAlpha=D3D11_BLEND_OP_ADD;
        t.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
        switch (blend) {
            case 1: t.DestBlend=D3D11_BLEND_ONE; break;
            case 2: t.DestBlend=D3D11_BLEND_ONE; t.BlendOp=D3D11_BLEND_OP_REV_SUBTRACT; break;
            case 3: t.SrcBlend=D3D11_BLEND_DEST_COLOR; break;
            case 4: t.DestBlend=D3D11_BLEND_INV_SRC_COLOR; break;
            case 5: t.DestBlend=t.DestBlendAlpha=D3D11_BLEND_ONE; break;
        }
        if (FAILED(dev->CreateBlendState(&bd,&s.sprite_over[blend]))) return false;
    }
    if (!s.raster) {
        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode=D3D11_FILL_SOLID; rd.CullMode=D3D11_CULL_NONE; rd.DepthClipEnable=TRUE;
        if (FAILED(dev->CreateRasterizerState(&rd,&s.raster))) return false;
    }
    if (!s.sprite_vb) {
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth=65535*sizeof(VERTEX_COLOR);
        bd.Usage=D3D11_USAGE_DYNAMIC;
        bd.BindFlags=D3D11_BIND_VERTEX_BUFFER;
        bd.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
        if (FAILED(dev->CreateBuffer(&bd,nullptr,&s.sprite_vb))) return false;
        s.sprite_vb_cursor=0;
    }
    if (!triangles && !s.sprite_ib) {
        std::array<uint16_t,4096*6> indices;
        // The host uses the strip diagonal between top-right and bottom-left.
        // Changing it also shifts derivatives at anisotropic filter thresholds.
        constexpr unsigned corners[]={0,1,3,3,1,2};
        for (unsigned i=0;i<indices.size();++i) indices[i]=uint16_t(4*(i/6)+corners[i%6]);
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth=sizeof(indices);
        bd.Usage=D3D11_USAGE_IMMUTABLE;
        bd.BindFlags=D3D11_BIND_INDEX_BUFFER;
        const D3D11_SUBRESOURCE_DATA data{indices.data(),0,0};
        if (FAILED(dev->CreateBuffer(&bd,&data,&s.sprite_ib))) return false;
    }
    return true;
}

bool GpuEngine::ensure_sampler_locked(ID3D11Device* dev,UINT index) {
    if (index && !scripts_.samplers[index]) {
        constexpr D3D11_TEXTURE_ADDRESS_MODE modes[] = {
            D3D11_TEXTURE_ADDRESS_BORDER,D3D11_TEXTURE_ADDRESS_BORDER,
            D3D11_TEXTURE_ADDRESS_CLAMP,D3D11_TEXTURE_ADDRESS_WRAP,
            D3D11_TEXTURE_ADDRESS_MIRROR,D3D11_TEXTURE_ADDRESS_BORDER};
        D3D11_SAMPLER_DESC sd{};
        sd.Filter=index==5 ? D3D11_FILTER_MIN_MAG_MIP_POINT : D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        sd.AddressU=sd.AddressV=sd.AddressW=modes[index];
        sd.MaxAnisotropy=1; sd.ComparisonFunc=D3D11_COMPARISON_NEVER;
        sd.MaxLOD=D3D11_FLOAT32_MAX;
        if (FAILED(dev->CreateSamplerState(&sd,&scripts_.samplers[index]))) return false;
    }
    return true;
}

bool GpuEngine::draw_sprites(FILTER_PROC_VIDEO* video,const GpuCommand& cmd,const OBJECT_IMAGE_PARAM* pose,
                             const DirectX::XMFLOAT4X4* group,unsigned output_blend) {
    if (!video || bool(cmd.colors)==bool(cmd.quads) ||
        (pose ? !video->get_framebuffer_texture2d : !video->get_image_resource_texture2d)) return false;
    const bool colored=bool(cmd.colors);
    const auto valid_geometry=[&](const auto& vertices) {
        if (vertices.empty() || vertices.size()%(cmd.triangles ? 3 : 4) || vertices.size()>(cmd.triangles ? 65535u : 16384u)) return false;
        // Keep the host's near-plane behaviour for primitives crossing the eye.
        for (const auto& v:vertices) if (v.z<=-1023.f) return false;
        return true;
    };
    if (!(colored ? valid_geometry(*cmd.colors) : valid_geometry(*cmd.quads))) return false;
    const auto blend=output_blend && !cmd.force_blend ? output_blend : cmd.sprite_blend;
    const auto sampler=cmd.sprite_sampler ? cmd.sprite_sampler : cmd.image ? 1u : 0u;
    if (sampler>5) return false;
    if (blend>(pose ? 12u : 17u)) return false;
    const UINT count=UINT(colored ? cmd.colors->size() : cmd.quads->size());
    // A single image/triangle cannot overlap itself. Use a fixed-function
    // equation there and for RGBA addition. Other modes sample one immutable
    // snapshot per draw, regardless of the number of triangles in the batch.
    const bool snapshot=blend && blend!=13 && (blend>=5 || (!cmd.image && count>3));
    const unsigned fixed=blend>=14 ? 6u : snapshot ? 0u : blend==13 ? 5u : blend;
    const UINT stride=colored ? UINT(sizeof(VERTEX_COLOR)) : UINT(sizeof(VERTEX_TEXTURE));
    const void* data=colored ? static_cast<const void*>(cmd.colors->data()) : cmd.quads->data();
    auto* dst=pose ? video->get_framebuffer_texture2d() : video->get_image_resource_texture2d(L"tempbuffer");
    if (!dst) return false;
    auto valid=[](const D3D11_TEXTURE2D_DESC& d,UINT bind) {
        return d.Format==DXGI_FORMAT_R16G16B16A16_FLOAT && d.Usage==D3D11_USAGE_DEFAULT &&
            d.ArraySize==1 && d.MipLevels==1 && d.SampleDesc.Count==1 && (d.BindFlags&bind) &&
            d.Width && d.Height && uint64_t(d.Width)*d.Height<=kMaxTexturePixels;
    };
    D3D11_TEXTURE2D_DESC in{},out{};
    dst->GetDesc(&out);
    if (!valid(out,D3D11_BIND_RENDER_TARGET)) return false;
    ComPtr<ID3D11Device> dev;
    dst->GetDevice(&dev);
    if (!dev) return false;
    ComPtr<ID3D11DeviceContext> ctx;
    dev->GetImmediateContext(&ctx);
    ComPtr<ID3D11ShaderResourceView> srv;
    ComPtr<ID3D11RenderTargetView> rtv;
    if (!ctx || FAILED(dev->CreateRenderTargetView(dst,nullptr,&rtv))) return false;
    if (!colored) {
        auto* src=video->get_image_texture2d ? video->get_image_texture2d() : nullptr;
        if (!src || src==dst) return false;
        ComPtr<ID3D11Device> owner;
        src->GetDevice(&owner);
        src->GetDesc(&in);
        if (owner!=dev || !valid(in,D3D11_BIND_SHADER_RESOURCE) ||
            FAILED(dev->CreateShaderResourceView(src,nullptr,&srv))) return false;
    }
    const auto started=qpc_now_us();
    {
        std::lock_guard<std::mutex> lock(m_gpu_mtx);
        if (!ensure_device_locked(dev.Get()) ||
            !ensure_sprite_buffers_locked(dev.Get(),colored,cmd.triangles,fixed)) return false;
        ensure_script_scope_locked(dev.Get());
        auto& s=scripts_;
        Output backdrop;
        if (snapshot && !frame_pool.exchange(dev.Get(),out.Width,out.Height,out.Format,backdrop.surface))
            return false;
        ScriptScope guard(ctx.Get(),s.isolated.Get(),false,snapshot ? 2u : colored ? 0u : 1u);
        if (!colored && !ensure_sampler_locked(dev.Get(),sampler)) return false;
        if (cmd.sprite_cull && !s.backface) {
            D3D11_RASTERIZER_DESC desc{};
            s.raster->GetDesc(&desc);
            desc.CullMode=D3D11_CULL_BACK;
            if (FAILED(dev->CreateRasterizerState(&desc,&s.backface))) return false;
        }
        const struct { float scale[4]; UINT blend,pad[3]; } params={
            {2.f/out.Width,-2.f/out.Height,float(in.Width),float(in.Height)},snapshot ? blend : 0u,{}};
        if (!upload_cb_locked(ctx.Get(),&params,sizeof(params))) return false;
        constexpr UINT vb_capacity=65535u*UINT(sizeof(VERTEX_COLOR));
        const UINT byte_size=count*stride;
        const UINT vb_offset=(s.sprite_vb_cursor<vb_capacity && byte_size<=vb_capacity-s.sprite_vb_cursor)
            ? s.sprite_vb_cursor : 0u;
        D3D11_MAPPED_SUBRESOURCE mapped{};
        const auto map_mode=vb_offset ? D3D11_MAP_WRITE_NO_OVERWRITE : D3D11_MAP_WRITE_DISCARD;
        if (FAILED(ctx->Map(s.sprite_vb.Get(),0,map_mode,0,&mapped))) return false;
        if (map_mode==D3D11_MAP_WRITE_DISCARD) s.sprite_vb_cursor=0u;
        auto* vb_dst=static_cast<unsigned char*>(mapped.pData)+vb_offset;
        bool valid_pose=true;
        const float half_w=0.5f*float(out.Width), half_h=0.5f*float(out.Height);
        float min_x=float(out.Width), min_y=float(out.Height), max_x=0.f, max_y=0.f;
        bool tight_bounds=snapshot;
        auto expand_bounds=[&](float vx,float vy,float vz) noexcept {
            const float inv_w=1.f/(1.f+vz*(1.f/1024.f));
            const float sx=half_w+vx*inv_w, sy=half_h+vy*inv_w;
            if (!std::isfinite(sx) || !std::isfinite(sy)) { tight_bounds=false; return; }
            min_x=(std::min)(min_x,sx); max_x=(std::max)(max_x,sx);
            min_y=(std::min)(min_y,sy); max_y=(std::max)(max_y,sy);
        };
        if (!pose) {
            std::memcpy(vb_dst,data,byte_size);
            if (snapshot) {
                auto scan=[&]<class V>(const std::vector<V>& vertices) noexcept {
                    for (const auto& v:vertices) expand_bounds(v.x,v.y,v.z);
                };
                if (colored) scan(*cmd.colors); else scan(*cmd.quads);
            }
        } else {
            // Combine the object's pose with local polygon coordinates while
            // filling the mapped vertex stream. Never read write-combined memory.
            using namespace DirectX;
            const auto& p=*pose;
            auto m=XMMatrixTranslation(-p.cx,-p.cy,-p.cz)*XMMatrixScaling(p.sx,p.sy,p.sz);
            if (p.rz) m=m*XMMatrixRotationZ(XMConvertToRadians(p.rz));
            if (p.ry) m=m*XMMatrixRotationY(XMConvertToRadians(p.ry));
            if (p.rx) m=m*XMMatrixRotationX(XMConvertToRadians(p.rx));
            // Script2 projects relative to the outermost control's origin.
            // Translate the child in group space before projection. Only the
            // group's screen-space X/Y offset survives the perspective divide.
            float offset_x=p.x,offset_y=p.y;
            if (group) {
                auto g=XMLoadFloat4x4(group);
                offset_x=cmd.outer_depth ? cmd.outer_x : group->_41;
                offset_y=cmd.outer_depth ? cmd.outer_y : group->_42;
                g.r[3]=XMVectorSet(group->_41-offset_x,group->_42-offset_y,group->_43,1);
                m=m*XMMatrixTranslation(p.x,p.y,p.z)*g;
            } else if (p.z) m=m*XMMatrixTranslation(0,0,p.z);
            const auto transform=[&]<class V>(const std::vector<V>& vertices) {
                auto* output=reinterpret_cast<V*>(vb_dst);
                for (auto v:vertices) {
                    XMFLOAT3 t;
                    XMStoreFloat3(&t,XMVector3Transform(XMVectorSet(v.x,v.y,v.z,1),m));
                    v.z=t.z;
                    const float w=1.f+v.z/1024.f;
                    v.x=t.x+offset_x*w; v.y=t.y+offset_y*w;
                    if (v.z<=-1023.f || !std::isfinite(v.x) || !std::isfinite(v.y) ||
                        !std::isfinite(v.z)) return false;
                    if (snapshot) expand_bounds(v.x,v.y,v.z);
                    v.a*=p.alpha;
                    *output++=v;
                }
                return true;
            };
            valid_pose=colored ? transform(*cmd.colors) : transform(*cmd.quads);
        }
        ctx->Unmap(s.sprite_vb.Get(),0);
        if (!valid_pose) return false;
        const UINT next_cursor=(vb_offset+byte_size+15u)&~15u;
        s.sprite_vb_cursor=(next_cursor<vb_capacity) ? next_cursor : vb_capacity;

        const D3D11_VIEWPORT vp{0,0,float(out.Width),float(out.Height),0,1};
        ctx->RSSetViewports(1,&vp);
        ctx->RSSetState(cmd.sprite_cull ? s.backface.Get() : s.raster.Get());
        ctx->IASetInputLayout(s.sprite_layout[colored].Get());
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->IASetVertexBuffers(0,1,s.sprite_vb.GetAddressOf(),&stride,&vb_offset);
        if (!cmd.triangles) ctx->IASetIndexBuffer(s.sprite_ib.Get(),DXGI_FORMAT_R16_UINT,0);
        ctx->VSSetShader(s.sprite_vs.Get(),nullptr,0);
        ctx->VSSetConstantBuffers(0,1,m_cb_dynamic.GetAddressOf());
        ctx->HSSetShader(nullptr,nullptr,0);
        ctx->DSSetShader(nullptr,nullptr,0);
        ctx->GSSetShader(nullptr,nullptr,0);
        ctx->PSSetShader(s.sprite_ps[colored].Get(),nullptr,0);
        ctx->PSSetConstantBuffers(0,1,m_cb_dynamic.GetAddressOf());
        if (!colored) {
            ctx->PSSetSamplers(0,1,sampler ? s.samplers[sampler].GetAddressOf() : m_samp_linear_clamp.GetAddressOf());
            ctx->PSSetShaderResources(0,1,srv.GetAddressOf());
        }
        if (snapshot) {
            ctx->OMSetRenderTargets(0,nullptr,nullptr);
            bool copied_region=false;
            if (tight_bounds && min_x<=max_x && min_y<=max_y) {
                const float wf=static_cast<float>(out.Width), hf=static_cast<float>(out.Height);
                const LONG l=(min_x<=2.0f) ? 0L : (min_x>=wf+2.0f ? LONG(out.Width) : LONG(std::floor(min_x))-2L);
                const LONG t=(min_y<=2.0f) ? 0L : (min_y>=hf+2.0f ? LONG(out.Height) : LONG(std::floor(min_y))-2L);
                const LONG r=(max_x>=wf-2.0f) ? LONG(out.Width) : (max_x<=-2.0f ? 0L : LONG(std::ceil(max_x))+2L);
                const LONG b=(max_y>=hf-2.0f) ? LONG(out.Height) : (max_y<=-2.0f ? 0L : LONG(std::ceil(max_y))+2L);
                if (l<r && t<b && int64_t(r-l)*(b-t)*2<int64_t(out.Width)*out.Height) {
                    const D3D11_BOX box{UINT(l),UINT(t),0,UINT(r),UINT(b),1};
                    ctx->CopySubresourceRegion(backdrop.surface.texture,0,box.left,box.top,0,dst,0,&box);
                    copied_region=true;
                } else if (l>=r || t>=b) {
                    copied_region=true; // Completely off-screen; no pixel shader reads backdrop.
                }
            }
            if (!copied_region) ctx->CopyResource(backdrop.surface.texture,dst);
            ctx->PSSetShaderResources(1,1,&backdrop.surface.srv);
        }
        ctx->OMSetRenderTargets(1,rtv.GetAddressOf(),nullptr);
        ctx->OMSetDepthStencilState(nullptr,0);
        ctx->OMSetBlendState(fixed==6 ? nullptr : s.sprite_over[fixed].Get(),nullptr,0xffffffffu);
        if (cmd.triangles) ctx->Draw(count,0);
        else ctx->DrawIndexed(count/4*6,0,0);
        guard.finish();
    }
    aul2box_bus::report_gpu_metrics("GfxCore",qpc_now_us()-started,0,0,1,0);
    return true;
}

bool GpuEngine::execute_script(FILTER_PROC_VIDEO* video, const ScriptShader& pass,const GfxCorePassV1* raw) {
    if (!g_gfxcore_enabled.load(std::memory_order_relaxed)) return false;
    const size_t sources=raw ? raw->source_count : pass.sources.size();
    const size_t values=raw ? raw->constant_count : pass.constants.size();
    if ((!raw && !video) || pass.index<0 || size_t(pass.index)>=std::size(shaders) ||
        sources>ScriptShader::MaxSources || pass.sampler>5 ||
        values>kDynamicCbBytes/sizeof(float)) return false;
    const auto& code=shaders[pass.index];
    const bool feedback=!pass.steps.empty();
    if (pass.batch_rows && (!raw || !code.compute || pass.varying<0 ||
        size_t(pass.varying)>=values || !pass.groups[1])) return false;
    UINT issued=feedback ? UINT(pass.steps.size()) : 1;
    if (feedback && (pass.varying<0 || size_t(pass.varying)>=pass.constants.size() ||
                     pass.steps.size()>32 || pass.sources.empty() || code.compute)) return false;
    auto* dst=raw ? raw->destination : texture(video,pass.dest);
    if (!dst) return false;
    D3D11_TEXTURE2D_DESC d{};
    dst->GetDesc(&d);
    if (raw && d.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT) return false;
    if (d.Usage!=D3D11_USAGE_DEFAULT || d.SampleDesc.Count!=1 || d.ArraySize!=1 ||
        d.MipLevels!=1 || !d.Width || !d.Height || uint64_t(d.Width)*d.Height>kMaxTexturePixels)
        return false;
    ComPtr<ID3D11Device> dev;
    dst->GetDevice(&dev);
    if (!dev) return false;
    ComPtr<ID3D11DeviceContext> ctx;
    dev->GetImmediateContext(&ctx);
    if (!ctx) return false;

    // Resolve borrowed views before touching context state. Never hold a Lua,
    // host object or image pointer after returning to the filter callback.
    ComPtr<ID3D11ShaderResourceView> input[ScriptShader::MaxSources];
    ID3D11ShaderResourceView* views[ScriptShader::MaxSources]{};
    ID3D11Texture2D* textures[ScriptShader::MaxSources]{};
    bool in_place=false;
    for (size_t i=0;i<sources;++i) {
        auto* src=raw ? raw->sources[i] : (pass.sources[i]==pass.dest ? dst : texture(video,pass.sources[i]));
        if (!src) return false;
        in_place|=src==dst;
        textures[i]=src;
        for (size_t j=0;j<i;++j) if (textures[j]==src) {
            views[i]=views[j];
            break;
        }
        if (views[i]) continue;
        D3D11_TEXTURE2D_DESC sd{};
        src->GetDesc(&sd);
        if (raw) {
            ComPtr<ID3D11Device> owner;
            src->GetDevice(&owner);
            if (owner!=dev || sd.Format!=d.Format) return false;
        }
        if (feedback && !i && (sd.Width!=d.Width || sd.Height!=d.Height || sd.Format!=d.Format)) return false;
        if (sd.SampleDesc.Count!=1 || sd.ArraySize!=1 || !(sd.BindFlags&D3D11_BIND_SHADER_RESOURCE) ||
            FAILED(dev->CreateShaderResourceView(src,nullptr,&input[i]))) return false;
        views[i]=input[i].Get();
    }
    // Resolve external AOVs before locking GfxCore. A stale or unrelated
    // camera must not turn the flare's input image into a depth texture.
    ComPtr<ID3D11ShaderResourceView> depth;
    const bool depthMask=!raw && sources==1 && values>=12 &&
        pass.constants[4]==4 && std::string_view(code.name)=="aul2_lens_visibility";
    if(depthMask && video) {
        const auto host=g_host_version.load(std::memory_order_relaxed);
        if(host>=2011500 && video->get_camera_control_object) {
            aul2box_bus::RenderScope scope(video,host);
            auto stamp=aul2box_bus::current_render;
            stamp.effect_id=stamp.object_id=0;
            using Acquire=ID3D11ShaderResourceView* (*)(ID3D11Device*,const Aul2RenderStamp*,Aul2DepthInfo*,uintptr_t);
            const auto camera=reinterpret_cast<uintptr_t>(video->get_camera_control_object());
            if(stamp.valid && camera) {
                if(auto fn=aul2box_bus::resolve_symbol<Acquire>(aul2box_bus::kModMesh3D,"Mesh3D_AcquireCameraDepthV1")) {
                    Aul2DepthInfo info{};
                    info.struct_size=sizeof(info);
                    depth.Attach(fn(dev.Get(),&stamp,&info,camera));
                    if(info.encoding!=1) depth.Reset();
                    if(depth) views[0]=depth.Get();
                }
            }
        }
    }
    const auto started=qpc_now_us();
    bool cache_hit=false;
    {
        std::lock_guard<std::mutex> lock(m_gpu_mtx);
        if (!ensure_device_locked(dev.Get())) return false;
        const bool lensStack=(sources<=1) && std::string_view(code.name)=="aul2_lens_stack";
        float constants[kDynamicCbBytes/sizeof(float)]{};
        if (values) std::copy_n(raw ? raw->constants : pass.constants.data(),values,constants);
        if (depthMask) constants[10]=depth ? 1.f : 0.f;
        if (lensStack) views[1]=scripts_.lensImages.prepare(dev.Get(),ctx.Get(),constants,values);

        // Parameter-Hash GPU VRAM Texture Cache:
        // Strictly eligible ONLY for pure procedural passes (sources == 0) or single-pass
        // self-contained Optical Flares (aul2_lens_stack with continuation == 0 && last_batch >= 0.5)
        // which never read previous input pixels. Non-procedural passes with mutable host sources
        // NEVER auto-hit here to guarantee 0% stale frames.
        const bool lensSinglePass=lensStack && values>=14 && constants[12]<=0.f && constants[13]>=0.5f;
        const bool cacheable=!feedback && !pass.batch_rows &&
            ((sources==0 && (!code.compute || pass.writes_all)) || lensSinglePass);
        ParamCacheKey cache_key{};
        const size_t cb_hash_bytes=values*sizeof(float);
        if (cacheable) {
            uint64_t input_hash=0ULL;
            if (lensSinglePass) {
                uint64_t lo=0ULL, hi=0ULL;
                ParamHashTextureCache::hash_bytes_128(
                    scripts_.lensImages.status.data(),
                    scripts_.lensImages.status.size()*sizeof(int), lo, hi);
                input_hash=lo ^ (hi << 1) ^ (views[1] ? 0x9E3779B97F4A7C15ULL : 0ULL);
            }
            const uint64_t sh_hash=ParamHashTextureCache::hash_shader_id(
                code.name,code.compute,pass.sampler,pass.groups[0],pass.groups[1],pass.groups[2]);
            cache_key=ParamHashTextureCache::make_key(
                sh_hash,d.Width,d.Height,d.Format,input_hash,
                values ? constants : nullptr,cb_hash_bytes);
            if (m_param_cache.lookup(dev.Get(),ctx.Get(),cache_key,
                                     values ? constants : nullptr,cb_hash_bytes,dst)) {
                cache_hit=true;
            }
        }

        if (!cache_hit) {
            Output out, other;
            Output* final=&out;
            // When all inputs are distinct from the destination the only
            // write is issued after all fallible steps have succeeded. Avoid
            // staging and copying an entire frame. Aliasing or feedback still
            // uses the pool to preserve atomic fallback on preparation failure.
            ComPtr<ID3D11UnorderedAccessView> direct_uav;
            ComPtr<ID3D11RenderTargetView> direct_rtv;
            if (!in_place && !feedback && d.Format==DXGI_FORMAT_R16G16B16A16_FLOAT) {
                if (code.compute && (d.BindFlags&D3D11_BIND_UNORDERED_ACCESS))
                    dev->CreateUnorderedAccessView(dst,nullptr,&direct_uav);
                if (!code.compute && (d.BindFlags&D3D11_BIND_RENDER_TARGET))
                    dev->CreateRenderTargetView(dst,nullptr,&direct_rtv);
            }
            const bool direct=direct_uav || direct_rtv;
            if (feedback && !frame_pool.exchange(dev.Get(),d.Width,d.Height,d.Format,other.surface,&other.rtv))
                return false;
            if (!direct && !frame_pool.exchange(dev.Get(),d.Width,d.Height,d.Format,out.surface,
                                     code.compute ? nullptr : &out.rtv)) return false;

            if (!ensure_sampler_locked(dev.Get(),pass.sampler)) return false;
            auto* sampler=scripts_.samplers[pass.sampler].Get();
            if (code.compute) {
                auto& cs=scripts_.compute[pass.index];
                if (!cs && FAILED(dev->CreateComputeShader(code.code,code.bytes,nullptr,&cs))) return false;
            } else {
                auto& ps=scripts_.pixel[pass.index];
                if (!ps) {
                    const void* ps_code=lensStack ? static_cast<const void*>(g_lens_stack_cinema_ps_dxbc)
                                                  : static_cast<const void*>(code.code);
                    const size_t ps_bytes=lensStack ? sizeof(g_lens_stack_cinema_ps_dxbc) : code.bytes;
                    if (FAILED(dev->CreatePixelShader(ps_code,ps_bytes,nullptr,&ps))) return false;
                }
                if (!scripts_.vertex && FAILED(dev->CreateVertexShader(bytecode_0,sizeof(bytecode_0),
                        nullptr,&scripts_.vertex))) return false;
                if (!scripts_.raster) {
                    D3D11_RASTERIZER_DESC rd{};
                    rd.FillMode=D3D11_FILL_SOLID; rd.CullMode=D3D11_CULL_NONE; rd.DepthClipEnable=TRUE;
                    if (FAILED(dev->CreateRasterizerState(&rd,&scripts_.raster))) return false;
                }
            }
            ensure_script_scope_locked(dev.Get());
            const UINT bindings=lensStack ? 2u : UINT(sources);
            ScriptScope guard(ctx.Get(),scripts_.isolated.Get(),code.compute,bindings);
            if (feedback) constants[pass.varying]=pass.steps.front();
            if (!upload_cb_locked(ctx.Get(),constants,sizeof(constants))) return false;
            auto* cb=m_cb_dynamic.Get();
            if (code.compute) {
                // A histogram or sparse compute pass may only overwrite some texels.
                if (!direct && !pass.writes_all) ctx->CopyResource(out.surface.texture,dst);
                ctx->CSSetShader(scripts_.compute[pass.index].Get(),nullptr,0);
                ctx->CSSetConstantBuffers(0,1,&cb);
                ctx->CSSetSamplers(0,1,&sampler);
                ctx->CSSetShaderResources(0,UINT(sources),views);
                ctx->CSSetUnorderedAccessViews(0,1,direct ? direct_uav.GetAddressOf() : &out.surface.uav,nullptr);
                if (!pass.batch_rows) {
                    ctx->Dispatch(pass.groups[0],pass.groups[1],pass.groups[2]);
                } else {
                    // Only internal commands with a private scratch destination
                    // opt in. A failed CB upload cannot partially commit an image.
                    issued=0;
                    for (UINT y=0; y<pass.groups[1]; y+=pass.batch_rows) {
                        if (y) {
                            constants[pass.varying]=float(y);
                            if (!upload_cb_locked(ctx.Get(),constants,sizeof(constants))) return false;
                        }
                        ctx->Dispatch(pass.groups[0],std::min(pass.batch_rows,pass.groups[1]-y),pass.groups[2]);
                        ++issued;
                    }
                }
            } else {
                const D3D11_VIEWPORT vp{0,0,float(d.Width),float(d.Height),0,1};
                ctx->RSSetViewports(1,&vp);
                ctx->RSSetState(scripts_.raster.Get());
                ctx->IASetInputLayout(nullptr);
                ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                ctx->VSSetShader(scripts_.vertex.Get(),nullptr,0);
                ctx->HSSetShader(nullptr,nullptr,0);
                ctx->DSSetShader(nullptr,nullptr,0);
                ctx->GSSetShader(nullptr,nullptr,0);
                ctx->PSSetShader(scripts_.pixel[pass.index].Get(),nullptr,0);
                ctx->PSSetConstantBuffers(0,1,&cb);
                ctx->PSSetSamplers(0,1,&sampler);
                ctx->PSSetShaderResources(0,bindings,views);
                ctx->OMSetRenderTargets(1,direct ? direct_rtv.GetAddressOf() : &out.rtv,nullptr);
                ctx->OMSetDepthStencilState(nullptr,0);
                ctx->OMSetBlendState(nullptr,nullptr,0xffffffffu);
                ctx->Draw(3,0);
                // No host copies or callbacks inside the loop. Switch t0 before
                // binding the previous read surface as output. Other inputs stay fixed.
                for (size_t i=1;i<pass.steps.size();++i) {
                    // Fixed-kernel feedback can reuse the bound constant buffer.
                    // Preserve signed zero for shaders that inspect raw bits.
                    if (std::memcmp(&constants[pass.varying], &pass.steps[i], sizeof(float)) != 0) {
                        constants[pass.varying]=pass.steps[i];
                        if (!upload_cb_locked(ctx.Get(),constants,sizeof(constants))) return false;
                    }
                    auto* read=final->surface.srv;
                    final=(i&1) ? &other : &out;
                    ctx->OMSetRenderTargets(0,nullptr,nullptr);
                    ctx->PSSetShaderResources(0,1,&read);
                    ctx->OMSetRenderTargets(1,&final->rtv,nullptr);
                    ctx->Draw(3,0);
                }
            }
            guard.finish();
            ID3D11Texture2D* produced=direct ? dst : final->surface.texture;
            if (cacheable) {
                m_param_cache.store(dev.Get(),ctx.Get(),cache_key,
                                    values ? constants : nullptr,cb_hash_bytes,produced);
            }
            if (!direct) ctx->CopyResource(dst,final->surface.texture);
        }
    }
    aul2box_bus::report_gpu_metrics("GfxCore",qpc_now_us()-started,0,0,cache_hit ? 0u : issued,0);
    return true;
}
} // namespace gfxcore
