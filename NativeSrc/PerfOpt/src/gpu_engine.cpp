#include "gpu_engine.hpp"
#include "../../PublicSDK/frame_graph.hpp"
#include "../../PublicSDK/d3d11_state_guard.hpp"
#include "telemetry_hub.hpp"
#include "memory_governor.hpp"

#include "sopt_blur_h_dxbc.hpp"
#include "sopt_blur_v_dxbc.hpp"
#include "sopt_kawase_down_dxbc.hpp"
#include "sopt_kawase_up_dxbc.hpp"
#include "sopt_glow_extract_dxbc.hpp"
#include "sopt_glow_compose_dxbc.hpp"
#include "sopt_jfa_seed_dxbc.hpp"
#include "sopt_jfa_step_dxbc.hpp"
#include "sopt_jfa_compose_dxbc.hpp"
#include "sopt_resize_dxbc.hpp"
#include "sopt_anime4k_dxbc.hpp"
#include "sopt_cas_dxbc.hpp"
#include "sopt_oklab_key_dxbc.hpp"
#include "sopt_matte_refine_dxbc.hpp"
#include "sopt_noise_grain_dxbc.hpp"
#include "sopt_reduce_stats_dxbc.hpp"

namespace sopt {

using Microsoft::WRL::ComPtr;

namespace {

struct alignas(16) CBBlur {
    uint32_t dst_w;
    uint32_t dst_h;
    uint32_t src_w;
    uint32_t src_h;
    float    radius;
    float    sigma;
    float    aniso_x;
    float    aniso_y;
    uint32_t keep_alpha;
    uint32_t pad0;
    uint32_t pad1;
    uint32_t pad2;
};
static_assert(sizeof(CBBlur) == 48 && sizeof(CBBlur) % 16 == 0);

struct alignas(16) CBGlow {
    uint32_t dst_w;
    uint32_t dst_h;
    uint32_t src_w;
    uint32_t src_h;
    float    threshold;
    float    soft_knee;
    float    intensity;
    float    scatter;
    uint32_t blend_mode;
    float    aniso_x;
    float    aniso_y;
    float    pad0;
    float    tint[4];
};
static_assert(sizeof(CBGlow) == 64 && sizeof(CBGlow) % 16 == 0);

struct alignas(16) CBJfaOutline {
    uint32_t width;
    uint32_t height;
    uint32_t step;
    float    alpha_thresh;
    float    outline_width;
    float    shadow_off_x;
    float    shadow_off_y;
    float    shadow_blur;
    float    outline_color[4];
    float    shadow_color[4];
};
static_assert(sizeof(CBJfaOutline) == 64 && sizeof(CBJfaOutline) % 16 == 0);

struct alignas(16) CBResizeAnime4K {
    uint32_t width;
    uint32_t height;
    uint32_t filter_mode;
    float    scale;
    float    a4k_strength;
    float    line_thin;
    float    anti_ring;
    float    pad0;
};
static_assert(sizeof(CBResizeAnime4K) == 32 && sizeof(CBResizeAnime4K) % 16 == 0);

struct alignas(16) CBOklabKey {
    uint32_t width;
    uint32_t height;
    uint32_t view_matte;
    float    tolerance;
    float    softness;
    float    despill;
    float    feather;
    float    choke;
    float    key_rgb[4];
};
static_assert(sizeof(CBOklabKey) == 48 && sizeof(CBOklabKey) % 16 == 0);

struct alignas(16) CBNoiseGrain {
    uint32_t width;
    uint32_t height;
    uint32_t mode;
    uint32_t octaves;
    float    strength;
    float    scale;
    float    time_phase;
    float    chroma;
    uint32_t seed;
    uint32_t frame;
    uint32_t kind;
    uint32_t output;
    float    phase_x;
    float    phase_y;
    float    roughness;
    float    stretch;
    float    offset_x;
    float    offset_y;
    float    contrast;
    float    threshold;
    float    softness;
    uint32_t invert;
    float    pad[2];
};
static_assert(sizeof(CBNoiseGrain) == 96);

struct alignas(16) CBReduceStats {
    uint32_t width;
    uint32_t height;
    float    alpha_thresh;
    uint32_t pad0;
};
static_assert(sizeof(CBReduceStats) == 16 && sizeof(CBReduceStats) % 16 == 0);

uint32_t highest_pow2_le(uint32_t v) noexcept {
    if (v <= 1u) return 1u;
    uint32_t p = 1u;
    while ((p << 1u) <= v && (p << 1u) != 0u) {
        p <<= 1u;
    }
    return p;
}

const char* op_metric_name(OptOp op) noexcept {
    switch (op) {
        case OptOp::FastBlur:      return "PerfOpt::FastBlur";
        case OptOp::FastGlow:      return "PerfOpt::FastGlow";
        case OptOp::FastOutline:   return "PerfOpt::FastOutline";
        case OptOp::ResizeAnime4K: return "PerfOpt::Anime4K";
        case OptOp::OklabKey:      return "PerfOpt::OklabKey";
        case OptOp::NoiseGrain:    return "PerfOpt::NoiseGrain";
        case OptOp::ReduceStats:   return "PerfOpt::ReduceStats";
        default:                   return "PerfOpt::Dispatch";
    }
}

}

uint64_t OptGpuEngine::pool_used_bytes() const {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    return m_vram_used_bytes;
}

uint64_t OptGpuEngine::transient_ring_hits() const {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    return m_transient_hits;
}

uint64_t OptGpuEngine::transient_ring_creates() const {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    return m_transient_creates;
}

double OptGpuEngine::last_gpu_ms() const {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    return m_last_gpu_ms;
}

GpuStatsResult OptGpuEngine::last_stats() const {
    std::lock_guard<std::mutex> lk(m_stats_mtx);
    return m_last_stats;
}

uint64_t OptGpuEngine::clear_pool_locked() {
    uint64_t freed = 0;
    auto it = m_pool.begin();
    while (it != m_pool.end()) {
        if (!(*it)->in_use) {
            freed += (*it)->bytes;
            m_vram_used_bytes = (m_vram_used_bytes >= (*it)->bytes) ? (m_vram_used_bytes - (*it)->bytes) : 0;
            it = m_pool.erase(it);
        } else {
            ++it;
        }
    }

    auto bit = m_transient_ring.begin();
    while (bit != m_transient_ring.end()) {
        auto sit = bit->slots.begin();
        while (sit != bit->slots.end()) {
            if (!(*sit)->in_use) {
                freed += (*sit)->bytes;
                m_vram_used_bytes = (m_vram_used_bytes >= (*sit)->bytes) ? (m_vram_used_bytes - (*sit)->bytes) : 0;
                sit = bit->slots.erase(sit);
            } else {
                ++sit;
            }
        }
        if (bit->slots.empty()) {
            bit = m_transient_ring.erase(bit);
        } else {
            if (bit->cursor >= bit->slots.size()) bit->cursor = 0;
            ++bit;
        }
    }

    if (freed > 0) {
        m_pending_flush.store(true, std::memory_order_release);
    }
    return freed;
}

uint64_t OptGpuEngine::trim_cold_lru(uint64_t min_idle_ms) {
    const uint64_t now_ms = GetTickCount64();
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    uint64_t freed = 0;
    auto it = m_pool.begin();
    while (it != m_pool.end()) {
        if (!(*it)->in_use && (now_ms >= (*it)->last_ms) && (now_ms - (*it)->last_ms) >= min_idle_ms) {
            freed += (*it)->bytes;
            m_vram_used_bytes = (m_vram_used_bytes >= (*it)->bytes) ? (m_vram_used_bytes - (*it)->bytes) : 0;
            it = m_pool.erase(it);
        } else {
            ++it;
        }
    }

    auto bit = m_transient_ring.begin();
    while (bit != m_transient_ring.end()) {
        auto sit = bit->slots.begin();
        while (sit != bit->slots.end()) {
            if (!(*sit)->in_use && (now_ms >= (*sit)->last_ms) && (now_ms - (*sit)->last_ms) >= min_idle_ms) {
                freed += (*sit)->bytes;
                m_vram_used_bytes = (m_vram_used_bytes >= (*sit)->bytes) ? (m_vram_used_bytes - (*sit)->bytes) : 0;
                sit = bit->slots.erase(sit);
            } else {
                ++sit;
            }
        }
        if (bit->slots.empty()) {
            bit = m_transient_ring.erase(bit);
        } else {
            if (bit->cursor >= bit->slots.size()) bit->cursor = 0;
            ++bit;
        }
    }

    if (freed > 0) {
        m_pending_flush.store(true, std::memory_order_release);
    }
    return freed;
}

uint64_t OptGpuEngine::request_purge() {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    uint64_t freed = clear_pool_locked();
    m_pending_flush.store(true, std::memory_order_release);
    return freed;
}

void OptGpuEngine::release_device_resources_locked() {
    m_gpu_timer.reset();
    m_transient_ring.clear();
    m_pool.clear();
    m_vram_used_bytes = 0;

    m_stats_uav.Reset();
    m_stats_buf.Reset();
    m_stats_staging.Reset();

    m_cs_blur_h.Reset();
    m_cs_blur_v.Reset();
    m_cs_kawase_down.Reset();
    m_cs_kawase_up.Reset();
    m_cs_glow_extract.Reset();
    m_cs_glow_compose.Reset();
    m_cs_jfa_seed.Reset();
    m_cs_jfa_step.Reset();
    m_cs_jfa_compose.Reset();
    m_cs_resize.Reset();
    m_cs_anime4k.Reset();
    m_cs_cas.Reset();
    m_cs_oklab_key.Reset();
    m_cs_matte_refine.Reset();
    m_cs_noise_grain.Reset();
    m_cs_reduce_stats.Reset();

    m_samp_linear_clamp.Reset();
    m_cb_dynamic.Reset();
    m_device.Reset();
}

void OptGpuEngine::shutdown() {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    release_device_resources_locked();
}

bool OptGpuEngine::ensure_device_locked(ID3D11Device* dev) {
    if (!dev) return false;

    if (m_device.Get() == dev && m_cb_dynamic && m_cs_reduce_stats && m_stats_uav) {
        if (FAILED(dev->GetDeviceRemovedReason())) {
            log_warn(L"PerfOpt: D3D11 device removed detected; releasing GPU pool");
            release_device_resources_locked();
            return false;
        }
        return true;
    }

    release_device_resources_locked();
    if (FAILED(dev->GetDeviceRemovedReason())) {
        return false;
    }

    m_device = dev;

    if (g_mem_gov) {
        g_mem_gov->bind_d3d_device(dev);
    }

    D3D11_BUFFER_DESC cbd{};
    cbd.ByteWidth      = kDynamicCbBytes;
    cbd.Usage          = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags      = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(dev->CreateBuffer(&cbd, nullptr, m_cb_dynamic.GetAddressOf()))) {
        release_device_resources_locked();
        return false;
    }

    D3D11_SAMPLER_DESC sd{};
    sd.Filter         = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU       = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.AddressV       = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.AddressW       = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sd.MinLOD         = 0.0f;
    sd.MaxLOD         = D3D11_FLOAT32_MAX;
    if (FAILED(dev->CreateSamplerState(&sd, m_samp_linear_clamp.GetAddressOf()))) {
        release_device_resources_locked();
        return false;
    }

    D3D11_BUFFER_DESC sbd{};
    sbd.ByteWidth           = kStatsBufBytes;
    sbd.Usage               = D3D11_USAGE_DEFAULT;
    sbd.BindFlags           = D3D11_BIND_UNORDERED_ACCESS;
    sbd.MiscFlags           = D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
    if (FAILED(dev->CreateBuffer(&sbd, nullptr, m_stats_buf.GetAddressOf()))) {
        release_device_resources_locked();
        return false;
    }

    D3D11_UNORDERED_ACCESS_VIEW_DESC uavd{};
    uavd.Format              = DXGI_FORMAT_R32_TYPELESS;
    uavd.ViewDimension       = D3D11_UAV_DIMENSION_BUFFER;
    uavd.Buffer.FirstElement = 0;
    uavd.Buffer.NumElements  = kStatsBufBytes / 4u;
    uavd.Buffer.Flags        = D3D11_BUFFER_UAV_FLAG_RAW;
    if (FAILED(dev->CreateUnorderedAccessView(m_stats_buf.Get(), &uavd, m_stats_uav.GetAddressOf()))) {
        release_device_resources_locked();
        return false;
    }

    D3D11_BUFFER_DESC stg{};
    stg.ByteWidth      = kStatsBufBytes;
    stg.Usage          = D3D11_USAGE_STAGING;
    stg.BindFlags      = 0;
    stg.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    stg.MiscFlags      = 0;
    if (FAILED(dev->CreateBuffer(&stg, nullptr, m_stats_staging.GetAddressOf()))) {
        release_device_resources_locked();
        return false;
    }

    auto make_cs = [&](const unsigned char* bc, size_t sz, ComPtr<ID3D11ComputeShader>& out) -> bool {
        return SUCCEEDED(dev->CreateComputeShader(bc, sz, nullptr, out.GetAddressOf()));
    };

    bool ok =
        make_cs(g_sopt_blur_h_dxbc,       sizeof(g_sopt_blur_h_dxbc),       m_cs_blur_h) &&
        make_cs(g_sopt_blur_v_dxbc,       sizeof(g_sopt_blur_v_dxbc),       m_cs_blur_v) &&
        make_cs(g_sopt_kawase_down_dxbc,  sizeof(g_sopt_kawase_down_dxbc),  m_cs_kawase_down) &&
        make_cs(g_sopt_kawase_up_dxbc,    sizeof(g_sopt_kawase_up_dxbc),    m_cs_kawase_up) &&
        make_cs(g_sopt_glow_extract_dxbc, sizeof(g_sopt_glow_extract_dxbc), m_cs_glow_extract) &&
        make_cs(g_sopt_glow_compose_dxbc, sizeof(g_sopt_glow_compose_dxbc), m_cs_glow_compose) &&
        make_cs(g_sopt_jfa_seed_dxbc,     sizeof(g_sopt_jfa_seed_dxbc),     m_cs_jfa_seed) &&
        make_cs(g_sopt_jfa_step_dxbc,     sizeof(g_sopt_jfa_step_dxbc),     m_cs_jfa_step) &&
        make_cs(g_sopt_jfa_compose_dxbc,  sizeof(g_sopt_jfa_compose_dxbc),  m_cs_jfa_compose) &&
        make_cs(g_sopt_resize_dxbc,       sizeof(g_sopt_resize_dxbc),       m_cs_resize) &&
        make_cs(g_sopt_anime4k_dxbc,      sizeof(g_sopt_anime4k_dxbc),      m_cs_anime4k) &&
        make_cs(g_sopt_cas_dxbc,          sizeof(g_sopt_cas_dxbc),          m_cs_cas) &&
        make_cs(g_sopt_oklab_key_dxbc,    sizeof(g_sopt_oklab_key_dxbc),    m_cs_oklab_key) &&
        make_cs(g_sopt_matte_refine_dxbc, sizeof(g_sopt_matte_refine_dxbc), m_cs_matte_refine) &&
        make_cs(g_sopt_noise_grain_dxbc,  sizeof(g_sopt_noise_grain_dxbc),  m_cs_noise_grain) &&
        make_cs(g_sopt_reduce_stats_dxbc, sizeof(g_sopt_reduce_stats_dxbc), m_cs_reduce_stats);

    if (!ok) {
        log_error(L"PerfOpt: failed to create one or more precompiled DXBC compute shaders");
        release_device_resources_locked();
        return false;
    }

    m_gpu_timer.init(dev);
    return true;
}

bool OptGpuEngine::create_tex2d_srv_uav(
    ID3D11Device* dev, uint32_t w, uint32_t h, DXGI_FORMAT fmt,
    ComPtr<ID3D11Texture2D>& out_tex,
    ComPtr<ID3D11ShaderResourceView>& out_srv,
    ComPtr<ID3D11UnorderedAccessView>& out_uav) {
    if (!dev || w == 0 || h == 0 || w > kMaxTextureDim || h > kMaxTextureDim) return false;
    uint64_t pixels = 0;
    if (!checked_mul_u64(w, h, pixels) || pixels > kMaxTexturePixels) return false;

    D3D11_TEXTURE2D_DESC td{};
    td.Width              = w;
    td.Height             = h;
    td.MipLevels          = 1;
    td.ArraySize          = 1;
    td.Format             = fmt;
    td.SampleDesc.Count   = 1;
    td.SampleDesc.Quality = 0;
    td.Usage              = D3D11_USAGE_DEFAULT;
    td.BindFlags          = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;

    if (FAILED(dev->CreateTexture2D(&td, nullptr, out_tex.GetAddressOf()))) return false;
    if (FAILED(dev->CreateShaderResourceView(out_tex.Get(), nullptr, out_srv.GetAddressOf()))) return false;
    if (FAILED(dev->CreateUnorderedAccessView(out_tex.Get(), nullptr, out_uav.GetAddressOf()))) return false;
    return true;
}

uint64_t OptGpuEngine::evict_to_budget_locked(uint64_t incoming_bytes) {
    uint64_t freed = 0;
    const uint64_t vram_cap = static_cast<uint64_t>(get_perfopt_vram_budget_mb()) * 1024ULL * 1024ULL;
    while (m_vram_used_bytes + incoming_bytes > vram_cap) {
        bool     from_ring   = false;
        size_t   victim_b    = static_cast<size_t>(-1);
        size_t   victim_s    = static_cast<size_t>(-1);
        uint64_t oldest_tick = (std::numeric_limits<uint64_t>::max)();

        for (size_t i = 0; i < m_pool.size(); ++i) {
            if (!m_pool[i]->in_use && m_pool[i]->last_tick < oldest_tick) {
                oldest_tick = m_pool[i]->last_tick;
                from_ring   = false;
                victim_s    = i;
            }
        }
        for (size_t bi = 0; bi < m_transient_ring.size(); ++bi) {
            auto& slots = m_transient_ring[bi].slots;
            for (size_t si = 0; si < slots.size(); ++si) {
                if (!slots[si]->in_use && slots[si]->last_tick < oldest_tick) {
                    oldest_tick = slots[si]->last_tick;
                    from_ring   = true;
                    victim_b    = bi;
                    victim_s    = si;
                }
            }
        }

        if (victim_s == static_cast<size_t>(-1)) break;

        if (!from_ring) {
            uint64_t b = m_pool[victim_s]->bytes;
            m_vram_used_bytes = (m_vram_used_bytes >= b) ? (m_vram_used_bytes - b) : 0;
            freed += b;
            m_pool.erase(m_pool.begin() + static_cast<ptrdiff_t>(victim_s));
        } else {
            auto& bucket = m_transient_ring[victim_b];
            uint64_t b = bucket.slots[victim_s]->bytes;
            m_vram_used_bytes = (m_vram_used_bytes >= b) ? (m_vram_used_bytes - b) : 0;
            freed += b;
            bucket.slots.erase(bucket.slots.begin() + static_cast<ptrdiff_t>(victim_s));
            if (bucket.slots.empty()) {
                m_transient_ring.erase(m_transient_ring.begin() + static_cast<ptrdiff_t>(victim_b));
            } else if (bucket.cursor >= bucket.slots.size()) {
                bucket.cursor = 0;
            }
        }
    }
    return freed;
}

OptGpuEngine::ScopedTex OptGpuEngine::acquire_transient_ring_tex_locked(uint32_t w, uint32_t h, DXGI_FORMAT fmt) {
    ++m_tick;
    const uint64_t now_ms = GetTickCount64();

    TransientRingBucket* bucket = nullptr;
    for (auto& b : m_transient_ring) {
        if (b.width == w && b.height == h && b.format == fmt) {
            bucket = &b;
            break;
        }
    }

    if (bucket && !bucket->slots.empty()) {
        const size_t n = bucket->slots.size();
        for (size_t probe = 0; probe < n; ++probe) {
            const size_t idx = (bucket->cursor + probe) % n;
            PoolTexture* pt = bucket->slots[idx].get();
            if (!pt->in_use) {
                pt->in_use     = true;
                pt->last_tick  = m_tick;
                pt->last_ms    = now_ms;
                bucket->cursor = (idx + 1u) % n;
                ++m_transient_hits;
                return ScopedTex(pt);
            }
        }
    }

    if (bucket && bucket->slots.size() >= kMaxTransientSlotsPerKey) {
        return acquire_tex_locked(w, h, fmt);
    }

    uint64_t pixels = 0;
    uint64_t bytes  = 0;
    if (!checked_mul_u64(w, h, pixels) || pixels > kMaxTexturePixels ||
        !checked_mul_u64(pixels, bytes_per_pixel(fmt), bytes)) {
        return ScopedTex();
    }

    uint64_t evicted = evict_to_budget_locked(bytes);
    if (evicted >= MemoryGovernor::kMeaningfulTrimMin) {
        m_pending_flush.store(true, std::memory_order_release);
    }

    // Re-find bucket because evict_to_budget_locked could erase empty buckets
    bucket = nullptr;
    for (auto& b : m_transient_ring) {
        if (b.width == w && b.height == h && b.format == fmt) {
            bucket = &b;
            break;
        }
    }
    if (!bucket) {
        m_transient_ring.push_back(TransientRingBucket{ w, h, fmt, 0, {} });
        bucket = &m_transient_ring.back();
    }

    auto entry = std::make_unique<PoolTexture>();
    if (!create_tex2d_srv_uav(m_device.Get(), w, h, fmt, entry->tex, entry->srv, entry->uav)) {
        return ScopedTex();
    }
    entry->width     = w;
    entry->height    = h;
    entry->format    = fmt;
    entry->bytes     = bytes;
    entry->last_tick = m_tick;
    entry->last_ms   = now_ms;
    entry->in_use    = true;

    m_vram_used_bytes += bytes;
    ++m_transient_creates;
    PoolTexture* raw = entry.get();
    bucket->slots.push_back(std::move(entry));
    bucket->cursor = bucket->slots.size() % (std::max)(bucket->slots.size(), size_t(1));
    return ScopedTex(raw);
}

OptGpuEngine::ScopedTex OptGpuEngine::acquire_tex_locked(uint32_t w, uint32_t h, DXGI_FORMAT fmt) {
    ++m_tick;
    const uint64_t now_ms = GetTickCount64();

    for (auto& pt : m_pool) {
        if (!pt->in_use && pt->width == w && pt->height == h && pt->format == fmt) {
            pt->in_use    = true;
            pt->last_tick = m_tick;
            pt->last_ms   = now_ms;
            return ScopedTex(pt.get());
        }
    }

    uint64_t pixels = 0;
    uint64_t bytes  = 0;
    if (!checked_mul_u64(w, h, pixels) || pixels > kMaxTexturePixels ||
        !checked_mul_u64(pixels, bytes_per_pixel(fmt), bytes)) {
        return ScopedTex();
    }

    uint64_t evicted = evict_to_budget_locked(bytes);
    if (evicted >= MemoryGovernor::kMeaningfulTrimMin) {
        m_pending_flush.store(true, std::memory_order_release);
    }

    auto entry = std::make_unique<PoolTexture>();
    if (!create_tex2d_srv_uav(m_device.Get(), w, h, fmt, entry->tex, entry->srv, entry->uav)) {
        return ScopedTex();
    }
    entry->width     = w;
    entry->height    = h;
    entry->format    = fmt;
    entry->bytes     = bytes;
    entry->last_tick = m_tick;
    entry->last_ms   = now_ms;
    entry->in_use    = true;

    m_vram_used_bytes += bytes;
    PoolTexture* raw = entry.get();
    m_pool.push_back(std::move(entry));
    return ScopedTex(raw);
}

bool OptGpuEngine::upload_cb_locked(ID3D11DeviceContext* ctx, const void* data, size_t size_bytes) {
    if (!ctx || !m_cb_dynamic || !data || size_bytes == 0 || size_bytes > kDynamicCbBytes) return false;
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(m_cb_dynamic.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
        return false;
    }
    std::memcpy(mapped.pData, data, size_bytes);
    ctx->Unmap(m_cb_dynamic.Get(), 0);
    return true;
}

bool OptGpuEngine::dispatch_cs_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ComputeShader* cs,
    const void* cb_data, size_t cb_size,
    ID3D11ShaderResourceView* const* srvs, UINT num_srvs,
    ID3D11UnorderedAccessView* const* uavs, UINT num_uavs,
    uint32_t width, uint32_t height,
    bool bind_sampler, uint32_t group_x, uint32_t group_y) {
    if (!ctx || !cs || width == 0 || height == 0) return false;

    guard.unbind_compute_io();

    if (cb_data && cb_size > 0) {
        if (!upload_cb_locked(ctx, cb_data, cb_size)) return false;
        ID3D11Buffer* cbs[1] = { m_cb_dynamic.Get() };
        ctx->CSSetConstantBuffers(0, 1, cbs);
    }

    if (bind_sampler) {
        ID3D11SamplerState* samps[1] = { m_samp_linear_clamp.Get() };
        ctx->CSSetSamplers(0, 1, samps);
    }

    if (srvs && num_srvs > 0) {
        ctx->CSSetShaderResources(0, num_srvs, srvs);
    }
    if (uavs && num_uavs > 0) {
        ctx->CSSetUnorderedAccessViews(0, num_uavs, uavs, nullptr);
    }

    ctx->CSSetShader(cs, nullptr, 0);
    ctx->Dispatch(div_ceil_u32(width, group_x), div_ceil_u32(height, group_y), 1u);
    ++m_frame_dispatches;
    guard.unbind_compute_io();
    return true;
}

bool OptGpuEngine::run_fast_blur_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
    uint32_t w, uint32_t h, const FastBlurParams& p) {

    const float radius = clamp_f(p.radius, 0.0f, 500.0f);
    const float aspect = clamp_f(p.aspect, -1.0f, 1.0f);
    const float rx = (aspect >= 0.0f) ? radius : radius * (1.0f + aspect);
    const float ry = (aspect <= 0.0f) ? radius : radius * (1.0f - aspect);

    const bool use_kawase = (p.quality == 2) || (p.quality == 0 && radius > 24.0f && w >= 16 && h >= 16);

    if (!use_kawase) {
        const float eff_rx = p.legacy_radius ? (std::min)(rx, 24.0f) : rx;
        const float eff_ry = p.legacy_radius ? (std::min)(ry, 24.0f) : ry;
        ScopedTex mid = acquire_tex_locked(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT);
        if (!mid) return false;

        CBBlur cbh{};
        cbh.dst_w      = w;
        cbh.dst_h      = h;
        cbh.src_w      = w;
        cbh.src_h      = h;
        cbh.radius     = eff_rx;
        cbh.sigma      = (std::max)(eff_rx * 0.45f, 0.001f);
        cbh.aniso_x    = 1.0f;
        cbh.aniso_y    = 1.0f;
        cbh.keep_alpha = 0u;
        ID3D11ShaderResourceView*  srvs_h[2] = { src_srv, src_srv };
        ID3D11UnorderedAccessView* uavs_h[1] = { mid->uav.Get() };
        if (!dispatch_cs_locked(ctx, guard, m_cs_blur_h.Get(), &cbh, sizeof(cbh), srvs_h, 2, uavs_h, 1, w, h, true, 32, 8)) return false;

        CBBlur cbv{};
        cbv.dst_w      = w;
        cbv.dst_h      = h;
        cbv.src_w      = w;
        cbv.src_h      = h;
        cbv.radius     = eff_ry;
        cbv.sigma      = (std::max)(eff_ry * 0.45f, 0.001f);
        cbv.aniso_x    = 1.0f;
        cbv.aniso_y    = 1.0f;
        cbv.keep_alpha = p.keep_alpha ? 1u : 0u;
        ID3D11ShaderResourceView*  srvs_v[2] = { mid->srv.Get(), p.keep_alpha ? src_srv : nullptr };
        ID3D11UnorderedAccessView* uavs_v[1] = { dst_uav };
        return dispatch_cs_locked(ctx, guard, m_cs_blur_v.Get(), &cbv, sizeof(cbv), srvs_v, 2, uavs_v, 1, w, h, true, 8, 32);
    }

    const int levels = clamp_i(static_cast<int>(std::floor(std::log2((std::max)(radius, 2.0f)))) - 1, 1, 6);
    const float aniso_x = (aspect >= 0.0f) ? 1.0f : (std::max)(1.0f + aspect, 0.05f);
    const float aniso_y = (aspect <= 0.0f) ? 1.0f : (std::max)(1.0f - aspect, 0.05f);
    const float spread  = clamp_f(radius / static_cast<float>(1u << (levels + 1)), 0.5f, 4.0f);

    std::vector<ScopedTex> mips;
    mips.reserve(static_cast<size_t>(levels));

    uint32_t cur_w = w;
    uint32_t cur_h = h;
    ID3D11ShaderResourceView* cur_srv = src_srv;

    for (int i = 0; i < levels; ++i) {
        uint32_t next_w = (std::max)(cur_w >> 1u, 1u);
        uint32_t next_h = (std::max)(cur_h >> 1u, 1u);
        ScopedTex dst_mip = acquire_tex_locked(next_w, next_h, DXGI_FORMAT_R16G16B16A16_FLOAT);
        if (!dst_mip) return false;

        CBBlur cbd{};
        cbd.dst_w      = next_w;
        cbd.dst_h      = next_h;
        cbd.src_w      = cur_w;
        cbd.src_h      = cur_h;
        cbd.radius     = spread;
        cbd.sigma      = 1.0f;
        cbd.aniso_x    = aniso_x;
        cbd.aniso_y    = aniso_y;
        cbd.keep_alpha = 0u;
        ID3D11ShaderResourceView*  srvs[2] = { cur_srv, src_srv };
        ID3D11UnorderedAccessView* uavs[1] = { dst_mip->uav.Get() };
        if (!dispatch_cs_locked(ctx, guard, m_cs_kawase_down.Get(), &cbd, sizeof(cbd), srvs, 2, uavs, 1, next_w, next_h, true)) return false;

        cur_srv = dst_mip->srv.Get();
        cur_w   = next_w;
        cur_h   = next_h;
        mips.push_back(std::move(dst_mip));
    }

    for (int i = levels - 1; i >= 0; --i) {
        const bool is_final = (i == 0);
        uint32_t dst_w = is_final ? w : mips[static_cast<size_t>(i - 1)]->width;
        uint32_t dst_h = is_final ? h : mips[static_cast<size_t>(i - 1)]->height;

        ScopedTex up_tmp;
        ID3D11UnorderedAccessView* target_uav = dst_uav;
        if (!is_final) {
            up_tmp = acquire_tex_locked(dst_w, dst_h, DXGI_FORMAT_R16G16B16A16_FLOAT);
            if (!up_tmp) return false;
            target_uav = up_tmp->uav.Get();
        }

        CBBlur cbu{};
        cbu.dst_w      = dst_w;
        cbu.dst_h      = dst_h;
        cbu.src_w      = cur_w;
        cbu.src_h      = cur_h;
        cbu.radius     = spread;
        cbu.sigma      = 1.0f;
        cbu.aniso_x    = aniso_x;
        cbu.aniso_y    = aniso_y;
        cbu.keep_alpha = (is_final && p.keep_alpha) ? 1u : 0u;
        ID3D11ShaderResourceView*  srvs[2] = { cur_srv, cbu.keep_alpha ? src_srv : nullptr };
        ID3D11UnorderedAccessView* uavs[1] = { target_uav };
        if (!dispatch_cs_locked(ctx, guard, m_cs_kawase_up.Get(), &cbu, sizeof(cbu), srvs, 2, uavs, 1, dst_w, dst_h, true)) return false;

        if (!is_final) {
            cur_srv = up_tmp->srv.Get();
            cur_w   = dst_w;
            cur_h   = dst_h;
            mips[static_cast<size_t>(i - 1)] = std::move(up_tmp);
        }
    }

    return true;
}

bool OptGpuEngine::run_fast_glow_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
    uint32_t w, uint32_t h, const FastGlowParams& p) {

    const float radius  = clamp_f(p.radius, 1.0f, 200.0f);
    // Fractional octaves fade in just the last coarse layer. At each
    // boundary its contribution starts at zero, keeping DC gain unchanged.
    const float octave = std::log2(radius);
    const int levels = p.legacy_radius ? clamp_i(int(std::floor(octave)), 2, 6)
                                         : clamp_i(int(std::ceil(octave)), 2, 8);
    const float fraction = p.legacy_radius ? 1.0f :
        clamp_f((octave - float(levels - 1)) / (levels == 2 ? 2.0f : 1.0f)
                + (levels == 2 ? 0.5f : 0.0f), 0.0f, 1.0f);
    const float anamo   = clamp_f(p.anamorphic, -1.0f, 1.0f);
    const float aniso_x = (anamo >= 0.0f) ? (1.0f + anamo * 2.0f) : (std::max)(1.0f + anamo * 0.85f, 0.15f);
    const float aniso_y = (anamo <= 0.0f) ? (1.0f - anamo * 2.0f) : (std::max)(1.0f - anamo * 0.85f, 0.15f);

    std::vector<ScopedTex> mips;
    mips.reserve(static_cast<size_t>(levels));

    // Level 0: Half-res Karis anti-firefly soft-knee bright-pass extraction
    uint32_t w0 = (std::max)(w >> 1u, 1u);
    uint32_t h0 = (std::max)(h >> 1u, 1u);
    ScopedTex mip0 = acquire_tex_locked(w0, h0, DXGI_FORMAT_R16G16B16A16_FLOAT);
    if (!mip0) return false;

    CBGlow cb_ext{};
    cb_ext.dst_w      = w0;
    cb_ext.dst_h      = h0;
    cb_ext.src_w      = w;
    cb_ext.src_h      = h;
    cb_ext.threshold  = clamp_f(p.threshold, 0.0f, 65000.0f);
    cb_ext.soft_knee  = clamp_f(p.soft_knee, 0.01f, 2.0f);
    cb_ext.intensity  = clamp_f(p.intensity, 0.0f, 16.0f);
    cb_ext.scatter    = 0.72f;
    cb_ext.blend_mode = 0u;
    cb_ext.aniso_x    = aniso_x;
    cb_ext.aniso_y    = aniso_y;
    cb_ext.tint[0]    = clamp_f(p.tint_r, 0.0f, 16.0f);
    cb_ext.tint[1]    = clamp_f(p.tint_g, 0.0f, 16.0f);
    cb_ext.tint[2]    = clamp_f(p.tint_b, 0.0f, 16.0f);
    cb_ext.tint[3]    = clamp_f(p.alpha_boost, 0.0f, 1.0f);

    ID3D11ShaderResourceView*  srvs0[2] = { src_srv, src_srv };
    ID3D11UnorderedAccessView* uavs0[1] = { mip0->uav.Get() };
    if (!dispatch_cs_locked(ctx, guard, m_cs_glow_extract.Get(), &cb_ext, sizeof(cb_ext), srvs0, 2, uavs0, 1, w0, h0, true)) return false;
    mips.push_back(std::move(mip0));

    for (int i = 1; i < levels; ++i) {
        PoolTexture* prev = mips[static_cast<size_t>(i - 1)].get();
        uint32_t nw = (std::max)(prev->width >> 1u, 1u);
        uint32_t nh = (std::max)(prev->height >> 1u, 1u);
        ScopedTex m = acquire_tex_locked(nw, nh, DXGI_FORMAT_R16G16B16A16_FLOAT);
        if (!m) return false;

        CBBlur cbd{};
        cbd.dst_w   = nw;
        cbd.dst_h   = nh;
        cbd.src_w   = prev->width;
        cbd.src_h   = prev->height;
        cbd.radius  = 1.0f;
        cbd.sigma   = 1.0f;
        cbd.aniso_x = aniso_x;
        cbd.aniso_y = aniso_y;
        ID3D11ShaderResourceView*  srvs[2] = { prev->srv.Get(), prev->srv.Get() };
        ID3D11UnorderedAccessView* uavs[1] = { m->uav.Get() };
        if (!dispatch_cs_locked(ctx, guard, m_cs_kawase_down.Get(), &cbd, sizeof(cbd), srvs, 2, uavs, 1, nw, nh, true)) return false;
        mips.push_back(std::move(m));
    }

    ID3D11ShaderResourceView* coarse_srv = mips.back()->srv.Get();
    ScopedTex prev_merged;
    for (int i = levels - 2; i >= 0; --i) {
        PoolTexture* fine = mips[static_cast<size_t>(i)].get();
        ScopedTex merged  = acquire_tex_locked(fine->width, fine->height, DXGI_FORMAT_R16G16B16A16_FLOAT);
        if (!merged) return false;

        CBGlow cbm = cb_ext;
        cbm.dst_w      = fine->width;
        cbm.dst_h      = fine->height;
        cbm.src_w      = fine->width;
        cbm.src_h      = fine->height;
        cbm.blend_mode = 3u;
        cbm.scatter    = 0.68f * (i == levels-2 ? fraction : 1.0f);
        ID3D11ShaderResourceView*  srvs[2] = { fine->srv.Get(), coarse_srv };
        ID3D11UnorderedAccessView* uavs[1] = { merged->uav.Get() };
        if (!dispatch_cs_locked(ctx, guard, m_cs_glow_compose.Get(), &cbm, sizeof(cbm), srvs, 2, uavs, 1, fine->width, fine->height, true)) return false;

        coarse_srv  = merged->srv.Get();
        prev_merged = std::move(merged);
    }

    CBGlow cbf = cb_ext;
    cbf.dst_w      = w;
    cbf.dst_h      = h;
    cbf.src_w      = w;
    cbf.src_h      = h;
    cbf.blend_mode = static_cast<uint32_t>(clamp_i(p.blend_mode, 0, 2));
    ID3D11ShaderResourceView*  srvs_f[2] = { src_srv, coarse_srv };
    ID3D11UnorderedAccessView* uavs_f[1] = { dst_uav };
    return dispatch_cs_locked(ctx, guard, m_cs_glow_compose.Get(), &cbf, sizeof(cbf), srvs_f, 2, uavs_f, 1, w, h, true);
}

bool OptGpuEngine::run_fast_outline_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
    uint32_t w, uint32_t h, const FastOutlineParams& p) {

    ScopedTex seed_a = acquire_tex_locked(w, h, DXGI_FORMAT_R32_UINT);
    ScopedTex seed_b = acquire_tex_locked(w, h, DXGI_FORMAT_R32_UINT);
    if (!seed_a || !seed_b) return false;

    CBJfaOutline cb{};
    cb.width            = w;
    cb.height           = h;
    cb.step             = 1u;
    cb.alpha_thresh     = clamp_f(p.alpha_thresh, 0.005f, 0.995f);
    cb.outline_width    = clamp_f(p.outline_width, 0.0f, 500.0f);
    cb.shadow_off_x     = clamp_f(p.shadow_off_x, -500.0f, 500.0f);
    cb.shadow_off_y     = clamp_f(p.shadow_off_y, -500.0f, 500.0f);
    cb.shadow_blur      = clamp_f(p.shadow_blur, 0.0f, 200.0f);
    cb.outline_color[0] = clamp_f(p.ol_r, 0.0f, 16.0f);
    cb.outline_color[1] = clamp_f(p.ol_g, 0.0f, 16.0f);
    cb.outline_color[2] = clamp_f(p.ol_b, 0.0f, 16.0f);
    cb.outline_color[3] = clamp_f(p.ol_a, 0.0f, 1.0f);
    cb.shadow_color[0]  = clamp_f(p.sh_r, 0.0f, 16.0f);
    cb.shadow_color[1]  = clamp_f(p.sh_g, 0.0f, 16.0f);
    cb.shadow_color[2]  = clamp_f(p.sh_b, 0.0f, 16.0f);
    cb.shadow_color[3]  = clamp_f(p.sh_a, 0.0f, 1.0f);

    {
        ID3D11ShaderResourceView*  srvs[1] = { src_srv };
        ID3D11UnorderedAccessView* uavs[1] = { seed_a->uav.Get() };
        if (!dispatch_cs_locked(ctx, guard, m_cs_jfa_seed.Get(), &cb, sizeof(cb), srvs, 1, uavs, 1, w, h, false)) return false;
    }

    // Pass 2: JFA+1 jump passes (only as far as max needed reach, capped to max(w, h)!)
    const float max_reach_f = (std::max)(cb.outline_width + cb.shadow_blur + 4.0f, 4.0f);
    const uint32_t max_dim  = (std::max)(w, h);
    const uint32_t reach    = (std::min)(max_dim, static_cast<uint32_t>(std::ceil(max_reach_f)));
    uint32_t step = highest_pow2_le(reach);

    PoolTexture* cur_in  = seed_a.get();
    PoolTexture* cur_out = seed_b.get();

    while (step >= 1u) {
        cb.step = step;
        ID3D11ShaderResourceView*  srvs[2] = { nullptr, cur_in->srv.Get() };
        ID3D11UnorderedAccessView* uavs[1] = { cur_out->uav.Get() };
        if (!dispatch_cs_locked(ctx, guard, m_cs_jfa_step.Get(), &cb, sizeof(cb), srvs, 2, uavs, 1, w, h, false)) return false;
        std::swap(cur_in, cur_out);
        step >>= 1u;
    }

    {
        cb.step = 1u;
        ID3D11ShaderResourceView*  srvs[2] = { nullptr, cur_in->srv.Get() };
        ID3D11UnorderedAccessView* uavs[1] = { cur_out->uav.Get() };
        if (!dispatch_cs_locked(ctx, guard, m_cs_jfa_step.Get(), &cb, sizeof(cb), srvs, 2, uavs, 1, w, h, false)) return false;
        std::swap(cur_in, cur_out);
    }

    {
        ID3D11ShaderResourceView*  srvs[2] = { src_srv, cur_in->srv.Get() };
        ID3D11UnorderedAccessView* uavs[2] = { nullptr, dst_uav };
        if (!dispatch_cs_locked(ctx, guard, m_cs_jfa_compose.Get(), &cb, sizeof(cb), srvs, 2, uavs, 2, w, h, false)) return false;
    }

    return true;
}

bool OptGpuEngine::run_resize_anime4k_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
    uint32_t w, uint32_t h, const ResizeAnime4KParams& p) {

    const bool is_cas = (p.filter_mode == 3);
    CBResizeAnime4K cb{};
    cb.width        = w;
    cb.height       = h;
    cb.filter_mode  = is_cas ? 0u : static_cast<uint32_t>(clamp_i(p.filter_mode, 0, 2));
    cb.scale        = clamp_f(p.scale, 0.1f, 4.0f);
    cb.a4k_strength = clamp_f(p.a4k_strength, 0.0f, 2.0f);
    cb.line_thin    = clamp_f(p.line_thin, 0.0f, 1.0f);
    cb.anti_ring    = clamp_f(p.anti_ring, 0.0f, 1.0f);
    cb.pad0         = p.cas_hdr_mode ? 1.0f : 0.0f;

    if (is_cas) {
        const bool do_scale = (std::abs(cb.scale - 1.0f) > 1e-4f);
        if (do_scale) {
            ScopedTex mid = acquire_tex_locked(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT);
            if (!mid) return false;
            ID3D11ShaderResourceView*  srvs1[1] = { src_srv };
            ID3D11UnorderedAccessView* uavs1[1] = { mid->uav.Get() };
            if (!dispatch_cs_locked(ctx, guard, m_cs_resize.Get(), &cb, sizeof(cb), srvs1, 1, uavs1, 1, w, h, true)) return false;

            ID3D11ShaderResourceView*  srvs2[1] = { mid->srv.Get() };
            ID3D11UnorderedAccessView* uavs2[1] = { dst_uav };
            return dispatch_cs_locked(ctx, guard, m_cs_cas.Get(), &cb, sizeof(cb), srvs2, 1, uavs2, 1, w, h, false);
        }
        ID3D11ShaderResourceView*  srvs[1] = { src_srv };
        ID3D11UnorderedAccessView* uavs[1] = { dst_uav };
        return dispatch_cs_locked(ctx, guard, m_cs_cas.Get(), &cb, sizeof(cb), srvs, 1, uavs, 1, w, h, false);
    }

    const bool do_resize = (std::abs(cb.scale - 1.0f) > 1e-4f) || (cb.a4k_strength <= 1e-4f);
    const bool do_a4k    = (cb.a4k_strength > 1e-4f);

    if (do_resize && do_a4k) {
        ScopedTex mid = acquire_tex_locked(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT);
        if (!mid) return false;

        ID3D11ShaderResourceView*  srvs1[1] = { src_srv };
        ID3D11UnorderedAccessView* uavs1[1] = { mid->uav.Get() };
        if (!dispatch_cs_locked(ctx, guard, m_cs_resize.Get(), &cb, sizeof(cb), srvs1, 1, uavs1, 1, w, h, true)) return false;

        ID3D11ShaderResourceView*  srvs2[1] = { mid->srv.Get() };
        ID3D11UnorderedAccessView* uavs2[1] = { dst_uav };
        return dispatch_cs_locked(ctx, guard, m_cs_anime4k.Get(), &cb, sizeof(cb), srvs2, 1, uavs2, 1, w, h, false);
    }

    if (do_a4k) {
        ID3D11ShaderResourceView*  srvs[1] = { src_srv };
        ID3D11UnorderedAccessView* uavs[1] = { dst_uav };
        return dispatch_cs_locked(ctx, guard, m_cs_anime4k.Get(), &cb, sizeof(cb), srvs, 1, uavs, 1, w, h, false);
    }

    ID3D11ShaderResourceView*  srvs[1] = { src_srv };
    ID3D11UnorderedAccessView* uavs[1] = { dst_uav };
    return dispatch_cs_locked(ctx, guard, m_cs_resize.Get(), &cb, sizeof(cb), srvs, 1, uavs, 1, w, h, true);
}

bool OptGpuEngine::run_oklab_key_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
    uint32_t w, uint32_t h, const OklabKeyParams& p) {

    CBOklabKey cb{};
    cb.width      = w;
    cb.height     = h;
    cb.view_matte = p.view_matte ? 1u : 0u;
    cb.tolerance  = clamp_f(p.tolerance, 0.005f, 1.0f);
    cb.softness   = clamp_f(p.softness, 0.001f, 0.5f);
    cb.despill    = clamp_f(p.despill, 0.0f, 1.0f);
    cb.feather    = clamp_f(p.feather, 0.0f, 8.0f);
    cb.choke      = clamp_f(p.choke, -4.0f, 4.0f);
    cb.key_rgb[0] = clamp_f(p.key_r, 0.0f, 16.0f);
    cb.key_rgb[1] = clamp_f(p.key_g, 0.0f, 16.0f);
    cb.key_rgb[2] = clamp_f(p.key_b, 0.0f, 16.0f);
    cb.key_rgb[3] = 1.0f;

    const bool do_refine = (cb.feather > 0.05f || std::abs(cb.choke) > 0.05f);
    if (do_refine) {
        ScopedTex mid = acquire_tex_locked(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT);
        if (!mid) return false;

        CBOklabKey cb1 = cb;
        cb1.view_matte = 0u;
        ID3D11ShaderResourceView*  srvs1[1] = { src_srv };
        ID3D11UnorderedAccessView* uavs1[1] = { mid->uav.Get() };
        if (!dispatch_cs_locked(ctx, guard, m_cs_oklab_key.Get(), &cb1, sizeof(cb1), srvs1, 1, uavs1, 1, w, h, false)) return false;

        ID3D11ShaderResourceView*  srvs2[1] = { mid->srv.Get() };
        ID3D11UnorderedAccessView* uavs2[1] = { dst_uav };
        return dispatch_cs_locked(ctx, guard, m_cs_matte_refine.Get(), &cb, sizeof(cb), srvs2, 1, uavs2, 1, w, h, false);
    }

    ID3D11ShaderResourceView*  srvs[1] = { src_srv };
    ID3D11UnorderedAccessView* uavs[1] = { dst_uav };
    return dispatch_cs_locked(ctx, guard, m_cs_oklab_key.Get(), &cb, sizeof(cb), srvs, 1, uavs, 1, w, h, false);
}

bool OptGpuEngine::run_noise_grain_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
    uint32_t w, uint32_t h, int frame, const NoiseGrainParams& p) {

    CBNoiseGrain cb{};
    cb.width      = w;
    cb.height     = h;
    cb.mode       = static_cast<uint32_t>(clamp_i(p.mode, 0, 4));
    cb.octaves    = static_cast<uint32_t>(clamp_i(p.octaves, 1, 6));
    cb.strength   = clamp_f(p.strength, 0.0f, 4.0f);
    cb.scale      = clamp_f(p.scale, 1.0f, 512.0f);
    cb.time_phase = static_cast<float>(frame) * clamp_f(p.speed, 0.0f, 20.0f) * 0.02f;
    cb.chroma     = clamp_f(p.chroma, 0.0f, 1.0f);
    cb.seed       = static_cast<uint32_t>(p.seed < 0 ? 0 : p.seed);
    cb.frame      = static_cast<uint32_t>(frame < 0 ? 0 : frame);
    if (cb.mode == 4) {
        // Reduce time before conversion to float. A seek by exactly N frames
        // must yield identical phase bits, including for negative frame indices.
        const int period = clamp_i(p.loop_frames, 0, 100000);
        const double turns = period > 0
            ? static_cast<double>((frame % period + period) % period) / period
            : static_cast<double>(frame) * clamp_f(p.speed, 0.0f, 20.0f) / 180.0;
        const double angle = 6.283185307179586 * std::fmod(
            turns + std::fmod(static_cast<double>(p.evolution), 360.0) / 360.0, 1.0);
        cb.phase_x   = static_cast<float>(std::cos(angle));
        cb.phase_y   = static_cast<float>(std::sin(angle));
        cb.kind      = static_cast<uint32_t>(clamp_i(p.kind, 0, 8));
        cb.output    = static_cast<uint32_t>(clamp_i(p.output, 0, 3));
        cb.roughness = clamp_f(p.roughness, 0.0f, 1.0f);
        cb.stretch   = clamp_f(p.stretch, 0.125f, 8.0f);
        cb.offset_x  = clamp_f(p.offset_x, -16384.0f, 16384.0f);
        cb.offset_y  = clamp_f(p.offset_y, -16384.0f, 16384.0f);
        cb.contrast  = clamp_f(p.contrast, 0.0f, 8.0f);
        cb.threshold = clamp_f(p.threshold, 0.0f, 1.0f);
        cb.softness  = clamp_f(p.softness, 0.0f, 1.0f);
        cb.invert    = p.invert ? 1u : 0u;
    }

    ID3D11ShaderResourceView*  srvs[1] = { src_srv };
    ID3D11UnorderedAccessView* uavs[1] = { dst_uav };
    return dispatch_cs_locked(ctx, guard, m_cs_noise_grain.Get(), &cb, sizeof(cb), srvs, 1, uavs, 1, w, h, false);
}

bool OptGpuEngine::run_reduce_stats_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv,
    uint32_t w, uint32_t h, const ReduceStatsParams& p) {

    uint32_t init_vals[kStatsBufBytes / 4u] = {};
    init_vals[256] = 0xFFFFFFFFu;
    init_vals[257] = 0xFFFFFFFFu;
    ctx->UpdateSubresource(m_stats_buf.Get(), 0, nullptr, init_vals, 0, 0);

    CBReduceStats cb{};
    cb.width        = w;
    cb.height       = h;
    cb.alpha_thresh = clamp_f(p.alpha_threshold, 0.0f, 1.0f);
    cb.pad0         = 0u;

    ID3D11ShaderResourceView*  srvs[1] = { src_srv };
    ID3D11UnorderedAccessView* uavs[1] = { m_stats_uav.Get() };
    if (!dispatch_cs_locked(ctx, guard, m_cs_reduce_stats.Get(), &cb, sizeof(cb), srvs, 1, uavs, 1, w, h, false)) return false;

    ctx->CopyResource(m_stats_staging.Get(), m_stats_buf.Get());

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(m_stats_staging.Get(), 0, D3D11_MAP_READ, 0, &mapped))) {
        return false;
    }

    uint32_t raw[kStatsBufBytes / 4u] = {};
    std::memcpy(raw, mapped.pData, sizeof(raw));
    ctx->Unmap(m_stats_staging.Get(), 0);

    GpuStatsResult res{};
    res.valid = true;
    for (size_t i = 0; i < 256; ++i) {
        res.hist[i] = raw[i];
    }
    res.alpha_pixels      = raw[260];
    res.total_pixels      = raw[261];
    res.non_finite_pixels = raw[265];

    if (res.alpha_pixels > 0u) {
        res.min_x = static_cast<int32_t>(raw[256]);
        res.min_y = static_cast<int32_t>(raw[257]);
        res.max_x = static_cast<int32_t>(raw[258]);
        res.max_y = static_cast<int32_t>(raw[259]);
    } else {
        res.min_x = -1;
        res.min_y = -1;
        res.max_x = -1;
        res.max_y = -1;
    }

    const double total_luma =
        (static_cast<double>(raw[263]) * 4294967296.0 + static_cast<double>(raw[262])) / 256.0;
    res.mean_luma = (res.total_pixels > 0u)
        ? (total_luma / static_cast<double>(res.total_pixels))
        : 0.0;

    float max_l = 0.0f;
    std::memcpy(&max_l, &raw[264], sizeof(max_l));
    res.max_luma = std::isfinite(max_l) ? static_cast<double>(max_l) : 0.0;

    {
        std::lock_guard<std::mutex> slk(m_stats_mtx);
        m_last_stats = res;
    }
    return true;
}

bool OptGpuEngine::execute_command(ID3D11Texture2D* obj_tex, int frame, const OptGpuCommand& cmd) {
    if (!obj_tex || cmd.op == OptOp::None) return false;
    if (cmd.op == OptOp::FastBlur && cmd.blur.radius <= 0 && !cmd.blur.legacy_radius) return true;

    const double t0 = g_telemetry ? g_telemetry->qpc_us() : 0.0;

    D3D11_TEXTURE2D_DESC desc{};
    obj_tex->GetDesc(&desc);
    if (desc.Width == 0 || desc.Height == 0 || desc.Width > kMaxTextureDim || desc.Height > kMaxTextureDim) {
        return false;
    }
    if (desc.SampleDesc.Count != 1 || desc.ArraySize != 1) {
        log_warn(L"PerfOpt: unsupported MSAA or Texture2DArray host texture skipped safely");
        return false;
    }
    if (!is_supported_color_format(desc.Format)) {
        log_warn(L"PerfOpt: unsupported texture DXGI_FORMAT skipped safely");
        return false;
    }
    uint64_t pixels = 0;
    if (!checked_mul_u64(desc.Width, desc.Height, pixels) || pixels > kMaxTexturePixels) {
        return false;
    }

    ComPtr<ID3D11Device> dev;
    obj_tex->GetDevice(dev.GetAddressOf());
    if (!dev) return false;

    ComPtr<ID3D11DeviceContext> ctx;
    dev->GetImmediateContext(ctx.GetAddressOf());
    if (!ctx) return false;

    bool   ok         = false;
    double gpu_ms     = 0.0;
    double vram_kb    = 0.0;
    int    dispatches = 0;
    const int readbacks = (cmd.op == OptOp::ReduceStats) ? 1 : 0;

    {
        std::lock_guard<std::mutex> lk(m_gpu_mtx);
        if (!ensure_device_locked(dev.Get())) {
            return false;
        }

        m_frame_dispatches = 0;

        // Canonical PublicSDK RAII Guard saves/restores all stages & unbinds hazards!
        D3D11StateGuard state_guard(ctx.Get());

        // Flush after pool trim/purge to prompt driver VRAM reclaim without wiping host pipeline state
        if (m_pending_flush.exchange(false, std::memory_order_acq_rel)) {
            state_guard.flush_vram_reclaim();
        }

        const bool gpu_timer_active = m_gpu_timer.begin(dev.Get(), ctx.Get());

        if (cmd.op == OptOp::ReduceStats) {
            const aul2box::HostTextureViews io(dev.Get(), obj_tex, desc, desc.Format, aul2box::TexturePass::ReadOnly);
            ScopedTex src_ring;
            if (!io.input) {
                src_ring = acquire_transient_ring_tex_locked(desc.Width, desc.Height, desc.Format);
                if (!src_ring) {
                    if (gpu_timer_active) m_gpu_timer.end(ctx.Get());
                    return false;
                }
                ctx->CopySubresourceRegion(src_ring->tex.Get(), 0, 0, 0, 0, obj_tex, 0, nullptr);
            }
            auto* src_srv = io.input ? io.input.Get() : src_ring->srv.Get();
            ok = run_reduce_stats_locked(ctx.Get(), state_guard, src_srv, desc.Width, desc.Height, cmd.stats);
        } else {
            const auto pass = cmd.op == OptOp::FastBlur && !cmd.blur.keep_alpha
                ? aul2box::TexturePass::SeparateReadWrite : aul2box::TexturePass::Filter;
            aul2box::FrameGraph io(dev.Get(), ctx.Get(), obj_tex, desc, desc.Format, pass);
            const auto& input = io.input;
            const auto& output = io.output;
            ScopedTex src_ring, dst_ring;
            if (!input) src_ring = acquire_transient_ring_tex_locked(desc.Width, desc.Height, desc.Format);
            if (!output) dst_ring = acquire_transient_ring_tex_locked(desc.Width, desc.Height, desc.Format);
            if ((!input && !src_ring) || (!output && !dst_ring)) {
                if (gpu_timer_active) m_gpu_timer.end(ctx.Get());
                return false;
            }
            if (src_ring)
                ctx->CopySubresourceRegion(src_ring->tex.Get(), 0, 0, 0, 0, obj_tex, 0, nullptr);
            auto* src_srv = input ? input : src_ring->srv.Get();
            auto* dst_uav = output ? output : dst_ring->uav.Get();

            switch (cmd.op) {
                case OptOp::FastBlur:
                    ok = run_fast_blur_locked(ctx.Get(), state_guard, src_srv, dst_uav,
                                              desc.Width, desc.Height, cmd.blur);
                    break;
                case OptOp::FastGlow:
                    ok = run_fast_glow_locked(ctx.Get(), state_guard, src_srv, dst_uav,
                                              desc.Width, desc.Height, cmd.glow);
                    break;
                case OptOp::FastOutline:
                    ok = run_fast_outline_locked(ctx.Get(), state_guard, src_srv, dst_uav,
                                                 desc.Width, desc.Height, cmd.outline);
                    break;
                case OptOp::ResizeAnime4K:
                    ok = run_resize_anime4k_locked(ctx.Get(), state_guard, src_srv, dst_uav,
                                                   desc.Width, desc.Height, cmd.a4k);
                    break;
                case OptOp::OklabKey:
                    ok = run_oklab_key_locked(ctx.Get(), state_guard, src_srv, dst_uav,
                                              desc.Width, desc.Height, cmd.key);
                    break;
                case OptOp::NoiseGrain:
                    ok = run_noise_grain_locked(ctx.Get(), state_guard, src_srv, dst_uav,
                                                desc.Width, desc.Height, frame, cmd.noise);
                    break;
                default:
                    ok = false;
                    break;
            }

            if (ok) io.commit(state_guard, dst_ring ? dst_ring->tex.Get() : nullptr);
        }

        gpu_ms = gpu_timer_active ? m_gpu_timer.end(ctx.Get()) : m_gpu_timer.poll(ctx.Get());
        m_last_gpu_ms = gpu_ms;
        vram_kb       = static_cast<double>(m_vram_used_bytes) / 1024.0;
        dispatches    = (m_frame_dispatches > 0) ? m_frame_dispatches : 1;

        if (m_pending_flush.exchange(false, std::memory_order_acq_rel)) {
            state_guard.flush_vram_reclaim();
        }
    }

    if (g_telemetry) {
        const double dt_us = g_telemetry->qpc_us() - t0;
        g_telemetry->record_gpu_metric(op_metric_name(cmd.op), dt_us, gpu_ms, vram_kb, dispatches, readbacks);
    }
    if (g_mem_gov) {
        g_mem_gov->maybe_poll();
    }

    return ok;
}

}
