#pragma once
#include "../../PublicSDK/frame_graph.hpp"
#include <array>
#include <mutex>

namespace gfxcore {

class FramePool {
    using Texture = Microsoft::WRL::ComPtr<ID3D11Texture2D>;
    struct Slot {
        ID3D11Device* device{};
        UINT w{},h{};
        DXGI_FORMAT format{};
        uint64_t serial{}, age{}, bytes{};
        bool discard{};
        Texture texture;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
        Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> uav;
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv;
    };
    static constexpr uint64_t budget = 256ull << 20;
    std::array<Slot,8> slots_{};
    std::mutex mutex_;
    uint64_t epoch_ = 0, bytes_ = 0;
    bool active_ = false;
    void drop(Slot& s) {
        bytes_ -= s.bytes;
        s = {};
    }
    Slot* oldest() {
        Slot* result = nullptr;
        for (auto& s:slots_) {
            if (s.serial || !s.texture) continue;
            if (!result || s.age < result->age) result = &s;
        }
        return result;
    }
public:
    void start() {
        std::lock_guard<std::mutex> lock(mutex_);
        active_ = true;
    }
    uint64_t purge(bool shutdown = false) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (shutdown) active_ = false;
        const auto before = bytes_;
        for (auto& s:slots_) {
            if (!s.serial) drop(s);
            else s.discard = true;
        }
        return before - bytes_;
    }
    uint64_t resident() {
        std::lock_guard<std::mutex> lock(mutex_);
        return bytes_;
    }
    bool exchange(ID3D11Device* dev, UINT w, UINT h, DXGI_FORMAT format, aul2box::ScratchSurface& view,
                  ID3D11RenderTargetView** render=nullptr) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!dev) {
            if (!view.serial || view.slot>=slots_.size()) return false;
            auto& s = slots_[view.slot];
            if (s.serial!=view.serial) return false;
            s.serial=0;
            if (s.discard) drop(s);
            return true;
        }
        if (!active_ || !w || !h || w>16384 || h>16384 || view.serial) return false;
        unsigned stride=0;
        switch (format) {
            case DXGI_FORMAT_R16G16B16A16_UNORM:
            case DXGI_FORMAT_R16G16B16A16_FLOAT: stride=8; break;
            case DXGI_FORMAT_R32G32B32A32_FLOAT: stride=16; break;
            case DXGI_FORMAT_R16_FLOAT: stride=2; break;
            case DXGI_FORMAT_R32_FLOAT:
            case DXGI_FORMAT_R16G16_FLOAT:
            case DXGI_FORMAT_R8G8B8A8_UNORM:
            case DXGI_FORMAT_R10G10B10A2_UNORM: stride=4; break;
            default: return false;
        }
        const uint64_t needed=uint64_t(w)*h*stride;
        if (needed>budget) return false;
        Slot* chosen=nullptr;
        for (auto& s:slots_) {
            if (s.serial) continue;
            if (s.device && s.device!=dev) drop(s);
            if (!s.texture) {
                if (!chosen) chosen=&s;
            } else if (s.w==w && s.h==h && s.format==format) {
                chosen=&s;
                break;
            }
        }
        if (!chosen) {
            chosen=oldest();
            if (!chosen) return false;
            drop(*chosen);
        }
        if (!chosen->texture) {
            while (bytes_+needed>budget) {
                auto* old=oldest();
                if (!old) return false;
                drop(*old);
            }
            D3D11_TEXTURE2D_DESC d{};
            d.Width=w; d.Height=h; d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
            d.Format=format; d.Usage=D3D11_USAGE_DEFAULT;
            d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS;
            UINT support=0;
            if (SUCCEEDED(dev->CheckFormatSupport(format,&support)) && (support&D3D11_FORMAT_SUPPORT_RENDER_TARGET))
                d.BindFlags |= D3D11_BIND_RENDER_TARGET;
            else if (render) return false;
            Slot fresh{};
            if (FAILED(dev->CreateTexture2D(&d,nullptr,&fresh.texture)) ||
                FAILED(dev->CreateShaderResourceView(fresh.texture.Get(),nullptr,&fresh.srv)) ||
                FAILED(dev->CreateUnorderedAccessView(fresh.texture.Get(),nullptr,&fresh.uav))) return false;
            fresh.device=dev; fresh.w=w; fresh.h=h; fresh.format=format; fresh.bytes=needed;
            *chosen=std::move(fresh);
            bytes_+=needed;
        }
        auto& s=*chosen;
        if (render) {
            if (!s.rtv && FAILED(dev->CreateRenderTargetView(s.texture.Get(),nullptr,&s.rtv))) return false;
            *render=s.rtv.Get();
        }
        s.age=s.serial=++epoch_;
        view={sizeof(view),UINT(chosen-slots_.data()),s.serial,s.texture.Get(),s.srv.Get(),s.uav.Get()};
        return true;
    }
};

inline FramePool frame_pool;
} // namespace gfxcore
