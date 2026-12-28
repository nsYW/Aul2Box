#include "gpu_engine.hpp"
#include "frame_pool.hpp"
#include "../../PublicSDK/d3d11_state_guard.hpp"
#include <cstring>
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

bool GpuEngine::execute_script(FILTER_PROC_VIDEO* video, const ScriptShader& pass,const GfxCorePassV1* raw) {
    const size_t sources=raw ? raw->source_count : pass.sources.size();
    const size_t values=raw ? raw->constant_count : pass.constants.size();
    if ((!raw && !video) || pass.index<0 || size_t(pass.index)>=std::size(shaders) ||
        sources>ScriptShader::MaxSources || pass.sampler>5 ||
        values>kDynamicCbBytes/sizeof(float)) return false;
    const auto& code=shaders[pass.index];
    const bool feedback=!pass.steps.empty();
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
    const auto started=qpc_now_us();
    {
        std::lock_guard<std::mutex> lock(m_gpu_mtx);
        if (!ensure_device_locked(dev.Get())) return false;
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

        if (pass.sampler && !scripts_.samplers[pass.sampler]) {
            constexpr D3D11_TEXTURE_ADDRESS_MODE modes[] = {
                D3D11_TEXTURE_ADDRESS_BORDER,D3D11_TEXTURE_ADDRESS_BORDER,
                D3D11_TEXTURE_ADDRESS_CLAMP,D3D11_TEXTURE_ADDRESS_WRAP,
                D3D11_TEXTURE_ADDRESS_MIRROR,D3D11_TEXTURE_ADDRESS_BORDER};
            D3D11_SAMPLER_DESC sd{};
            sd.Filter=pass.sampler==5 ? D3D11_FILTER_MIN_MAG_MIP_POINT : D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
            sd.AddressU=sd.AddressV=sd.AddressW=modes[pass.sampler];
            sd.MaxAnisotropy=1; sd.ComparisonFunc=D3D11_COMPARISON_NEVER;
            sd.MaxLOD=D3D11_FLOAT32_MAX;
            if (FAILED(dev->CreateSamplerState(&sd,&scripts_.samplers[pass.sampler]))) return false;
        }
        auto* sampler=scripts_.samplers[pass.sampler].Get();
        if (code.compute) {
            auto& cs=scripts_.compute[pass.index];
            if (!cs && FAILED(dev->CreateComputeShader(code.code,code.bytes,nullptr,&cs))) return false;
        } else {
            auto& ps=scripts_.pixel[pass.index];
            if (!ps && FAILED(dev->CreatePixelShader(code.code,code.bytes,nullptr,&ps))) return false;
            if (!scripts_.vertex && FAILED(dev->CreateVertexShader(bytecode_0,sizeof(bytecode_0),
                    nullptr,&scripts_.vertex))) return false;
            if (!scripts_.raster) {
                D3D11_RASTERIZER_DESC rd{};
                rd.FillMode=D3D11_FILL_SOLID; rd.CullMode=D3D11_CULL_NONE; rd.DepthClipEnable=TRUE;
                if (FAILED(dev->CreateRasterizerState(&rd,&scripts_.raster))) return false;
            }
        }
        if (!scripts_.tried_isolation) {
            scripts_.tried_isolation=true;
            ComPtr<ID3D11Device1> device1;
            if (SUCCEEDED(dev.As(&device1))) {
                const D3D_FEATURE_LEVEL level=dev->GetFeatureLevel();
                const UINT flags=(dev->GetCreationFlags()&D3D11_CREATE_DEVICE_SINGLETHREADED)
                    ? UINT(D3D11_1_CREATE_DEVICE_CONTEXT_STATE_SINGLETHREADED) : 0u;
                device1->CreateDeviceContextState(flags,&level,1,D3D11_SDK_VERSION,
                    __uuidof(ID3D11Device),nullptr,&scripts_.isolated);
            }
        }
        ScriptScope guard(ctx.Get(),scripts_.isolated.Get(),code.compute,UINT(sources));
        float constants[kDynamicCbBytes/sizeof(float)]{};
        if (values) std::copy_n(raw ? raw->constants : pass.constants.data(),values,constants);
        if (feedback) constants[pass.varying]=pass.steps.front();
        if (!upload_cb_locked(ctx.Get(),constants,sizeof(constants))) return false;
        auto* cb=m_cb_dynamic.Get();
        if (code.compute) {
            // A histogram or sparse compute pass may only overwrite some texels.
            if (!direct) ctx->CopyResource(out.surface.texture,dst);
            ctx->CSSetShader(scripts_.compute[pass.index].Get(),nullptr,0);
            ctx->CSSetConstantBuffers(0,1,&cb);
            ctx->CSSetSamplers(0,1,&sampler);
            ctx->CSSetShaderResources(0,UINT(sources),views);
            ctx->CSSetUnorderedAccessViews(0,1,direct ? direct_uav.GetAddressOf() : &out.surface.uav,nullptr);
            ctx->Dispatch(pass.groups[0],pass.groups[1],pass.groups[2]);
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
            ctx->PSSetShaderResources(0,UINT(sources),views);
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
        if (!direct) ctx->CopyResource(dst,final->surface.texture);
    }
    aul2box_bus::report_gpu_metrics("GfxCore",qpc_now_us()-started,0,0,feedback ? UINT(pass.steps.size()) : 1,0);
    return true;
}
} // namespace gfxcore
