#pragma once
#include "host_texture_views.hpp"
#include <cstdint>
#include <utility>

namespace aul2box {

// Borrowed only during a synchronous plugin invocation. A slot is exclusive
// until release. Only private, fully overwritten scratch surfaces are eligible.
struct ScratchSurface {
    UINT size;
    UINT slot;
    uint64_t serial;
    ID3D11Texture2D* texture;
    ID3D11ShaderResourceView* srv;
    ID3D11UnorderedAccessView* uav;
};
using ExchangeScratch = bool (*)(ID3D11Device*, UINT, UINT, DXGI_FORMAT, ScratchSurface*) noexcept;

class SurfaceLease {
    HMODULE provider_ = nullptr;
    ExchangeScratch exchange_ = nullptr;
    ID3D11RenderTargetView* rtv_ = nullptr;
    using AcquireRender = bool (*)(ID3D11Device*,UINT,UINT,DXGI_FORMAT,ScratchSurface*,ID3D11RenderTargetView**) noexcept;
    ScratchSurface value_{sizeof(ScratchSurface),0,0,nullptr,nullptr,nullptr};
public:
    SurfaceLease() = default;
    SurfaceLease(const SurfaceLease&) = delete;
    SurfaceLease& operator=(const SurfaceLease&) = delete;
    SurfaceLease(SurfaceLease&& o) noexcept { *this = std::move(o); }
    SurfaceLease& operator=(SurfaceLease&& o) noexcept {
        if (this != &o) {
            reset();
            provider_ = std::exchange(o.provider_,nullptr);
            exchange_ = std::exchange(o.exchange_,nullptr);
            rtv_ = std::exchange(o.rtv_,nullptr);
            value_ = o.value_;
            o.value_ = {sizeof(ScratchSurface),0,0,nullptr,nullptr,nullptr};
        }
        return *this;
    }
    void reset() noexcept {
        if (value_.serial && exchange_) exchange_(nullptr,0,0,DXGI_FORMAT_UNKNOWN,&value_);
        if (provider_) FreeLibrary(provider_);
        provider_ = nullptr;
        exchange_ = nullptr;
        rtv_ = nullptr;
        value_ = {sizeof(ScratchSurface),0,0,nullptr,nullptr,nullptr};
    }
    bool acquire(ID3D11Device* device, UINT width, UINT height, DXGI_FORMAT format, bool render=false) noexcept {
        if (provider_ || !device || !GetModuleHandleExW(0,L"GfxCore.aux2",&provider_)) return false;
        exchange_ = reinterpret_cast<ExchangeScratch>(GetProcAddress(provider_,"GfxCore_FrameSurfaceV1"));
        if (exchange_) {
            if (render) {
                auto fn = reinterpret_cast<AcquireRender>(GetProcAddress(provider_,"GfxCore_RenderSurfaceV1"));
                if (fn && fn(device,width,height,format,&value_,&rtv_)) return true;
            } else if (exchange_(device,width,height,format,&value_)) return true;
        }
        reset();
        return false;
    }
    bool acquire_render(ID3D11Device* dev,UINT w,UINT h,DXGI_FORMAT fmt) noexcept {
        return acquire(dev,w,h,fmt,true);
    }
    ID3D11RenderTargetView* rtv() const noexcept { return rtv_; }
    const ScratchSurface* operator->() const noexcept { return &value_; }
    ~SurfaceLease() noexcept { reset(); }
};

// A pass reads from an SRV and writes to a distinct UAV, except when
// separated by an explicit intermediate pass. Keep the host image intact
// until success. Local scratch remains the fallback without GfxCore.
class FrameGraph {
    SurfaceLease source_, result_;
    ID3D11Texture2D* target_;
    ID3D11DeviceContext* ctx_;
    HostTextureViews host_;
public:
    ID3D11ShaderResourceView* input;
    ID3D11UnorderedAccessView* output;
    FrameGraph(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11Texture2D* target,
               const D3D11_TEXTURE2D_DESC& desc, DXGI_FORMAT fmt,
               TexturePass pass = TexturePass::Filter, bool read_result = false) noexcept
        : target_(target), ctx_(ctx), host_(dev,target,desc,fmt,pass),
          input(host_.input.Get()), output(read_result ? nullptr : host_.output.Get()) {
        if (pass!=TexturePass::WriteOnly && !input && ctx_ && target_ &&
            source_.acquire(dev,desc.Width,desc.Height,fmt)) {
            ctx_->CopySubresourceRegion(source_->texture,0,0,0,0,target_,0,nullptr);
            input = source_->srv;
        }
        if (!output && pass!=TexturePass::ReadOnly && result_.acquire(dev,desc.Width,desc.Height,fmt))
            output = result_->uav;
    }
    ID3D11Texture2D* input_texture() const noexcept {
        return source_->texture ? source_->texture : target_;
    }
    ID3D11ShaderResourceView* result_srv() const noexcept { return result_->srv; }

    template<class Guard>
    void commit(Guard& guard, ID3D11Texture2D* local) const noexcept {
        auto* completed = result_->texture ? result_->texture : local;
        if (!completed || !ctx_ || !target_) return;
        guard.unbind_compute_io();
        ctx_->CopySubresourceRegion(target_,0,0,0,0,completed,0,nullptr);
    }
};

} // namespace aul2box
