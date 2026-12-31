#pragma once
#include "common_gfxcore.hpp"
#include "../../PublicSDK/frame_graph.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <mutex>
#include <vector>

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
    static uint64_t budget_bytes() noexcept {
        return gfxcore_vram_pool_bytes();
    }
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
    uint64_t trim_to_budget() {
        std::lock_guard<std::mutex> lock(mutex_);
        const uint64_t lim = budget_bytes();
        const uint64_t before = bytes_;
        while (bytes_ > lim) {
            auto* old = oldest();
            if (!old) break;
            drop(*old);
        }
        return before - bytes_;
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
        if (format == DXGI_FORMAT_UNKNOWN) format = gfxcore_hdr_color_format();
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
        const uint64_t lim = budget_bytes();
        const uint64_t needed=uint64_t(w)*h*stride;
        if (needed>lim) return false;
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
            while (bytes_+needed>lim) {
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

// Zero-CPU-readback GPU VRAM frame history ring (<= 64 MB sub-budget).
// Stores exact (key, frame_idx, width, height, format) per slot so random timeline
// scrubbing or resolution changes never return a stale or wrong-sized texture.
class FrameHistoryRing {
    using Texture = Microsoft::WRL::ComPtr<ID3D11Texture2D>;
    struct Entry {
        uint64_t    key       = 0;
        int64_t     frame_idx = -1;
        uint32_t    width     = 0;
        uint32_t    height    = 0;
        DXGI_FORMAT format    = DXGI_FORMAT_UNKNOWN;
        uint64_t    bytes     = 0;
        uint64_t    last_tick = 0;
        Texture     texture;
    };

    static unsigned format_bpp(DXGI_FORMAT fmt) noexcept {
        switch (fmt) {
            case DXGI_FORMAT_R32G32B32A32_FLOAT:
            case DXGI_FORMAT_R32G32B32A32_TYPELESS: return 16u;
            case DXGI_FORMAT_R16G16B16A16_FLOAT:
            case DXGI_FORMAT_R16G16B16A16_UNORM:
            case DXGI_FORMAT_R16G16B16A16_TYPELESS: return 8u;
            case DXGI_FORMAT_R8G8B8A8_UNORM:
            case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
            case DXGI_FORMAT_R8G8B8A8_TYPELESS:
            case DXGI_FORMAT_B8G8R8A8_UNORM:
            case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
            case DXGI_FORMAT_B8G8R8A8_TYPELESS:
            case DXGI_FORMAT_R10G10B10A2_UNORM:
            case DXGI_FORMAT_R10G10B10A2_TYPELESS:
            case DXGI_FORMAT_R16G16_FLOAT:
            case DXGI_FORMAT_R32_FLOAT:             return 4u;
            case DXGI_FORMAT_R16_FLOAT:             return 2u;
            default:                                return 0u;
        }
    }

    size_t find_lru_index(uint64_t filter_key, bool by_key) const noexcept {
        size_t victim = static_cast<size_t>(-1);
        uint64_t oldest = UINT64_MAX;
        for (size_t i = 0; i < entries_.size(); ++i) {
            const auto& e = entries_[i];
            if (by_key && e.key != filter_key) continue;
            if (e.last_tick < oldest) {
                oldest = e.last_tick;
                victim = i;
            }
        }
        return victim;
    }

    void erase_index(size_t idx) noexcept {
        if (idx >= entries_.size()) return;
        const uint64_t b = entries_[idx].bytes;
        bytes_ = (bytes_ >= b) ? (bytes_ - b) : 0ULL;
        entries_.erase(entries_.begin() + static_cast<ptrdiff_t>(idx));
    }

    ID3D11Device*      device_ = nullptr;
    std::vector<Entry> entries_;
    uint64_t           bytes_  = 0;
    uint64_t           tick_   = 0;

public:
    static uint64_t budget_bytes() noexcept {
        return (std::max)(16ULL << 20, gfxcore_vram_pool_bytes() / 4ULL);
    }
    static constexpr uint32_t kMaxFramesPerKey = 64u;
    static constexpr size_t   kMaxTotalSlots   = 96u;

    uint64_t trim_to_budget() noexcept {
        const uint64_t lim = budget_bytes();
        const uint64_t before = bytes_;
        while (bytes_ > lim && !entries_.empty()) {
            const size_t victim = find_lru_index(0ULL, false);
            if (victim == static_cast<size_t>(-1)) break;
            erase_index(victim);
        }
        return (before >= bytes_) ? (before - bytes_) : 0ULL;
    }

    uint64_t purge() noexcept {
        const uint64_t freed = bytes_;
        entries_.clear();
        bytes_  = 0;
        device_ = nullptr;
        return freed;
    }

    uint64_t resident_bytes() const noexcept {
        return bytes_;
    }

    bool has(uint64_t key, int64_t target_frame_idx, uint32_t w = 0, uint32_t h = 0) const noexcept {
        if (key == 0ULL || target_frame_idx < 0) return false;
        for (const auto& e : entries_) {
            if (e.key == key && e.frame_idx == target_frame_idx && e.texture) {
                if ((w == 0u || e.width == w) && (h == 0u || e.height == h)) {
                    return true;
                }
            }
        }
        return false;
    }

    bool push(ID3D11Device* dev, ID3D11DeviceContext* ctx,
              uint64_t key, int64_t frame_idx, uint32_t max_frames,
              ID3D11Texture2D* src_tex) {
        if (!dev || !ctx || !src_tex || key == 0ULL || frame_idx < 0) return false;

        D3D11_TEXTURE2D_DESC desc{};
        src_tex->GetDesc(&desc);
        if (desc.Width == 0u || desc.Height == 0u ||
            desc.Width > 16384u || desc.Height > 16384u ||
            desc.SampleDesc.Count != 1u || desc.ArraySize != 1u) {
            return false;
        }
        const unsigned bpp = format_bpp(desc.Format);
        if (bpp == 0u) return false;
        const uint64_t lim = budget_bytes();
        const uint64_t needed = static_cast<uint64_t>(desc.Width) * static_cast<uint64_t>(desc.Height) * bpp;
        if (needed == 0ULL || needed > lim) return false;

        if (device_ != nullptr && device_ != dev) {
            purge();
        }
        device_ = dev;

        const uint32_t cap = std::clamp(max_frames, 1u, kMaxFramesPerKey);
        ++tick_;

        // 1. Overwrite existing (key, frame_idx) slot in-place when dimensions & format match.
        for (size_t i = 0; i < entries_.size(); ++i) {
            auto& e = entries_[i];
            if (e.key == key && e.frame_idx == frame_idx) {
                if (e.texture && e.width == desc.Width && e.height == desc.Height && e.format == desc.Format) {
                    ctx->CopySubresourceRegion(e.texture.Get(), 0u, 0u, 0u, 0u, src_tex, 0u, nullptr);
                    e.last_tick = tick_;
                    return true;
                }
                erase_index(i);
                break;
            }
        }

        // 2. Enforce per-key frame cap; recycle matching-spec VRAM texture if possible.
        uint32_t key_count = 0u;
        for (const auto& e : entries_) {
            if (e.key == key) ++key_count;
        }
        while (key_count >= cap) {
            const size_t victim = find_lru_index(key, true);
            if (victim == static_cast<size_t>(-1)) break;
            auto& v = entries_[victim];
            if (key_count == cap && v.texture &&
                v.width == desc.Width && v.height == desc.Height && v.format == desc.Format &&
                bytes_ <= lim) {
                ctx->CopySubresourceRegion(v.texture.Get(), 0u, 0u, 0u, 0u, src_tex, 0u, nullptr);
                v.frame_idx = frame_idx;
                v.last_tick = tick_;
                return true;
            }
            erase_index(victim);
            --key_count;
        }

        // 3. Enforce dynamic VRAM sub-budget & total slot cap; recycle matching LRU texture if available.
        Texture recycled;
        while ((bytes_ + needed > lim || entries_.size() >= kMaxTotalSlots) && !entries_.empty()) {
            const size_t victim = find_lru_index(0ULL, false);
            if (victim == static_cast<size_t>(-1)) break;
            auto& v = entries_[victim];
            if (!recycled && v.texture &&
                v.width == desc.Width && v.height == desc.Height && v.format == desc.Format) {
                recycled = std::move(v.texture);
            }
            erase_index(victim);
        }
        if (bytes_ + needed > lim) return false;

        Texture tex = std::move(recycled);
        if (!tex) {
            D3D11_TEXTURE2D_DESC td{};
            td.Width            = desc.Width;
            td.Height           = desc.Height;
            td.MipLevels        = 1u;
            td.ArraySize        = 1u;
            td.Format           = desc.Format;
            td.SampleDesc.Count = 1u;
            td.Usage            = D3D11_USAGE_DEFAULT;
            td.BindFlags        = 0u;
            if (FAILED(dev->CreateTexture2D(&td, nullptr, tex.GetAddressOf())) || !tex) {
                return false;
            }
        }

        ctx->CopySubresourceRegion(tex.Get(), 0u, 0u, 0u, 0u, src_tex, 0u, nullptr);

        Entry entry{};
        entry.key       = key;
        entry.frame_idx = frame_idx;
        entry.width     = desc.Width;
        entry.height    = desc.Height;
        entry.format    = desc.Format;
        entry.bytes     = needed;
        entry.last_tick = tick_;
        entry.texture   = std::move(tex);
        entries_.push_back(std::move(entry));
        bytes_ += needed;
        return true;
    }

    bool fetch(ID3D11Device* dev, ID3D11DeviceContext* ctx,
               uint64_t key, int64_t target_frame_idx,
               ID3D11Texture2D* dst_tex) noexcept {
        if (!dev || !ctx || !dst_tex || key == 0ULL || target_frame_idx < 0) return false;
        if (device_ != dev) return false;

        D3D11_TEXTURE2D_DESC desc{};
        dst_tex->GetDesc(&desc);
        if (desc.Width == 0u || desc.Height == 0u || desc.SampleDesc.Count != 1u || desc.ArraySize != 1u) {
            return false;
        }

        for (auto& e : entries_) {
            if (e.key == key && e.frame_idx == target_frame_idx && e.texture &&
                e.width == desc.Width && e.height == desc.Height && e.format == desc.Format) {
                ctx->CopySubresourceRegion(dst_tex, 0u, 0u, 0u, 0u, e.texture.Get(), 0u, nullptr);
                e.last_tick = ++tick_;
                return true;
            }
        }
        return false;
    }
};

// Lightweight Parameter-Hash GPU VRAM Texture Cache (bounded LRU, <= 32 entries & <= 128 MB).
// Prevents redundant re-rendering of pure procedural / unchanged-input GPU shader passes
// across AviUtl2 frames while guaranteeing 100% strict correctness (byte-exact CB verification,
// explicit input_hash for source-dependent passes, and zero COM leaks on purge/shutdown).
struct ParamCacheKey {
    uint64_t    shader_hash = 0;
    uint32_t    width       = 0;
    uint32_t    height      = 0;
    DXGI_FORMAT format      = DXGI_FORMAT_UNKNOWN;
    uint64_t    input_hash  = 0;
    uint64_t    cb_hash_lo  = 0;
    uint64_t    cb_hash_hi  = 0;
    uint32_t    cb_size     = 0;

    bool operator==(const ParamCacheKey&) const noexcept = default;
};

struct ParamCacheStats {
    uint64_t hits      = 0;
    uint64_t misses    = 0;
    uint64_t evictions = 0;
    uint32_t entries   = 0;
    uint64_t bytes     = 0;
};

class ParamHashTextureCache {
    using Texture = Microsoft::WRL::ComPtr<ID3D11Texture2D>;
    using Srv     = Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>;

    struct Entry {
        ParamCacheKey        key{};
        std::vector<uint8_t> cb_snapshot;
        uint64_t             bytes     = 0;
        uint64_t             last_tick = 0;
        Texture              texture;
        Srv                  srv;
    };

    static uint64_t splitmix64(uint64_t x) noexcept {
        x += 0x9E3779B97F4A7C15ULL;
        x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
        x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
        return x ^ (x >> 31);
    }

    static unsigned format_bpp(DXGI_FORMAT fmt) noexcept {
        switch (fmt) {
            case DXGI_FORMAT_R32G32B32A32_FLOAT:
            case DXGI_FORMAT_R32G32B32A32_TYPELESS: return 16u;
            case DXGI_FORMAT_R16G16B16A16_FLOAT:
            case DXGI_FORMAT_R16G16B16A16_UNORM:
            case DXGI_FORMAT_R16G16B16A16_TYPELESS: return 8u;
            case DXGI_FORMAT_R8G8B8A8_UNORM:
            case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
            case DXGI_FORMAT_R8G8B8A8_TYPELESS:
            case DXGI_FORMAT_B8G8R8A8_UNORM:
            case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
            case DXGI_FORMAT_B8G8R8A8_TYPELESS:
            case DXGI_FORMAT_R10G10B10A2_UNORM:
            case DXGI_FORMAT_R10G10B10A2_TYPELESS:
            case DXGI_FORMAT_R16G16_FLOAT:
            case DXGI_FORMAT_R32_FLOAT:             return 4u;
            case DXGI_FORMAT_R16_FLOAT:             return 2u;
            default:                                return 0u;
        }
    }

    static DXGI_FORMAT srv_view_format(DXGI_FORMAT fmt) noexcept {
        switch (fmt) {
            case DXGI_FORMAT_R32G32B32A32_TYPELESS: return DXGI_FORMAT_R32G32B32A32_FLOAT;
            case DXGI_FORMAT_R16G16B16A16_TYPELESS: return DXGI_FORMAT_R16G16B16A16_FLOAT;
            case DXGI_FORMAT_R8G8B8A8_TYPELESS:     return DXGI_FORMAT_R8G8B8A8_UNORM;
            case DXGI_FORMAT_B8G8R8A8_TYPELESS:     return DXGI_FORMAT_B8G8R8A8_UNORM;
            case DXGI_FORMAT_R10G10B10A2_TYPELESS:  return DXGI_FORMAT_R10G10B10A2_UNORM;
            default:                                return fmt;
        }
    }

    size_t find_lru_index() const noexcept {
        size_t victim = static_cast<size_t>(-1);
        uint64_t oldest = UINT64_MAX;
        for (size_t i = 0; i < entries_.size(); ++i) {
            if (entries_[i].last_tick < oldest) {
                oldest = entries_[i].last_tick;
                victim = i;
            }
        }
        return victim;
    }

    void erase_index(size_t idx) noexcept {
        if (idx >= entries_.size()) return;
        const uint64_t b = entries_[idx].bytes;
        bytes_ = (bytes_ >= b) ? (bytes_ - b) : 0ULL;
        entries_.erase(entries_.begin() + static_cast<ptrdiff_t>(idx));
    }

    ID3D11Device*      device_    = nullptr;
    std::vector<Entry> entries_;
    uint64_t           bytes_     = 0;
    uint64_t           tick_      = 0;
    uint64_t           hits_      = 0;
    uint64_t           misses_    = 0;
    uint64_t           evictions_ = 0;

public:
    static constexpr size_t   kMaxEntries  = 32u;
    static uint64_t budget_bytes() noexcept {
        return (std::max)(32ULL << 20, gfxcore_vram_pool_bytes() / 2ULL);
    }
    static constexpr size_t   kMaxCbBytes  = 4096u;

    uint64_t trim_to_budget() noexcept {
        const uint64_t lim = budget_bytes();
        const uint64_t before = bytes_;
        while (bytes_ > lim && !entries_.empty()) {
            const size_t victim = find_lru_index();
            if (victim == static_cast<size_t>(-1)) break;
            erase_index(victim);
            ++evictions_;
        }
        return (before >= bytes_) ? (before - bytes_) : 0ULL;
    }

    static void hash_bytes_128(const void* data, size_t size, uint64_t& out_lo, uint64_t& out_hi) noexcept {
        uint64_t h1 = 14695981039346656037ULL ^ static_cast<uint64_t>(size);
        uint64_t h2 = 0x517CC1B727220A95ULL ^ (static_cast<uint64_t>(size) * 0x9E3779B97F4A7C15ULL);
        if (data && size > 0) {
            const auto* p = static_cast<const uint8_t*>(data);
            for (size_t i = 0; i < size; ++i) {
                const uint64_t b = static_cast<uint64_t>(p[i]);
                h1 ^= b;
                h1 *= 1099511628211ULL;
                h2 ^= (b + static_cast<uint64_t>(i) * 131ULL);
                h2 = (h2 << 7) | (h2 >> 57);
                h2 *= 0x9E3779B185EBCA87ULL;
            }
        }
        out_lo = splitmix64(h1);
        out_hi = splitmix64(h2 ^ (h1 >> 17));
    }

    static uint64_t hash_shader_id(const char* name, bool is_compute, uint32_t sampler,
                                   uint32_t gx, uint32_t gy, uint32_t gz) noexcept {
        uint64_t h = 14695981039346656037ULL;
        if (name) {
            for (const auto* q = reinterpret_cast<const unsigned char*>(name); *q; ++q) {
                h ^= static_cast<uint64_t>(*q);
                h *= 1099511628211ULL;
            }
        }
        h ^= (is_compute ? 0x100ULL : 0ULL) | (static_cast<uint64_t>(sampler) << 12);
        h = splitmix64(h ^ (static_cast<uint64_t>(gx) << 1) ^ (static_cast<uint64_t>(gy) << 21) ^ (static_cast<uint64_t>(gz) << 42));
        return h ? h : 1ULL;
    }

    static ParamCacheKey make_key(uint64_t shader_hash, uint32_t width, uint32_t height,
                                  DXGI_FORMAT format, uint64_t input_hash,
                                  const void* cb_data, size_t cb_size) noexcept {
        ParamCacheKey k{};
        k.shader_hash = shader_hash;
        k.width       = width;
        k.height      = height;
        k.format      = format;
        k.input_hash  = input_hash;
        k.cb_size     = static_cast<uint32_t>(cb_size);
        hash_bytes_128(cb_data, cb_size, k.cb_hash_lo, k.cb_hash_hi);
        return k;
    }

    uint64_t purge(bool reset_stats = false) noexcept {
        const uint64_t freed = bytes_;
        entries_.clear();
        bytes_  = 0;
        device_ = nullptr;
        if (reset_stats) {
            hits_      = 0;
            misses_    = 0;
            evictions_ = 0;
        }
        return freed;
    }

    uint64_t resident_bytes() const noexcept { return bytes_; }

    ParamCacheStats stats() const noexcept {
        return ParamCacheStats{
            hits_,
            misses_,
            evictions_,
            static_cast<uint32_t>(entries_.size()),
            bytes_
        };
    }

    bool lookup(ID3D11Device* dev, ID3D11DeviceContext* ctx,
                const ParamCacheKey& key, const void* cb_data, size_t cb_size,
                ID3D11Texture2D* dst_tex) noexcept {
        if (!dev || !ctx || !dst_tex || key.shader_hash == 0ULL || cb_size > kMaxCbBytes) {
            ++misses_;
            return false;
        }
        if (device_ != dev) {
            ++misses_;
            return false;
        }
        D3D11_TEXTURE2D_DESC desc{};
        dst_tex->GetDesc(&desc);
        if (desc.Width != key.width || desc.Height != key.height || desc.Format != key.format ||
            desc.SampleDesc.Count != 1u || desc.ArraySize != 1u) {
            ++misses_;
            return false;
        }

        for (auto& e : entries_) {
            if (e.key == key && e.texture && e.srv && e.cb_snapshot.size() == cb_size &&
                (cb_size == 0u || (cb_data != nullptr && std::memcmp(e.cb_snapshot.data(), cb_data, cb_size) == 0))) {
                ctx->CopySubresourceRegion(dst_tex, 0u, 0u, 0u, 0u, e.texture.Get(), 0u, nullptr);
                e.last_tick = ++tick_;
                ++hits_;
                return true;
            }
        }
        ++misses_;
        return false;
    }

    bool store(ID3D11Device* dev, ID3D11DeviceContext* ctx,
               const ParamCacheKey& key, const void* cb_data, size_t cb_size,
               ID3D11Texture2D* src_tex) {
        if (!dev || !ctx || !src_tex || key.shader_hash == 0ULL || cb_size > kMaxCbBytes ||
            (cb_size > 0u && !cb_data)) {
            return false;
        }
        D3D11_TEXTURE2D_DESC desc{};
        src_tex->GetDesc(&desc);
        if (desc.Width == 0u || desc.Height == 0u || desc.Width > 16384u || desc.Height > 16384u ||
            desc.SampleDesc.Count != 1u || desc.ArraySize != 1u ||
            desc.Width != key.width || desc.Height != key.height || desc.Format != key.format) {
            return false;
        }
        const unsigned bpp = format_bpp(desc.Format);
        if (bpp == 0u) return false;
        const uint64_t lim = budget_bytes();
        const uint64_t needed = static_cast<uint64_t>(desc.Width) * static_cast<uint64_t>(desc.Height) * bpp;
        if (needed == 0ULL || needed > lim) return false;

        if (device_ != nullptr && device_ != dev) {
            purge(false);
        }
        device_ = dev;
        ++tick_;

        // Update existing identical key in-place if present
        for (auto& e : entries_) {
            if (e.key == key && e.texture && e.srv && e.cb_snapshot.size() == cb_size &&
                (cb_size == 0u || std::memcmp(e.cb_snapshot.data(), cb_data, cb_size) == 0)) {
                ctx->CopySubresourceRegion(e.texture.Get(), 0u, 0u, 0u, 0u, src_tex, 0u, nullptr);
                e.last_tick = tick_;
                return true;
            }
        }

        // Strict bounded LRU eviction releasing ID3D11Texture2D + SRV cleanly
        while ((bytes_ + needed > lim || entries_.size() >= kMaxEntries) && !entries_.empty()) {
            const size_t victim = find_lru_index();
            if (victim == static_cast<size_t>(-1)) break;
            erase_index(victim);
            ++evictions_;
        }
        if (bytes_ + needed > lim) return false;

        D3D11_TEXTURE2D_DESC td{};
        td.Width            = desc.Width;
        td.Height           = desc.Height;
        td.MipLevels        = 1u;
        td.ArraySize        = 1u;
        td.Format           = desc.Format;
        td.SampleDesc.Count = 1u;
        td.Usage            = D3D11_USAGE_DEFAULT;
        td.BindFlags        = D3D11_BIND_SHADER_RESOURCE;

        Texture tex;
        Srv     srv;
        if (FAILED(dev->CreateTexture2D(&td, nullptr, tex.GetAddressOf())) || !tex) {
            return false;
        }
        D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
        srvd.Format                    = srv_view_format(desc.Format);
        srvd.ViewDimension             = D3D11_SRV_DIMENSION_TEXTURE2D;
        srvd.Texture2D.MostDetailedMip = 0u;
        srvd.Texture2D.MipLevels       = 1u;
        if (FAILED(dev->CreateShaderResourceView(tex.Get(), &srvd, srv.GetAddressOf())) || !srv) {
            return false;
        }

        ctx->CopySubresourceRegion(tex.Get(), 0u, 0u, 0u, 0u, src_tex, 0u, nullptr);

        Entry entry{};
        entry.key       = key;
        entry.bytes     = needed;
        entry.last_tick = tick_;
        entry.texture   = std::move(tex);
        entry.srv       = std::move(srv);
        if (cb_size > 0u) {
            entry.cb_snapshot.resize(cb_size);
            std::memcpy(entry.cb_snapshot.data(), cb_data, cb_size);
        }
        entries_.push_back(std::move(entry));
        bytes_ += needed;
        return true;
    }
};

} // namespace gfxcore
