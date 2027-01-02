#include "gpu_engine.hpp"
#include "../../PublicSDK/frame_graph.hpp"
#include "tensor_simd.hpp"

#include "cs_anime4k_feat_dxbc.hpp"
#include "cs_anime4k_reconstruct_dxbc.hpp"
#include "cs_depth_cues_dxbc.hpp"
#include "cs_depth_blur_h_dxbc.hpp"
#include "cs_depth_blur_v_dxbc.hpp"
#include "cs_depth_guided_refine_dxbc.hpp"
#include "cs_depth_relight_dxbc.hpp"
#include "cs_matte_border_stats_dxbc.hpp"
#include "cs_matte_salience_dxbc.hpp"
#include "cs_guided_ab_dxbc.hpp"
#include "cs_guided_apply_dxbc.hpp"
#include "cs_denoise_guide_dxbc.hpp"
#include "cs_joint_nlm_dxbc.hpp"
#include "cs_pack_nchw_dxbc.hpp"
#include "cs_unpack_nchw_dxbc.hpp"
#include "cs_depth_ema_range_dxbc.hpp"
#include "cs_tile_clear_dxbc.hpp"
#include "cs_tile_finalize_dxbc.hpp"
#include "cs_temporal_stab_dxbc.hpp"
#include "cs_frame_interp_fallback_dxbc.hpp"
#include "cs_inpaint_fallback_dxbc.hpp"

namespace sai {

using Microsoft::WRL::ComPtr;

namespace {

struct alignas(16) CBAnime4K {
    uint32_t width;
    uint32_t height;
    float    strength;
    float    line_thin;
    float    deblur;
    float    anti_ring;
    uint32_t pass_idx;
    float    pad0;
};
static_assert(sizeof(CBAnime4K) == 32 && sizeof(CBAnime4K) % 16 == 0);

struct alignas(16) CBDepthPyramid {
    uint32_t width;
    uint32_t height;
    float    depth_scale;
    float    perspective_w;
    float    focus_w;
    float    blur_radius;
    float    edge_sigma;
    uint32_t step_stride;
};
static_assert(sizeof(CBDepthPyramid) == 32 && sizeof(CBDepthPyramid) % 16 == 0);

struct alignas(16) CBDepthRelight {
    uint32_t width;
    uint32_t height;
    uint32_t output_mode;
    float    depth_scale;
    float    normal_strength;
    float    light_x;
    float    light_y;
    float    light_z;
    float    light_r;
    float    light_g;
    float    light_b;
    float    light_intensity;
    float    rim_light;
    float    ambient_floor;
    float    fog_density;
    uint32_t frame_idx;
    float    fog_r;
    float    fog_g;
    float    fog_b;
    float    pad1;
};
static_assert(sizeof(CBDepthRelight) == 80 && sizeof(CBDepthRelight) % 16 == 0);

struct alignas(16) CBMatting {
    uint32_t width;
    uint32_t height;
    uint32_t output_mode;
    float    sensitivity;
    float    threshold;
    float    softness;
    float    guided_radius;
    float    edge_refine;
    float    center_prior;
    float    decontaminate;
    float    guided_eps;
    float    prompt_active;
    float    prompt_x;
    float    prompt_y;
    float    prompt_radius;
    float    prompt_label;
};
static_assert(sizeof(CBMatting) == 64 && sizeof(CBMatting) % 16 == 0);

struct alignas(16) CBDenoise {
    uint32_t width;
    uint32_t height;
    float    strength;
    float    sigma_luma;
    float    sigma_chroma;
    uint32_t search_radius;
    float    detail_preserve;
    float    pad0;
};
static_assert(sizeof(CBDenoise) == 32 && sizeof(CBDenoise) % 16 == 0);

struct alignas(16) CBOrtBridge {
    uint32_t tex_w;
    uint32_t tex_h;
    uint32_t tensor_w;
    uint32_t tensor_h;
    uint32_t channels;
    uint32_t post_mode;
    uint32_t is_fp16;
    uint32_t packed_tex_w;
    uint32_t tile_x;
    uint32_t tile_y;
    uint32_t tile_w;
    uint32_t tile_h;
    uint32_t overlap;
    uint32_t edge_flags;
    uint32_t reset_ema;
    uint32_t mask_mode;
    float    norm_mean_r;
    float    norm_mean_g;
    float    norm_mean_b;
    float    norm_inv_std_r;
    float    norm_inv_std_g;
    float    norm_inv_std_b;
    float    ema_alpha;
    float    fallback_min;
    float    fallback_inv_r;
    float    box_x0;
    float    box_y0;
    float    box_x1;
    float    box_y1;
    float    interp_t;
    uint32_t ema_slot;
    float    pad2;
};
static_assert(sizeof(CBOrtBridge) == 128 && sizeof(CBOrtBridge) % 16 == 0);

struct alignas(16) CBTemporalStab {
    uint32_t width;
    uint32_t height;
    uint32_t mode;
    uint32_t valid_history;
    float    strength;
    float    sigma_color;
    float    sigma_signal;
    float    clamp_gamma;
    float    timestep;
    float    box_x0;
    float    box_y0;
    float    box_x1;
    float    box_y1;
    float    pad0;
    float    pad1;
    float    pad2;
};
static_assert(sizeof(CBTemporalStab) == 64 && sizeof(CBTemporalStab) % 16 == 0);

class ScopedKeyedMutex {
public:
    explicit ScopedKeyedMutex(IDXGIKeyedMutex* km) noexcept : m_km(km) {
        if (m_km) {
            // V13: AcquireSync returns WAIT_TIMEOUT (0x102) or WAIT_ABANDONED (0x80),
            // both of which satisfy SUCCEEDED(hr) despite NOT owning the mutex!
            const HRESULT hr = m_km->AcquireSync(0, 5000);
            m_acquired = (hr == S_OK);
        }
    }
    ~ScopedKeyedMutex() noexcept { release(); }
    void release() noexcept {
        if (m_km && m_acquired) {
            m_km->ReleaseSync(0);
            m_acquired = false;
        }
    }
    bool ok() const noexcept { return !m_km || m_acquired; }

private:
    IDXGIKeyedMutex* m_km       = nullptr;
    bool             m_acquired = false;
};

void fill_identity_4x4(float m[16]) noexcept {
    std::memset(m, 0, sizeof(float) * 16u);
    m[0] = m[5] = m[10] = m[15] = 1.0f;
}

double qpc_now_us() noexcept {
    static double s_inv_freq_us = []() {
        LARGE_INTEGER f{};
        QueryPerformanceFrequency(&f);
        return (f.QuadPart > 0) ? (1000000.0 / static_cast<double>(f.QuadPart)) : 0.0;
    }();
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    return static_cast<double>(now.QuadPart) * s_inv_freq_us;
}

} // namespace

std::vector<GpuEngine::TileRect> GpuEngine::build_tile_grid(
    uint32_t canvas_w, uint32_t canvas_h,
    uint32_t tile_w, uint32_t tile_h, uint32_t overlap) {
    std::vector<TileRect> grid;
    if (canvas_w == 0 || canvas_h == 0) return grid;

    const uint32_t tw = (std::min)(canvas_w, (std::max)(tile_w, 64u));
    const uint32_t th = (std::min)(canvas_h, (std::max)(tile_h, 64u));
    const uint32_t ov_x = (canvas_w > tw) ? (std::min)(overlap, tw / 3u) : 0u;
    const uint32_t ov_y = (canvas_h > th) ? (std::min)(overlap, th / 3u) : 0u;

    auto make_axis = [](uint32_t len, uint32_t tile_len, uint32_t ov) {
        std::vector<uint32_t> starts;
        if (len <= tile_len) {
            starts.push_back(0u);
            return starts;
        }
        const uint32_t stride = (std::max)(tile_len - ov, 1u);
        for (uint32_t pos = 0; ; pos += stride) {
            if (pos + tile_len >= len) {
                const uint32_t last = len - tile_len;
                if (starts.empty() || starts.back() != last) {
                    starts.push_back(last);
                }
                break;
            }
            starts.push_back(pos);
        }
        return starts;
    };

    const auto xs = make_axis(canvas_w, tw, ov_x);
    const auto ys = make_axis(canvas_h, th, ov_y);
    grid.reserve(xs.size() * ys.size());

    for (uint32_t y : ys) {
        for (uint32_t x : xs) {
            TileRect tr{};
            tr.x = x;
            tr.y = y;
            tr.w = tw;
            tr.h = th;
            tr.edge_flags = 0u;
            if (x > 0u)              tr.edge_flags |= 1u;
            if (x + tw < canvas_w)   tr.edge_flags |= 2u;
            if (y > 0u)              tr.edge_flags |= 4u;
            if (y + th < canvas_h)   tr.edge_flags |= 8u;
            grid.push_back(tr);
        }
    }
    return grid;
}

uint64_t GpuEngine::vram_used_bytes() const {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    return m_vram_used_bytes + m_ort.interop_vram_bytes();
}

double GpuEngine::last_gpu_time_ms() const {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    return m_gpu_timer.last_ms();
}

OrtCapabilities GpuEngine::ort_capabilities() {
    return m_ort.capabilities();
}

bool GpuEngine::inspect_model_spec(const std::wstring& model_path, OrtModelSpec& out_spec) {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    return m_ort.prepare_model(model_path, m_device.Get(), 512u, 512u, true, 512u, out_spec);
}

ID3D11ShaderResourceView* GpuEngine::acquire_depth(
        ID3D11Device* dev, const Aul2RenderStamp* wanted, Aul2DepthInfo* out) const {
    if (!out || out->struct_size < sizeof(*out) || !dev) return nullptr;
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    if (dev != m_device.Get() || !m_shared_depth.srv || !aul2box_bus::same_render(m_depth_stamp, wanted)) return nullptr;
    if (!m_shared_depth.valid) return nullptr;
    out->meta = {};
    out->meta.struct_size = sizeof(out->meta);
    out->meta.frame_id = m_shared_depth.frame_id;
    out->meta.width = m_shared_depth.width;
    out->meta.height = m_shared_depth.height;
    out->meta.flags = aul2box_bus::kAovFlagValid | aul2box_bus::kAovFlagHasDepth;
    out->meta.depth_far = 1;
    fill_identity_4x4(out->meta.view_proj);
    out->encoding = 2;
    out->stamp = m_depth_stamp;
    auto* result = m_shared_depth.srv.Get();
    result->AddRef();
    return result;
}

ID3D11ShaderResourceView* GpuEngine::get_last_depth_srv() const {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    if (ID3D11ShaderResourceView* p = m_shared_depth.srv.Get()) {
        p->AddRef();
        return p;
    }
    return nullptr;
}

ID3D11ShaderResourceView* GpuEngine::get_last_normal_srv() const {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    if (ID3D11ShaderResourceView* p = m_shared_normal.srv.Get()) {
        p->AddRef();
        return p;
    }
    return nullptr;
}

ID3D11ShaderResourceView* GpuEngine::get_last_matte_srv() const {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    if (ID3D11ShaderResourceView* p = m_shared_matte.srv.Get()) {
        p->AddRef();
        return p;
    }
    return nullptr;
}

bool GpuEngine::get_aov_meta(uint32_t channel_id, Aul2AovMeta* out_meta) const {
    if (!out_meta) return false;
    if (out_meta->struct_size != 0u && out_meta->struct_size < sizeof(Aul2AovMeta)) return false;

    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    const SharedSurface* surf = nullptr;
    switch (channel_id) {
        case aul2box_bus::kAovChannelDepth:  surf = &m_shared_depth;  break;
        case aul2box_bus::kAovChannelNormal: surf = &m_shared_normal; break;
        case aul2box_bus::kAovChannelMatte:  surf = &m_shared_matte;  break;
        default: return false;
    }
    if (!surf || !surf->valid || !surf->srv) return false;

    std::memset(out_meta, 0, sizeof(Aul2AovMeta));
    out_meta->struct_size = static_cast<uint32_t>(sizeof(Aul2AovMeta));
    out_meta->frame_id    = surf->frame_id;
    out_meta->width       = surf->width;
    out_meta->height      = surf->height;
    uint32_t flags        = aul2box_bus::kAovFlagValid;
    if (m_shared_depth.valid && m_shared_depth.srv)   flags |= aul2box_bus::kAovFlagHasDepth;
    if (m_shared_normal.valid && m_shared_normal.srv) flags |= aul2box_bus::kAovFlagHasNormal;
    if (m_shared_matte.valid && m_shared_matte.srv)   flags |= aul2box_bus::kAovFlagHasMatte;
    out_meta->flags       = flags;
    out_meta->depth_near  = 0.0f;
    out_meta->depth_far   = 1.0f;
    fill_identity_4x4(out_meta->view_proj);
    out_meta->gpu_time_ms = m_gpu_timer.has_sample() ? m_gpu_timer.last_ms() : 0.0;
    return true;
}

bool GpuEngine::has_last_depth_srv() const {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    return m_shared_depth.srv != nullptr;
}

bool GpuEngine::has_last_normal_srv() const {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    return m_shared_normal.srv != nullptr;
}

bool GpuEngine::has_last_matte_srv() const {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    return m_shared_matte.srv != nullptr;
}

void GpuEngine::release_shared_surface_locked(SharedSurface& surf) {
    if (surf.bytes > 0) {
        m_vram_used_bytes = (m_vram_used_bytes >= surf.bytes) ? (m_vram_used_bytes - surf.bytes) : 0;
    }
    surf.uav.Reset();
    surf.srv.Reset();
    surf.tex.Reset();
    surf.width    = 0;
    surf.height   = 0;
    surf.format   = DXGI_FORMAT_UNKNOWN;
    surf.bytes    = 0;
    surf.frame_id = 0;
    surf.valid    = false;
}

void GpuEngine::release_staging_ring_locked(PackedStagingRing& ring) {
    if (ring.bytes > 0) {
        m_vram_used_bytes = (m_vram_used_bytes >= ring.bytes) ? (m_vram_used_bytes - ring.bytes) : 0;
    }
    ring.uav.Reset();
    ring.srv.Reset();
    ring.gpu_tex.Reset();
    for (uint32_t i = 0; i < kStagingRingSlots; ++i) {
        ring.staging[i].Reset();
    }
    ring.tex_w  = 0;
    ring.tex_h  = 0;
    ring.cursor = 0;
    ring.bytes  = 0;
}

void GpuEngine::clear_transient_buffers_locked() {
    m_scratch_pool.clear();
    release_staging_ring_locked(m_staging_in[0]);
    release_staging_ring_locked(m_staging_in[1]);
    release_staging_ring_locked(m_staging_out);
    for (auto& slot : m_history) drop_history_locked(slot);
    for (auto& es : m_depth_ema_slots) es = {};
}

void GpuEngine::clear_vram_pool_locked() {
    clear_transient_buffers_locked();
    release_shared_surface_locked(m_shared_depth);
    release_shared_surface_locked(m_shared_normal);
    release_shared_surface_locked(m_shared_matte);
    m_vram_used_bytes = 0;
}

uint64_t GpuEngine::evict_vram(int pressure_level) {
    uint64_t freed = 0ULL;
    const bool hard = (pressure_level >= aul2box_bus::kPressureCrit);
    {
        std::lock_guard<std::mutex> lk(m_gpu_mtx);
        const uint64_t before = m_vram_used_bytes;
        if (hard) {
            clear_vram_pool_locked();
        } else {
            // Soft eviction: free idle scratch textures + fallback staging rings, preserve published AOVs
            for (auto it = m_scratch_pool.begin(); it != m_scratch_pool.end(); ) {
                if (!(*it)->in_use) {
                    const uint64_t b = (*it)->bytes;
                    m_vram_used_bytes = (m_vram_used_bytes >= b) ? (m_vram_used_bytes - b) : 0;
                    it = m_scratch_pool.erase(it);
                } else {
                    ++it;
                }
            }
            release_staging_ring_locked(m_staging_in[0]);
            release_staging_ring_locked(m_staging_in[1]);
            release_staging_ring_locked(m_staging_out);
            // Keep live histories during a soft scratch eviction.
        }
        freed += (before >= m_vram_used_bytes) ? (before - m_vram_used_bytes) : 0ULL;
        m_pending_flush.store(true, std::memory_order_release);
    }
    freed += m_ort.evict_transient_resources(hard);
    return freed;
}

void GpuEngine::clear_vram_cache() {
    {
        std::lock_guard<std::mutex> lk(m_gpu_mtx);
        clear_vram_pool_locked();
        m_pending_flush.store(true, std::memory_order_release);
    }
    m_ort.evict_transient_resources(true);
}

void GpuEngine::notify_settings_changed() {
    m_ort.clear_sessions();
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    m_pending_flush.store(true, std::memory_order_release);
}

void GpuEngine::release_device_resources_locked() {
    clear_vram_pool_locked();
    m_gpu_timer.reset();

    m_depth_ema_uav.Reset();
    m_depth_ema_srv.Reset();
    m_depth_ema_buf.Reset();

    m_cs_anime4k_feat.Reset();
    m_cs_anime4k_recon.Reset();
    m_cs_depth_cues.Reset();
    m_cs_depth_blur_h.Reset();
    m_cs_depth_blur_v.Reset();
    m_cs_depth_refine.Reset();
    m_cs_depth_relight.Reset();
    m_cs_matte_border.Reset();
    m_cs_matte_salience.Reset();
    m_cs_guided_ab.Reset();
    m_cs_guided_apply.Reset();
    m_cs_denoise_guide.Reset();
    m_cs_joint_nlm.Reset();
    m_cs_pack_nchw.Reset();
    m_cs_unpack_nchw.Reset();
    m_cs_depth_ema_range.Reset();
    m_cs_tile_clear.Reset();
    m_cs_tile_finalize.Reset();
    m_cs_temporal_stab.Reset();
    m_cs_frame_interp_fb.Reset();
    m_cs_inpaint_fb.Reset();

    m_samp_linear_clamp.Reset();
    m_cb_dynamic.Reset();
    m_device.Reset();
}

void GpuEngine::shutdown() {
    m_ort.shutdown();
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    release_device_resources_locked();
}

bool GpuEngine::ensure_device_locked(ID3D11Device* dev) {
    if (!dev) return false;

    if (m_device.Get() == dev && m_cb_dynamic && m_cs_inpaint_fb) {
        if (FAILED(dev->GetDeviceRemovedReason())) {
            log_warn(L"SmartFX detected D3D11 device removal; releasing GPU pool");
            release_device_resources_locked();
            m_ort.evict_transient_resources(true);
            return false;
        }
        return true;
    }

    release_device_resources_locked();
    m_ort.evict_transient_resources(true);
    if (FAILED(dev->GetDeviceRemovedReason())) {
        return false;
    }

    m_device = dev;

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

    // GPU range state buffer (17 float4 elements):
    //   [2*s + 0] = Depth EMA current range for slot s (s in 0..7): float4(ema_low, ema_high, inv_range, valid)
    //   [2*s + 1] = Depth EMA pre-frame range for slot s (idempotent same-frame redraws)
    //   [16]      = Matte whole-tensor min/max: float4(rmin, rmax, 0, valid)
    {
        constexpr uint32_t kNumRangeElems = kDepthEmaSlots * 2u + 1u;
        float init_ema[kNumRangeElems * 4u];
        for (uint32_t i = 0; i < kNumRangeElems; ++i) {
            init_ema[i * 4u + 0u] = 0.0f;
            init_ema[i * 4u + 1u] = 1.0f;
            init_ema[i * 4u + 2u] = 1.0f;
            init_ema[i * 4u + 3u] = 0.0f;
        }
        D3D11_BUFFER_DESC ebd{};
        ebd.ByteWidth           = sizeof(init_ema);
        ebd.Usage               = D3D11_USAGE_DEFAULT;
        ebd.BindFlags           = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
        ebd.MiscFlags           = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        ebd.StructureByteStride = sizeof(float) * 4u;
        D3D11_SUBRESOURCE_DATA init_d{ init_ema, 0, 0 };
        if (FAILED(dev->CreateBuffer(&ebd, &init_d, m_depth_ema_buf.GetAddressOf()))) {
            release_device_resources_locked();
            return false;
        }
        D3D11_SHADER_RESOURCE_VIEW_DESC esrv{};
        esrv.Format              = DXGI_FORMAT_UNKNOWN;
        esrv.ViewDimension       = D3D11_SRV_DIMENSION_BUFFER;
        esrv.Buffer.FirstElement = 0;
        esrv.Buffer.NumElements  = kNumRangeElems;
        D3D11_UNORDERED_ACCESS_VIEW_DESC euav{};
        euav.Format              = DXGI_FORMAT_UNKNOWN;
        euav.ViewDimension       = D3D11_UAV_DIMENSION_BUFFER;
        euav.Buffer.FirstElement = 0;
        euav.Buffer.NumElements  = kNumRangeElems;
        if (FAILED(dev->CreateShaderResourceView(m_depth_ema_buf.Get(), &esrv, m_depth_ema_srv.GetAddressOf())) ||
            FAILED(dev->CreateUnorderedAccessView(m_depth_ema_buf.Get(), &euav, m_depth_ema_uav.GetAddressOf()))) {
            release_device_resources_locked();
            return false;
        }
    }

    auto make_cs = [&](const unsigned char* bc, size_t sz, ComPtr<ID3D11ComputeShader>& out) -> bool {
        return SUCCEEDED(dev->CreateComputeShader(bc, sz, nullptr, out.GetAddressOf()));
    };

    const bool ok =
        make_cs(g_sai_anime4k_feat_dxbc,       sizeof(g_sai_anime4k_feat_dxbc),       m_cs_anime4k_feat) &&
        make_cs(g_sai_anime4k_recon_dxbc,      sizeof(g_sai_anime4k_recon_dxbc),      m_cs_anime4k_recon) &&
        make_cs(g_sai_depth_cues_dxbc,         sizeof(g_sai_depth_cues_dxbc),         m_cs_depth_cues) &&
        make_cs(g_sai_depth_blur_h_dxbc,       sizeof(g_sai_depth_blur_h_dxbc),       m_cs_depth_blur_h) &&
        make_cs(g_sai_depth_blur_v_dxbc,       sizeof(g_sai_depth_blur_v_dxbc),       m_cs_depth_blur_v) &&
        make_cs(g_sai_depth_refine_dxbc,       sizeof(g_sai_depth_refine_dxbc),       m_cs_depth_refine) &&
        make_cs(g_sai_depth_relight_dxbc,      sizeof(g_sai_depth_relight_dxbc),      m_cs_depth_relight) &&
        make_cs(g_sai_matte_border_dxbc,       sizeof(g_sai_matte_border_dxbc),       m_cs_matte_border) &&
        make_cs(g_sai_matte_salience_dxbc,     sizeof(g_sai_matte_salience_dxbc),     m_cs_matte_salience) &&
        make_cs(g_sai_guided_ab_dxbc,          sizeof(g_sai_guided_ab_dxbc),          m_cs_guided_ab) &&
        make_cs(g_sai_guided_apply_dxbc,       sizeof(g_sai_guided_apply_dxbc),       m_cs_guided_apply) &&
        make_cs(g_sai_denoise_guide_dxbc,      sizeof(g_sai_denoise_guide_dxbc),      m_cs_denoise_guide) &&
        make_cs(g_sai_joint_nlm_dxbc,          sizeof(g_sai_joint_nlm_dxbc),          m_cs_joint_nlm) &&
        make_cs(g_sai_pack_nchw_dxbc,          sizeof(g_sai_pack_nchw_dxbc),          m_cs_pack_nchw) &&
        make_cs(g_sai_unpack_nchw_dxbc,        sizeof(g_sai_unpack_nchw_dxbc),        m_cs_unpack_nchw) &&
        make_cs(g_sai_depth_ema_range_dxbc,    sizeof(g_sai_depth_ema_range_dxbc),    m_cs_depth_ema_range) &&
        make_cs(g_sai_tile_clear_dxbc,         sizeof(g_sai_tile_clear_dxbc),         m_cs_tile_clear) &&
        make_cs(g_sai_tile_finalize_dxbc,      sizeof(g_sai_tile_finalize_dxbc),      m_cs_tile_finalize) &&
        make_cs(g_sai_temporal_stab_dxbc,      sizeof(g_sai_temporal_stab_dxbc),      m_cs_temporal_stab) &&
        make_cs(g_sai_frame_interp_fb_dxbc,    sizeof(g_sai_frame_interp_fb_dxbc),    m_cs_frame_interp_fb) &&
        make_cs(g_sai_inpaint_fb_dxbc,         sizeof(g_sai_inpaint_fb_dxbc),         m_cs_inpaint_fb);

    if (!ok) {
        log_error(L"SmartFX failed to create one or more precompiled DXBC compute shaders");
        release_device_resources_locked();
        return false;
    }

    return true;
}

bool GpuEngine::create_tex2d_srv_uav(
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

void GpuEngine::evict_vram_to_budget_locked(uint64_t incoming_bytes) {
    while (m_vram_used_bytes + incoming_bytes > kDefaultMaxVramBytes) {
        size_t victim_idx = static_cast<size_t>(-1);
        uint64_t oldest_tick = (std::numeric_limits<uint64_t>::max)();
        for (size_t i = 0; i < m_scratch_pool.size(); ++i) {
            if (!m_scratch_pool[i]->in_use && m_scratch_pool[i]->last_tick < oldest_tick) {
                oldest_tick = m_scratch_pool[i]->last_tick;
                victim_idx = i;
            }
        }
        if (victim_idx != static_cast<size_t>(-1)) {
            uint64_t b = m_scratch_pool[victim_idx]->bytes;
            m_vram_used_bytes = (m_vram_used_bytes >= b) ? (m_vram_used_bytes - b) : 0;
            m_scratch_pool.erase(m_scratch_pool.begin() + static_cast<ptrdiff_t>(victim_idx));
            continue;
        }
        break;
    }
}

uint32_t GpuEngine::find_depth_ema_slot_locked(
    const std::wstring& model, uint32_t w, uint32_t h, int frame, bool force_reset, uint32_t& out_reset_mode) {
    uint32_t chosen = 0u;
    for (uint32_t i = 0; i < kDepthEmaSlots; ++i) {
        const auto& s = m_depth_ema_slots[i];
        if (s.valid && s.owner == m_owner && s.model == model) {
            chosen = i;
            break;
        }
        if (!s.valid && m_depth_ema_slots[chosen].valid) {
            chosen = i;
        } else if (s.valid == m_depth_ema_slots[chosen].valid && s.tick < m_depth_ema_slots[chosen].tick) {
            chosen = i;
        }
    }
    const auto& slot = m_depth_ema_slots[chosen];
    if (force_reset || !slot.valid || slot.owner != m_owner || slot.model != model ||
        slot.width != w || slot.height != h) {
        out_reset_mode = 1u; // Hard reset
    } else if (frame == slot.last_frame) {
        out_reset_mode = 2u; // Same-frame redraw: reuse prev EMA without double-updating!
    } else if (int64_t(slot.last_frame) + 1 == frame) {
        out_reset_mode = 0u; // Sequential advance
    } else {
        out_reset_mode = 1u; // Frame jump
    }
    return chosen;
}

void GpuEngine::drop_history_locked(History& h) {
    release_shared_surface_locked(h.prev);
    release_shared_surface_locked(h.next);
    release_shared_surface_locked(h.prev_guide);
    release_shared_surface_locked(h.next_guide);
    h = {};
}

GpuEngine::History& GpuEngine::history_locked(AiOp op, int frame, uint32_t w, uint32_t h,
                                             const std::wstring& model, bool reset) {
    History* chosen = &m_history[0];
    for (auto& slot : m_history) {
        if (slot.op == op && slot.owner == m_owner) { chosen = &slot; break; }
        if (slot.tick < chosen->tick) chosen = &slot;
    }
    History& slot = *chosen;
    if (reset || slot.op != op || slot.owner != m_owner || slot.model != model ||
        slot.format != m_input_format || slot.next.width != w || slot.next.height != h ||
        (slot.frame != frame && int64_t(slot.frame) + 1 != frame)) {
        drop_history_locked(slot);
        slot.op = op;
        slot.owner = m_owner;
        slot.model = model;
        slot.format = m_input_format;
    } else if (slot.frame != frame) {
        std::swap(slot.prev, slot.next);
        std::swap(slot.prev_guide, slot.next_guide);
    }
    slot.tick = ++m_tick;
    slot.frame = frame;
    slot.next.valid = slot.next_guide.valid = false;
    const uint64_t needed = uint64_t(w) * h *
        ((op == AiOp::FrameInterp ? 0u : 8u) + bytes_per_pixel(m_input_format));
    while (m_vram_used_bytes + needed > kDefaultMaxVramBytes) {
        History* victim = nullptr;
        for (auto& old : m_history) {
            if (&old != chosen && old.tick && (!victim || old.tick < victim->tick)) victim = &old;
        }
        if (!victim) break;
        drop_history_locked(*victim);
    }
    return slot;
}

bool GpuEngine::ensure_shared_surface_locked(SharedSurface& surf, uint32_t w, uint32_t h, DXGI_FORMAT fmt) {
    if (surf.tex && surf.srv && surf.uav && surf.width == w && surf.height == h && surf.format == fmt) {
        return true;
    }
    release_shared_surface_locked(surf);

    uint64_t pixels = 0;
    uint64_t bytes  = 0;
    if (!checked_mul_u64(w, h, pixels) || pixels > kMaxTexturePixels ||
        !checked_mul_u64(pixels, bytes_per_pixel(fmt), bytes)) {
        return false;
    }

    evict_vram_to_budget_locked(bytes);

    if (!create_tex2d_srv_uav(m_device.Get(), w, h, fmt,
                              surf.tex, surf.srv, surf.uav)) {
        release_shared_surface_locked(surf);
        return false;
    }
    surf.width  = w;
    surf.height = h;
    surf.format = fmt;
    surf.bytes  = bytes;
    m_vram_used_bytes += bytes;
    return true;
}

bool GpuEngine::ensure_staging_ring_locked(PackedStagingRing& ring, uint32_t elem_count, bool is_fp16, bool staging_read) {
    if (elem_count == 0 || elem_count > 67108864u) return false;
    const uint32_t words = is_fp16 ? ((elem_count + 1u) >> 1u) : elem_count;
    const uint32_t tw    = DmlOrtEngine::kPackedTexWidth;
    const uint32_t th    = (std::max)(div_ceil_u32(words, tw), 1u);
    if (th > kMaxTextureDim) return false;

    if (ring.gpu_tex && ring.tex_w == tw && ring.tex_h >= th && ring.is_read == staging_read) {
        return true;
    }
    release_staging_ring_locked(ring);

    const uint64_t single_bytes = static_cast<uint64_t>(tw) * static_cast<uint64_t>(th) * 4ULL;
    const uint64_t total_bytes  = single_bytes * (1ULL + kStagingRingSlots);
    evict_vram_to_budget_locked(total_bytes);

    if (!create_tex2d_srv_uav(m_device.Get(), tw, th, DXGI_FORMAT_R32_UINT, ring.gpu_tex, ring.srv, ring.uav)) {
        release_staging_ring_locked(ring);
        return false;
    }

    D3D11_TEXTURE2D_DESC sd{};
    sd.Width              = tw;
    sd.Height             = th;
    sd.MipLevels          = 1;
    sd.ArraySize          = 1;
    sd.Format             = DXGI_FORMAT_R32_UINT;
    sd.SampleDesc.Count   = 1;
    sd.Usage              = D3D11_USAGE_STAGING;
    sd.BindFlags          = 0;
    sd.CPUAccessFlags     = staging_read ? D3D11_CPU_ACCESS_READ : D3D11_CPU_ACCESS_WRITE;

    for (uint32_t i = 0; i < kStagingRingSlots; ++i) {
        if (FAILED(m_device->CreateTexture2D(&sd, nullptr, ring.staging[i].GetAddressOf()))) {
            release_staging_ring_locked(ring);
            return false;
        }
    }

    ring.tex_w   = tw;
    ring.tex_h   = th;
    ring.cursor  = 0;
    ring.is_read = staging_read;
    ring.bytes   = total_bytes;
    m_vram_used_bytes += total_bytes;
    return true;
}

GpuEngine::ScopedTex GpuEngine::acquire_tex_locked(uint32_t w, uint32_t h, DXGI_FORMAT fmt) {
    ++m_tick;
    for (auto& pt : m_scratch_pool) {
        if (!pt->in_use && pt->width == w && pt->height == h && pt->format == fmt) {
            pt->in_use    = true;
            pt->last_tick = m_tick;
            return ScopedTex(pt.get());
        }
    }

    uint64_t pixels = 0;
    uint64_t bytes  = 0;
    if (!checked_mul_u64(w, h, pixels) || pixels > kMaxTexturePixels ||
        !checked_mul_u64(pixels, bytes_per_pixel(fmt), bytes)) {
        return ScopedTex();
    }

    evict_vram_to_budget_locked(bytes);

    auto entry = std::make_unique<PoolTexture>();
    if (!create_tex2d_srv_uav(m_device.Get(), w, h, fmt, entry->tex, entry->srv, entry->uav)) {
        return ScopedTex();
    }
    entry->width     = w;
    entry->height    = h;
    entry->format    = fmt;
    entry->bytes     = bytes;
    entry->last_tick = m_tick;
    entry->in_use    = true;

    m_vram_used_bytes += bytes;
    PoolTexture* raw = entry.get();
    m_scratch_pool.push_back(std::move(entry));
    return ScopedTex(raw);
}

bool GpuEngine::upload_cb_locked(ID3D11DeviceContext* ctx, const void* data, size_t size_bytes) {
    if (!ctx || !m_cb_dynamic || !data || size_bytes == 0 || size_bytes > kDynamicCbBytes) return false;
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(m_cb_dynamic.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
        return false;
    }
    std::memcpy(mapped.pData, data, size_bytes);
    ctx->Unmap(m_cb_dynamic.Get(), 0);
    return true;
}

bool GpuEngine::dispatch_cs_groups_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ComputeShader* cs,
    const void* cb_data, size_t cb_size,
    ID3D11ShaderResourceView* const* srvs, UINT num_srvs,
    ID3D11UnorderedAccessView* const* uavs, UINT num_uavs,
    uint32_t gx, uint32_t gy, uint32_t gz,
    bool bind_sampler) {
    if (!ctx || !cs || gx == 0 || gy == 0 || gz == 0) return false;

    guard.unbind_compute_io();

    if (cb_data && cb_size > 0) {
        if (!upload_cb_locked(ctx, cb_data, cb_size)) return false;
        ID3D11Buffer* cbs[1] = { m_cb_dynamic.Get() };
        ctx->CSSetConstantBuffers(0, 1, cbs);
    }

    if (bind_sampler && m_samp_linear_clamp) {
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
    ctx->Dispatch(gx, gy, gz);
    ++m_frame_dispatches;

    guard.unbind_compute_io();
    return true;
}

bool GpuEngine::dispatch_cs_2d_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ComputeShader* cs,
    const void* cb_data, size_t cb_size,
    ID3D11ShaderResourceView* const* srvs, UINT num_srvs,
    ID3D11UnorderedAccessView* const* uavs, UINT num_uavs,
    uint32_t width, uint32_t height,
    bool bind_sampler) {
    return dispatch_cs_groups_locked(
        ctx, guard, cs, cb_data, cb_size, srvs, num_srvs, uavs, num_uavs,
        div_ceil_u32(width, 16u), div_ceil_u32(height, 16u), 1u, bind_sampler);
}

bool GpuEngine::run_single_onnx_tile_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    const std::wstring& model_path,
    const OrtModelSpec& spec,
    ID3D11ShaderResourceView* src_srv,
    ID3D11ShaderResourceView* aux_srv,
    ID3D11UnorderedAccessView* dst_uav,
    uint32_t canvas_w, uint32_t canvas_h,
    const TileRect& tile, uint32_t overlap,
    uint32_t post_mode,
    bool imagenet_norm,
    uint32_t mask_mode,
    const float box_rect[4],
    const OrtRunExtras& extras) {
    const uint32_t in_w = spec.dynamic_width  ? (std::min)(tile.w, spec.in_width)  : spec.in_width;
    const uint32_t in_h = spec.dynamic_height ? (std::min)(tile.h, spec.in_height) : spec.in_height;
    const uint32_t in_c = spec.in_channels;
    const uint32_t in_elems = in_c * in_h * in_w;
    if (in_elems == 0) return false;

    uint32_t ema_reset_mode = 1u;
    uint32_t ema_slot_idx   = 0u;
    if (post_mode == 1u) {
        ema_slot_idx = find_depth_ema_slot_locked(model_path, canvas_w, canvas_h, extras.frame, extras.reset_recurrent, ema_reset_mode);
    }

    CBOrtBridge cb{};
    cb.tex_w        = canvas_w;
    cb.tex_h        = canvas_h;
    cb.tensor_w     = in_w;
    cb.tensor_h     = in_h;
    cb.channels     = in_c;
    cb.post_mode    = 0u;
    cb.is_fp16      = spec.in_is_fp16 ? 1u : 0u;
    cb.packed_tex_w = DmlOrtEngine::kPackedTexWidth;
    cb.tile_x       = tile.x;
    cb.tile_y       = tile.y;
    cb.tile_w       = tile.w;
    cb.tile_h       = tile.h;
    cb.overlap      = overlap;
    cb.edge_flags   = tile.edge_flags;
    cb.reset_ema    = ema_reset_mode;
    cb.mask_mode    = mask_mode;
    if (imagenet_norm) {
        cb.norm_mean_r    = 0.485f; cb.norm_mean_g    = 0.456f; cb.norm_mean_b    = 0.406f;
        cb.norm_inv_std_r = 1.0f / 0.229f; cb.norm_inv_std_g = 1.0f / 0.224f; cb.norm_inv_std_b = 1.0f / 0.225f;
    } else {
        cb.norm_mean_r    = 0.0f; cb.norm_mean_g    = 0.0f; cb.norm_mean_b    = 0.0f;
        cb.norm_inv_std_r = 1.0f; cb.norm_inv_std_g = 1.0f; cb.norm_inv_std_b = 1.0f;
    }
    cb.ema_alpha      = 0.15f;
    cb.fallback_min   = 0.0f;
    cb.fallback_inv_r = 1.0f;
    if (box_rect) {
        cb.box_x0 = box_rect[0];
        cb.box_y0 = box_rect[1];
        cb.box_x1 = box_rect[2];
        cb.box_y1 = box_rect[3];
    }
    cb.interp_t = clamp_f(extras.timestep, 0.0f, 1.0f);
    cb.ema_slot = ema_slot_idx;

    // PATH A: Zero-Copy D3D11<->D3D12 Shared NT-Handle DirectML GPU Execution!
    if (spec.using_zerocopy) {
        OrtInteropSurfaceView in0_view{};
        if (m_ort.acquire_interop_input(m_device.Get(), 0u, in_elems, spec.in_is_fp16, in0_view)) {
            cb.packed_tex_w = in0_view.packed_tex_w;
            const uint32_t in0_words = spec.in_is_fp16 ? ((in_elems + 1u) >> 1u) : in_elems;
            bool pack_ok = true;
            {
                ScopedKeyedMutex km0(in0_view.keyed_mutex);
                if (!km0.ok()) {
                    pack_ok = false;
                } else {
                    ID3D11ShaderResourceView*  srvs[4] = { src_srv, nullptr, nullptr, aux_srv };
                    ID3D11UnorderedAccessView* uavs[1] = { in0_view.d3d11_uav };
                    pack_ok = dispatch_cs_groups_locked(ctx, guard, m_cs_pack_nchw.Get(), &cb, sizeof(cb),
                                                        srvs, 4, uavs, 1, div_ceil_u32(in0_words, 256u), 1u, 1u, true);
                }
            }

            // Pack required secondary input (RIFE img1 or LaMa mask) directly on GPU!
            bool sec_packed = false;
            if (pack_ok && spec.has_secondary_in) {
                const uint32_t sec_c = (std::max)(spec.secondary_ch, 1u);
                const uint32_t sec_elems = sec_c * in_h * in_w;
                OrtInteropSurfaceView in1_view{};
                if (m_ort.acquire_interop_input(m_device.Get(), 1u, sec_elems, spec.secondary_is_fp16, in1_view)) {
                    CBOrtBridge cb1 = cb;
                    cb1.channels     = sec_c;
                    cb1.is_fp16      = spec.secondary_is_fp16 ? 1u : 0u;
                    cb1.packed_tex_w = in1_view.packed_tex_w;
                    cb1.post_mode    = spec.secondary_is_mask ? 4u : 0u;
                    const uint32_t sec_words = spec.secondary_is_fp16 ? ((sec_elems + 1u) >> 1u) : sec_elems;
                    ScopedKeyedMutex km1(in1_view.keyed_mutex);
                    if (km1.ok()) {
                        ID3D11ShaderResourceView* s0 = spec.secondary_is_mask ? src_srv : (aux_srv ? aux_srv : src_srv);
                        ID3D11ShaderResourceView* s3 = spec.secondary_is_mask ? aux_srv : nullptr;
                        ID3D11ShaderResourceView*  srvs[4] = { s0, nullptr, nullptr, s3 };
                        ID3D11UnorderedAccessView* uavs[1] = { in1_view.d3d11_uav };
                        sec_packed = dispatch_cs_groups_locked(ctx, guard, m_cs_pack_nchw.Get(), &cb1, sizeof(cb1),
                                                               srvs, 4, uavs, 1, div_ceil_u32(sec_words, 256u), 1u, 1u, true);
                    }
                }
                // V12: Never run ONNX with a missing required secondary tensor; fall back cleanly!
                if (!sec_packed) {
                    pack_ok = false;
                }
            }

            if (pack_ok) {
                OrtGpuRunResult zres{};
                if (m_ort.run_model_gpu_zerocopy(
                        m_device.Get(), ctx, model_path,
                        in_c, in_h, in_w,
                        sec_packed, spec.secondary_ch,
                        extras, zres) && zres.output_view.d3d11_srv) {

                    ScopedKeyedMutex kmo(zres.output_view.keyed_mutex);
                    if (kmo.ok()) {
                        CBOrtBridge cbo = cb;
                        cbo.tensor_w     = zres.out_w;
                        cbo.tensor_h     = zres.out_h;
                        cbo.channels     = zres.out_c;
                        cbo.post_mode    = post_mode;
                        cbo.is_fp16      = zres.out_is_fp16 ? 1u : 0u;
                        cbo.packed_tex_w = zres.output_view.packed_tex_w;

                        // Pure GPU range probe (slots 0..15: Depth EMA curr/prev; slot 16: Matte whole-tensor min/max)
                        if (post_mode == 1u || post_mode == 2u) {
                            ID3D11ShaderResourceView*  esrvs[2] = { nullptr, zres.output_view.d3d11_srv };
                            ID3D11UnorderedAccessView* euavs[3] = { nullptr, nullptr, m_depth_ema_uav.Get() };
                            if (!dispatch_cs_groups_locked(ctx, guard, m_cs_depth_ema_range.Get(), &cbo, sizeof(cbo),
                                                           esrvs, 2, euavs, 3, 1u, 1u, 1u, false)) {
                                return false;
                            }
                            if (post_mode == 1u) {
                                auto& es = m_depth_ema_slots[ema_slot_idx];
                                es.owner      = m_owner;
                                es.last_frame = extras.frame;
                                es.width      = canvas_w;
                                es.height     = canvas_h;
                                es.model      = model_path;
                                es.tick       = ++m_tick;
                                es.valid      = true;
                            }
                        }

                        ID3D11ShaderResourceView*  usrvs[4] = { src_srv, zres.output_view.d3d11_srv, m_depth_ema_srv.Get(), aux_srv };
                        ID3D11UnorderedAccessView* uuavs[2] = { nullptr, dst_uav };
                        const uint32_t disp_w = (post_mode == 3u) ? tile.w : canvas_w;
                        const uint32_t disp_h = (post_mode == 3u) ? tile.h : canvas_h;
                        return dispatch_cs_2d_locked(ctx, guard, m_cs_unpack_nchw.Get(), &cbo, sizeof(cbo),
                                                     usrvs, 4, uuavs, 2, disp_w, disp_h, (post_mode == 8u));
                    }
                }
            }
        }
    }

    // PATH B: Graceful Fallback — SIMD AVX2/F16C + 3-Slot Async Staging Ring
    if (!ensure_staging_ring_locked(m_staging_in[0], in_elems, spec.in_is_fp16, true)) {
        return false;
    }

    auto readback_packed_ring = [&](PackedStagingRing& ring, uint32_t elem_cnt, bool is_fp16, std::vector<uint8_t>& host_bytes) -> bool {
        const uint32_t words    = is_fp16 ? ((elem_cnt + 1u) >> 1u) : elem_cnt;
        const uint32_t used_row = (std::max)(div_ceil_u32(words, ring.tex_w), 1u);
        const uint32_t slot     = ring.cursor;
        ring.cursor             = (ring.cursor + 1u) % kStagingRingSlots;

        D3D11_BOX box{ 0, 0, 0, ring.tex_w, used_row, 1 };
        ctx->CopySubresourceRegion(ring.staging[slot].Get(), 0, 0, 0, 0, ring.gpu_tex.Get(), 0, &box);
        ++m_frame_readbacks;

        // Non-blocking DO_NOT_WAIT probe with bounded backoff before final synchronous map
        D3D11_MAPPED_SUBRESOURCE mapped{};
        HRESULT hr = DXGI_ERROR_WAS_STILL_DRAWING;
        for (int spin = 0; spin < 8; ++spin) {
            hr = ctx->Map(ring.staging[slot].Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped);
            if (hr != DXGI_ERROR_WAS_STILL_DRAWING) break;
            if (spin == 0) ctx->Flush();
            Sleep(0);
        }
        if (hr == DXGI_ERROR_WAS_STILL_DRAWING) {
            hr = ctx->Map(ring.staging[slot].Get(), 0, D3D11_MAP_READ, 0, &mapped);
        }
        if (FAILED(hr)) return false;

        const size_t total_bytes = static_cast<size_t>(words) * 4u;
        host_bytes.resize(total_bytes);
        const auto* src_base = static_cast<const uint8_t*>(mapped.pData);
        const size_t row_bytes = static_cast<size_t>(ring.tex_w) * 4u;
        size_t copied = 0;
        for (uint32_t r = 0; r < used_row && copied < total_bytes; ++r) {
            const size_t n = (std::min)(row_bytes, total_bytes - copied);
            std::memcpy(host_bytes.data() + copied, src_base + static_cast<size_t>(r) * mapped.RowPitch, n);
            copied += n;
        }
        ctx->Unmap(ring.staging[slot].Get(), 0);
        return true;
    };

    cb.packed_tex_w = m_staging_in[0].tex_w;
    const uint32_t in0_words = spec.in_is_fp16 ? ((in_elems + 1u) >> 1u) : in_elems;
    {
        ID3D11ShaderResourceView*  srvs[4] = { src_srv, nullptr, nullptr, aux_srv };
        ID3D11UnorderedAccessView* uavs[1] = { m_staging_in[0].uav.Get() };
        if (!dispatch_cs_groups_locked(ctx, guard, m_cs_pack_nchw.Get(), &cb, sizeof(cb),
                                       srvs, 4, uavs, 1, div_ceil_u32(in0_words, 256u), 1u, 1u, true)) {
            return false;
        }
    }

    std::vector<uint8_t> host_in0;
    if (!readback_packed_ring(m_staging_in[0], in_elems, spec.in_is_fp16, host_in0)) {
        return false;
    }

    std::vector<uint8_t> host_in1;
    if (spec.has_secondary_in) {
        const uint32_t sec_c     = (std::max)(spec.secondary_ch, 1u);
        const uint32_t sec_elems = sec_c * in_h * in_w;
        // V12: Required secondary input prep failure must fail ONNX call cleanly rather than feeding zeros!
        if (!ensure_staging_ring_locked(m_staging_in[1], sec_elems, spec.secondary_is_fp16, true)) {
            return false;
        }
        CBOrtBridge cb1 = cb;
        cb1.channels     = sec_c;
        cb1.is_fp16      = spec.secondary_is_fp16 ? 1u : 0u;
        cb1.packed_tex_w = m_staging_in[1].tex_w;
        cb1.post_mode    = spec.secondary_is_mask ? 4u : 0u;
        const uint32_t sec_words = spec.secondary_is_fp16 ? ((sec_elems + 1u) >> 1u) : sec_elems;
        ID3D11ShaderResourceView* s0 = spec.secondary_is_mask ? src_srv : (aux_srv ? aux_srv : src_srv);
        ID3D11ShaderResourceView* s3 = spec.secondary_is_mask ? aux_srv : nullptr;
        ID3D11ShaderResourceView*  srvs[4] = { s0, nullptr, nullptr, s3 };
        ID3D11UnorderedAccessView* uavs[1] = { m_staging_in[1].uav.Get() };
        if (!dispatch_cs_groups_locked(ctx, guard, m_cs_pack_nchw.Get(), &cb1, sizeof(cb1),
                                       srvs, 4, uavs, 1, div_ceil_u32(sec_words, 256u), 1u, 1u, true)) {
            return false;
        }
        if (!readback_packed_ring(m_staging_in[1], sec_elems, spec.secondary_is_fp16, host_in1) || host_in1.empty()) {
            return false;
        }
    }

    std::vector<uint8_t> host_out;
    uint32_t out_c = 1u, out_h = 0u, out_w = 0u;
    bool out_fp16 = false;
    float p02 = 0.0f, p98 = 1.0f;
    if (!m_ort.run_model_cpu_fallback(
            model_path, m_device.Get(),
            host_in0.data(), host_in0.size(), spec.in_is_fp16,
            in_c, in_h, in_w,
            host_in1.empty() ? nullptr : host_in1.data(), host_in1.size(), spec.secondary_is_fp16, spec.secondary_ch,
            extras,
            host_out, out_c, out_h, out_w, out_fp16, p02, p98)) {
        return false;
    }

    const uint32_t out_elems = out_c * out_h * out_w;
    if (out_elems == 0 || !ensure_staging_ring_locked(m_staging_out, out_elems, out_fp16, false)) {
        return false;
    }

    const uint32_t out_words = out_fp16 ? ((out_elems + 1u) >> 1u) : out_elems;
    const uint32_t out_rows  = (std::max)(div_ceil_u32(out_words, m_staging_out.tex_w), 1u);
    const uint32_t oslot     = m_staging_out.cursor;
    m_staging_out.cursor     = (m_staging_out.cursor + 1u) % kStagingRingSlots;

    D3D11_MAPPED_SUBRESOURCE omap{};
    if (FAILED(ctx->Map(m_staging_out.staging[oslot].Get(), 0, D3D11_MAP_WRITE, 0, &omap))) {
        return false;
    }
    auto* dst_base = static_cast<uint8_t*>(omap.pData);
    const size_t row_bytes = static_cast<size_t>(m_staging_out.tex_w) * 4u;
    size_t written = 0;
    for (uint32_t r = 0; r < out_rows && written < host_out.size(); ++r) {
        const size_t n = (std::min)(row_bytes, host_out.size() - written);
        std::memcpy(dst_base + static_cast<size_t>(r) * omap.RowPitch, host_out.data() + written, n);
        written += n;
    }
    ctx->Unmap(m_staging_out.staging[oslot].Get(), 0);

    D3D11_BOX obox{ 0, 0, 0, m_staging_out.tex_w, out_rows, 1 };
    ctx->CopySubresourceRegion(m_staging_out.gpu_tex.Get(), 0, 0, 0, 0, m_staging_out.staging[oslot].Get(), 0, &obox);

    CBOrtBridge cbo = cb;
    cbo.tensor_w       = out_w;
    cbo.tensor_h       = out_h;
    cbo.channels       = out_c;
    cbo.post_mode      = post_mode;
    cbo.is_fp16        = out_fp16 ? 1u : 0u;
    cbo.packed_tex_w   = m_staging_out.tex_w;
    cbo.fallback_min   = p02;
    cbo.fallback_inv_r = (p98 - p02 > 1e-5f) ? (1.0f / (p98 - p02)) : 1.0f;

    if (post_mode == 1u || post_mode == 2u) {
        ID3D11ShaderResourceView*  esrvs[2] = { nullptr, m_staging_out.srv.Get() };
        ID3D11UnorderedAccessView* euavs[3] = { nullptr, nullptr, m_depth_ema_uav.Get() };
        if (!dispatch_cs_groups_locked(ctx, guard, m_cs_depth_ema_range.Get(), &cbo, sizeof(cbo),
                                       esrvs, 2, euavs, 3, 1u, 1u, 1u, false)) {
            return false;
        }
        if (post_mode == 1u) {
            auto& es = m_depth_ema_slots[ema_slot_idx];
            es.owner      = m_owner;
            es.last_frame = extras.frame;
            es.width      = canvas_w;
            es.height     = canvas_h;
            es.model      = model_path;
            es.tick       = ++m_tick;
            es.valid      = true;
        }
    }

    ID3D11ShaderResourceView*  usrvs[4] = { src_srv, m_staging_out.srv.Get(), m_depth_ema_srv.Get(), aux_srv };
    ID3D11UnorderedAccessView* uuavs[2] = { nullptr, dst_uav };
    const uint32_t disp_w = (post_mode == 3u) ? tile.w : canvas_w;
    const uint32_t disp_h = (post_mode == 3u) ? tile.h : canvas_h;
    return dispatch_cs_2d_locked(ctx, guard, m_cs_unpack_nchw.Get(), &cbo, sizeof(cbo),
                                 usrvs, 4, uuavs, 2, disp_w, disp_h, (post_mode == 8u));
}

bool GpuEngine::try_run_onnx_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    const std::wstring& model_path,
    ID3D11ShaderResourceView* src_srv,
    ID3D11ShaderResourceView* aux_srv,
    ID3D11UnorderedAccessView* dst_uav,
    uint32_t tex_w, uint32_t tex_h,
    uint32_t post_mode,
    bool imagenet_norm,
    bool allow_tiling,
    uint32_t tile_size,
    uint32_t tile_overlap,
    uint32_t mask_mode,
    const float box_rect[4],
    const OrtRunExtras& extras) {
    if (model_path.empty() || !src_srv || !dst_uav) return false;

    OrtModelSpec spec{};
    if (!m_ort.prepare_model(model_path, m_device.Get(), tex_w, tex_h, allow_tiling, tile_size, spec)) {
        return false;
    }

    // 512px Overlap-Tiled 4K/8K Super-Resolution with Raised-Cosine Hanning Blending!
    const bool needs_tiling = allow_tiling && (post_mode == 0u) &&
                              (tex_w > spec.in_width || tex_h > spec.in_height);
    if (needs_tiling) {
        const auto tiles = build_tile_grid(tex_w, tex_h, spec.in_width, spec.in_height, tile_overlap);
        if (tiles.size() > 1u) {
            ScopedTex accum = acquire_tex_locked(tex_w, tex_h, DXGI_FORMAT_R32G32B32A32_FLOAT);
            if (!accum) return false;

            CBOrtBridge cb_clr{};
            cb_clr.tex_w = tex_w;
            cb_clr.tex_h = tex_h;
            {
                ID3D11UnorderedAccessView* uavs[2] = { nullptr, accum->uav.Get() };
                dispatch_cs_2d_locked(ctx, guard, m_cs_tile_clear.Get(), &cb_clr, sizeof(cb_clr),
                                      nullptr, 0, uavs, 2, tex_w, tex_h, false);
            }

            for (const auto& tr : tiles) {
                if (!run_single_onnx_tile_locked(
                        ctx, guard, model_path, spec,
                        src_srv, aux_srv, accum->uav.Get(),
                        tex_w, tex_h, tr, tile_overlap,
                        3u, imagenet_norm, mask_mode, box_rect, extras)) {
                    return false;
                }
            }

            // Finalize Hanning weighted average into dst_uav preserving src alpha!
            ID3D11ShaderResourceView*  fsrvs[4] = { src_srv, nullptr, nullptr, accum->srv.Get() };
            ID3D11UnorderedAccessView* fuavs[2] = { nullptr, dst_uav };
            dispatch_cs_2d_locked(ctx, guard, m_cs_tile_finalize.Get(), &cb_clr, sizeof(cb_clr),
                                  fsrvs, 4, fuavs, 2, tex_w, tex_h, false);
            return true;
        }
    }

    TileRect full_tile{ 0u, 0u, tex_w, tex_h, 0u };
    return run_single_onnx_tile_locked(
        ctx, guard, model_path, spec,
        src_srv, aux_srv, dst_uav,
        tex_w, tex_h, full_tile, 0u,
        post_mode, imagenet_norm, mask_mode, box_rect, extras);
}

bool GpuEngine::run_anime4k_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
    uint32_t w, uint32_t h, int frame, const Anime4KParams& p) {
    if (!src_srv || !dst_uav) return false;

    const uint32_t max_edge = smartfx_max_infer_long_edge();
    const uint32_t tile_sz  = static_cast<uint32_t>(clamp_i(p.tile_size, 64, static_cast<int>((std::min)(1024u, max_edge))));
    const uint32_t tile_ov  = static_cast<uint32_t>(clamp_i(p.tile_overlap, 0, 128));
    const DXGI_FORMAT neural_fmt = smartfx_neural_work_format();

    if (!p.onnx_path.empty()) {
        OrtRunExtras ex{};
        ex.frame = frame;
        ex.owner = { m_owner.effect, m_owner.object, m_owner.scene, m_owner.reference };
        if (try_run_onnx_locked(ctx, guard, p.onnx_path, src_srv, nullptr, dst_uav,
                                w, h, 0u, false, true, tile_sz, tile_ov, 0u, nullptr, ex)) {
            return true;
        }
    }

    const int passes = clamp_i(p.passes, 1, 2);

    // Built-in GPU Anime4K-v4 CNN (supports optional 512px Hanning overlap-tiled 4K path too!)
    if (p.force_tiled && (w > tile_sz || h > tile_sz)) {
        const auto tiles = build_tile_grid(w, h, tile_sz, tile_sz, tile_ov);
        ScopedTex accum      = acquire_tex_locked(w, h, DXGI_FORMAT_R32G32B32A32_FLOAT);
        ScopedTex tile_in    = acquire_tex_locked(tile_sz, tile_sz, m_input_format != DXGI_FORMAT_UNKNOWN ? m_input_format : DXGI_FORMAT_R16G16B16A16_FLOAT);
        ScopedTex tile_feat0 = acquire_tex_locked(tile_sz, tile_sz, neural_fmt);
        ScopedTex tile_feat1 = acquire_tex_locked(tile_sz, tile_sz, neural_fmt);
        ScopedTex tile_out   = acquire_tex_locked(tile_sz, tile_sz, neural_fmt);
        ScopedTex tile_mid;
        if (passes >= 2) {
            tile_mid = acquire_tex_locked(tile_sz, tile_sz, neural_fmt);
        }

        if (accum && tile_in && tile_feat0 && tile_feat1 && tile_out && (passes < 2 || tile_mid)) {
            CBOrtBridge cb_clr{};
            cb_clr.tex_w = w;
            cb_clr.tex_h = h;
            ID3D11UnorderedAccessView* cuavs[2] = { nullptr, accum->uav.Get() };
            if (!dispatch_cs_2d_locked(ctx, guard, m_cs_tile_clear.Get(), &cb_clr, sizeof(cb_clr),
                                       nullptr, 0, cuavs, 2, w, h, false)) {
                return false;
            }

            for (const auto& tr : tiles) {
                // 1. Copy tile sub-rect into bounded tile_in (VRAM capped at 512x512!)
                D3D11_BOX sbox{ tr.x, tr.y, 0, tr.x + tr.w, tr.y + tr.h, 1 };
                ID3D11Resource* src_res = nullptr;
                src_srv->GetResource(&src_res);
                if (src_res) {
                    ctx->CopySubresourceRegion(tile_in->tex.Get(), 0, 0, 0, 0, src_res, 0, &sbox);
                    src_res->Release();
                }

                // 2. Run multi-pass Anime4K CNN on bounded tile (exact parity with untiled path)
                ID3D11ShaderResourceView* cur_tile_src = tile_in->srv.Get();
                for (int pass = 0; pass < passes; ++pass) {
                    const bool is_last_pass = (pass == passes - 1);
                    ID3D11UnorderedAccessView* cur_tile_dst = is_last_pass ? tile_out->uav.Get() : tile_mid->uav.Get();

                    CBAnime4K cb{};
                    cb.width     = tr.w;
                    cb.height    = tr.h;
                    cb.strength  = clamp_f(p.strength, 0.0f, 4.0f) * (pass == 0 ? 1.0f : 0.70f);
                    cb.line_thin = clamp_f(p.line_thin, 0.0f, 2.0f);
                    cb.deblur    = clamp_f(p.deblur, 0.0f, 3.0f);
                    cb.anti_ring = clamp_f(p.anti_ring, 0.0f, 1.0f);
                    cb.pass_idx  = static_cast<uint32_t>(pass);

                    ID3D11ShaderResourceView*  fsrvs[1] = { cur_tile_src };
                    ID3D11UnorderedAccessView* fuavs[2] = { tile_feat0->uav.Get(), tile_feat1->uav.Get() };
                    if (!dispatch_cs_2d_locked(ctx, guard, m_cs_anime4k_feat.Get(), &cb, sizeof(cb),
                                               fsrvs, 1, fuavs, 2, tr.w, tr.h, false)) {
                        return false;
                    }
                    ID3D11ShaderResourceView*  rsrvs[3] = { cur_tile_src, tile_feat0->srv.Get(), tile_feat1->srv.Get() };
                    ID3D11UnorderedAccessView* ruavs[1] = { cur_tile_dst };
                    if (!dispatch_cs_2d_locked(ctx, guard, m_cs_anime4k_recon.Get(), &cb, sizeof(cb),
                                               rsrvs, 3, ruavs, 1, tr.w, tr.h, false)) {
                        return false;
                    }
                    if (!is_last_pass) {
                        cur_tile_src = tile_mid->srv.Get();
                    }
                }

                // 3. Direct HDR Hanning accumulate from tile_out[0..tr.w, 0..tr.h) via integer Load (zero UV stretch, zero HDR clip!)
                CBOrtBridge cb_u{};
                cb_u.tex_w      = w;
                cb_u.tex_h      = h;
                cb_u.post_mode  = 5u;
                cb_u.tile_x     = tr.x;
                cb_u.tile_y     = tr.y;
                cb_u.tile_w     = tr.w;
                cb_u.tile_h     = tr.h;
                cb_u.overlap    = tile_ov;
                cb_u.edge_flags = tr.edge_flags;
                ID3D11ShaderResourceView*  usrvs[4] = { src_srv, nullptr, nullptr, tile_out->srv.Get() };
                ID3D11UnorderedAccessView* uuavs[2] = { nullptr, accum->uav.Get() };
                if (!dispatch_cs_2d_locked(ctx, guard, m_cs_unpack_nchw.Get(), &cb_u, sizeof(cb_u),
                                           usrvs, 4, uuavs, 2, tr.w, tr.h, false)) {
                    return false;
                }
            }

            ID3D11ShaderResourceView*  fin_srvs[4] = { src_srv, nullptr, nullptr, accum->srv.Get() };
            ID3D11UnorderedAccessView* fin_uavs[2] = { nullptr, dst_uav };
            return dispatch_cs_2d_locked(ctx, guard, m_cs_tile_finalize.Get(), &cb_clr, sizeof(cb_clr),
                                         fin_srvs, 4, fin_uavs, 2, w, h, false);
        }
    }

    ScopedTex feat0 = acquire_tex_locked(w, h, neural_fmt);
    ScopedTex feat1 = acquire_tex_locked(w, h, neural_fmt);
    if (!feat0 || !feat1) return false;

    ScopedTex mid_tex;
    if (passes >= 2) {
        mid_tex = acquire_tex_locked(w, h, neural_fmt);
        if (!mid_tex) return false;
    }

    ID3D11ShaderResourceView* cur_src = src_srv;
    for (int pass = 0; pass < passes; ++pass) {
        const bool is_last = (pass == passes - 1);
        ID3D11UnorderedAccessView* cur_dst = is_last ? dst_uav : mid_tex->uav.Get();

        CBAnime4K cb{};
        cb.width     = w;
        cb.height    = h;
        cb.strength  = clamp_f(p.strength, 0.0f, 4.0f) * (pass == 0 ? 1.0f : 0.70f);
        cb.line_thin = clamp_f(p.line_thin, 0.0f, 2.0f);
        cb.deblur    = clamp_f(p.deblur, 0.0f, 3.0f);
        cb.anti_ring = clamp_f(p.anti_ring, 0.0f, 1.0f);
        cb.pass_idx  = static_cast<uint32_t>(pass);
        cb.pad0      = 0.0f;

        ID3D11ShaderResourceView*  f_srvs[1] = { cur_src };
        ID3D11UnorderedAccessView* f_uavs[2] = { feat0->uav.Get(), feat1->uav.Get() };
        if (!dispatch_cs_2d_locked(ctx, guard, m_cs_anime4k_feat.Get(), &cb, sizeof(cb),
                                   f_srvs, 1, f_uavs, 2, w, h, false)) {
            return false;
        }

        ID3D11ShaderResourceView*  r_srvs[3] = { cur_src, feat0->srv.Get(), feat1->srv.Get() };
        ID3D11UnorderedAccessView* r_uavs[1] = { cur_dst };
        if (!dispatch_cs_2d_locked(ctx, guard, m_cs_anime4k_recon.Get(), &cb, sizeof(cb),
                                   r_srvs, 3, r_uavs, 1, w, h, false)) {
            return false;
        }

        if (!is_last) {
            cur_src = mid_tex->srv.Get();
        }
    }
    return true;
}

bool GpuEngine::run_depth_relight_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
    uint32_t w, uint32_t h, int frame, const DepthRelightParams& p) {
    if (!src_srv || !dst_uav) return false;

    if (!ensure_shared_surface_locked(m_shared_depth, w, h) ||
        !ensure_shared_surface_locked(m_shared_normal, w, h)) {
        return false;
    }

    const DXGI_FORMAT neural_fmt = smartfx_neural_work_format();
    ScopedTex depth_a = acquire_tex_locked(w, h, neural_fmt);
    ScopedTex depth_b = acquire_tex_locked(w, h, neural_fmt);
    if (!depth_a || !depth_b) return false;

    bool used_onnx = false;
    if (!p.onnx_path.empty()) {
        OrtRunExtras ex{};
        ex.frame = frame;
        ex.owner = { m_owner.effect, m_owner.object, m_owner.scene, m_owner.reference };
        used_onnx = try_run_onnx_locked(ctx, guard, p.onnx_path, src_srv, nullptr, depth_a->uav.Get(),
                                        w, h, 1u, true, false, 512u, 0u, 0u, nullptr, ex);
    }

    if (!used_onnx) {
        CBDepthPyramid cb_p{};
        cb_p.width         = w;
        cb_p.height        = h;
        cb_p.depth_scale   = clamp_f(p.depth_scale, 0.1f, 4.0f);
        cb_p.perspective_w = 0.75f;
        cb_p.focus_w       = 0.85f;
        cb_p.blur_radius   = 6.0f;
        cb_p.edge_sigma    = 0.16f;
        cb_p.step_stride   = 2u;

        ID3D11ShaderResourceView*  cue_srvs[1] = { src_srv };
        ID3D11UnorderedAccessView* cue_uavs[1] = { depth_a->uav.Get() };
        dispatch_cs_2d_locked(ctx, guard, m_cs_depth_cues.Get(), &cb_p, sizeof(cb_p),
                              cue_srvs, 1, cue_uavs, 1, w, h, false);

        const uint32_t strides[2] = { 3u, 1u };
        const float    radii[2]   = { 6.0f, 4.0f };
        for (int sc = 0; sc < 2; ++sc) {
            cb_p.step_stride = strides[sc];
            cb_p.blur_radius = radii[sc];

            ID3D11ShaderResourceView*  h_srvs[2] = { depth_a->srv.Get(), src_srv };
            ID3D11UnorderedAccessView* h_uavs[1] = { depth_b->uav.Get() };
            dispatch_cs_2d_locked(ctx, guard, m_cs_depth_blur_h.Get(), &cb_p, sizeof(cb_p),
                                  h_srvs, 2, h_uavs, 1, w, h, false);

            ID3D11ShaderResourceView*  v_srvs[2] = { depth_b->srv.Get(), src_srv };
            ID3D11UnorderedAccessView* v_uavs[1] = { depth_a->uav.Get() };
            dispatch_cs_2d_locked(ctx, guard, m_cs_depth_blur_v.Get(), &cb_p, sizeof(cb_p),
                                  v_srvs, 2, v_uavs, 1, w, h, false);
        }
    }

    // Edge-Aware Bilateral/Guided Temporal Stabilization (eliminates frame-to-frame depth & normal flicker!)
    ID3D11ShaderResourceView* depth_for_refine = depth_a->srv.Get();
    const float stab_str = clamp_f(p.temporal_stab, 0.0f, 0.90f);
    auto& hist = history_locked(AiOp::DepthRelight, frame, w, h, p.onnx_path, false);
    if (stab_str > 0.001f &&
        ensure_shared_surface_locked(hist.next, w, h, neural_fmt) &&
        ensure_shared_surface_locked(hist.next_guide, w, h, m_input_format)) {
        const bool seq_valid = hist.prev.valid && hist.prev_guide.valid;
        CBTemporalStab cb_t{};
        cb_t.width         = w;
        cb_t.height        = h;
        cb_t.mode          = 0u;
        cb_t.valid_history = seq_valid ? 1u : 0u;
        cb_t.strength      = stab_str;
        cb_t.sigma_color   = 0.14f;
        cb_t.sigma_signal  = 0.18f;
        cb_t.clamp_gamma   = 2.00f;

        ID3D11ShaderResourceView*  tsrvs[4] = {
            src_srv,
            seq_valid ? hist.prev_guide.srv.Get() : src_srv,
            depth_a->srv.Get(),
            seq_valid ? hist.prev.srv.Get() : depth_a->srv.Get()
        };
        ID3D11UnorderedAccessView* tuavs[1] = { depth_b->uav.Get() };
        dispatch_cs_2d_locked(ctx, guard, m_cs_temporal_stab.Get(), &cb_t, sizeof(cb_t),
                              tsrvs, 4, tuavs, 1, w, h, false);

        // Persist stabilized depth + RGB guide for next frame
        ctx->CopySubresourceRegion(hist.next.tex.Get(), 0, 0, 0, 0, depth_b->tex.Get(), 0, nullptr);
        ID3D11Resource* src_res = nullptr;
        src_srv->GetResource(&src_res);
        if (src_res) {
            ctx->CopySubresourceRegion(hist.next_guide.tex.Get(), 0, 0, 0, 0, src_res, 0, nullptr);
            src_res->Release();
        }
        hist.next.valid       = true;
        hist.next_guide.valid = true;
        depth_for_refine         = depth_b->srv.Get();
    }

    CBDepthRelight cb_r{};
    cb_r.width           = w;
    cb_r.height          = h;
    cb_r.output_mode     = static_cast<uint32_t>(clamp_i(p.output_mode, 0, 3));
    cb_r.depth_scale     = clamp_f(p.depth_scale, 0.1f, 4.0f);
    cb_r.normal_strength = clamp_f(p.normal_strength, 0.0f, 24.0f);
    cb_r.light_x         = clamp_f(p.light_x, -10.0f, 10.0f);
    cb_r.light_y         = clamp_f(p.light_y, -10.0f, 10.0f);
    cb_r.light_z         = clamp_f(p.light_z, 0.05f, 10.0f);
    cb_r.light_r         = clamp_f(p.light_r, 0.0f, 16.0f);
    cb_r.light_g         = clamp_f(p.light_g, 0.0f, 16.0f);
    cb_r.light_b         = clamp_f(p.light_b, 0.0f, 16.0f);
    cb_r.light_intensity = clamp_f(p.light_intensity, 0.0f, 16.0f);
    cb_r.rim_light       = clamp_f(p.rim_light, 0.0f, 8.0f);
    cb_r.ambient_floor   = clamp_f(p.ambient_floor, 0.0f, 4.0f);
    cb_r.fog_density     = clamp_f(p.fog_density, 0.0f, 8.0f);
    cb_r.frame_idx       = static_cast<uint32_t>(frame >= 0 ? frame : 0);
    cb_r.fog_r           = clamp_f(p.fog_r, 0.0f, 16.0f);
    cb_r.fog_g           = clamp_f(p.fog_g, 0.0f, 16.0f);
    cb_r.fog_b           = clamp_f(p.fog_b, 0.0f, 16.0f);
    cb_r.pad1            = 0.0f;

    ID3D11ShaderResourceView*  ref_srvs[2] = { src_srv, depth_for_refine };
    ID3D11UnorderedAccessView* ref_uavs[2] = { m_shared_depth.uav.Get(), m_shared_normal.uav.Get() };
    dispatch_cs_2d_locked(ctx, guard, m_cs_depth_refine.Get(), &cb_r, sizeof(cb_r),
                          ref_srvs, 2, ref_uavs, 2, w, h, false);

    m_shared_depth.frame_id  = static_cast<uint64_t>(frame >= 0 ? frame : 0);
    m_depth_stamp = aul2box_bus::current_render;
    m_shared_depth.valid     = true;
    m_shared_normal.frame_id = static_cast<uint64_t>(frame >= 0 ? frame : 0);
    m_shared_normal.valid    = true;

    ID3D11ShaderResourceView*  lit_srvs[3] = { src_srv, m_shared_depth.srv.Get(), m_shared_normal.srv.Get() };
    ID3D11UnorderedAccessView* lit_uavs[1] = { dst_uav };
    dispatch_cs_2d_locked(ctx, guard, m_cs_depth_relight.Get(), &cb_r, sizeof(cb_r),
                          lit_srvs, 3, lit_uavs, 1, w, h, false);
    return true;
}

bool GpuEngine::run_matting_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
    uint32_t w, uint32_t h, int frame, const SmartMattingParams& p) {
    if (!src_srv || !dst_uav) return false;

    if (!ensure_shared_surface_locked(m_shared_matte, w, h)) {
        return false;
    }

    const DXGI_FORMAT neural_fmt = smartfx_neural_work_format();
    ScopedTex bg_stats   = acquire_tex_locked(4u, 1u, DXGI_FORMAT_R32G32B32A32_FLOAT);
    ScopedTex coarse_tex = acquire_tex_locked(w, h, neural_fmt);
    ScopedTex stab_tex   = acquire_tex_locked(w, h, neural_fmt);
    ScopedTex ab_tex     = acquire_tex_locked(w, h, neural_fmt);
    if (!bg_stats || !coarse_tex || !stab_tex || !ab_tex) return false;

    CBMatting cb{};
    cb.width         = w;
    cb.height        = h;
    cb.output_mode   = static_cast<uint32_t>(clamp_i(p.output_mode, 0, 2));
    cb.sensitivity   = clamp_f(p.sensitivity, 0.05f, 8.0f);
    cb.threshold     = clamp_f(p.threshold, 0.02f, 0.95f);
    cb.softness      = clamp_f(p.softness, 0.01f, 0.80f);
    cb.guided_radius = static_cast<float>(clamp_i(p.guided_radius, 1, 6));
    cb.edge_refine   = clamp_f(p.edge_refine, 0.0f, 1.0f);
    cb.center_prior  = clamp_f(p.center_prior, 0.0f, 1.0f);
    cb.decontaminate = clamp_f(p.decontaminate, 0.0f, 1.0f);
    cb.guided_eps    = 0.0025f;
    cb.prompt_active = p.use_prompt ? 1.0f : 0.0f;
    cb.prompt_x      = clamp_f(p.prompt_x, 0.0f, 1.0f);
    cb.prompt_y      = clamp_f(p.prompt_y, 0.0f, 1.0f);
    cb.prompt_radius = (p.prompt_box_w > 0.01f || p.prompt_box_h > 0.01f)
        ? (std::max)(p.prompt_box_w, p.prompt_box_h) : 0.30f;
    cb.prompt_label  = (p.prompt_label >= 0.5f) ? 1.0f : 0.0f;

    {
        ID3D11ShaderResourceView*  srvs[1] = { src_srv };
        ID3D11UnorderedAccessView* uavs[1] = { bg_stats->uav.Get() };
        dispatch_cs_groups_locked(ctx, guard, m_cs_matte_border.Get(), &cb, sizeof(cb),
                                  srvs, 1, uavs, 1, 1u, 1u, 1u, false);
    }

    // Stage 2: Optional ONNX RVM (recurrent r1..r4) / SAM2 (interactive prompts) / BiRefNet / MODNet, or GPU salience
    bool used_onnx = false;
    if (!p.onnx_path.empty()) {
        OrtRunExtras ex{};
        ex.frame               = frame;
        ex.owner               = { m_owner.effect, m_owner.object, m_owner.scene, m_owner.reference };
        ex.prefer_matte_output = true;
        ex.reset_recurrent     = p.reset_recurrent;
        ex.downsample_ratio    = p.downsample_ratio;
        ex.use_prompt          = p.use_prompt;
        ex.prompt_x            = clamp_f(p.prompt_x, 0.0f, 1.0f);
        ex.prompt_y            = clamp_f(p.prompt_y, 0.0f, 1.0f);
        ex.prompt_label        = p.prompt_label;
        ex.prompt_box_w        = clamp_f(p.prompt_box_w, 0.0f, 1.0f);
        ex.prompt_box_h        = clamp_f(p.prompt_box_h, 0.0f, 1.0f);
        used_onnx = try_run_onnx_locked(ctx, guard, p.onnx_path, src_srv, nullptr, coarse_tex->uav.Get(),
                                        w, h, 2u, true, false, 512u, 0u, 0u, nullptr, ex);
    }
    if (!used_onnx) {
        ID3D11ShaderResourceView*  srvs[2] = { src_srv, bg_stats->srv.Get() };
        ID3D11UnorderedAccessView* uavs[1] = { coarse_tex->uav.Get() };
        dispatch_cs_2d_locked(ctx, guard, m_cs_matte_salience.Get(), &cb, sizeof(cb),
                              srvs, 2, uavs, 1, w, h, false);
    }

    // Stage 2.5: Edge-Aware Bilateral Temporal Stabilization for rock-steady anti-flicker mattes!
    ID3D11ShaderResourceView* matte_for_guided = coarse_tex->srv.Get();
    const float stab_str = clamp_f(p.temporal_stab, 0.0f, 0.90f);
    auto& hist = history_locked(AiOp::SmartMatting, frame, w, h, p.onnx_path, p.reset_recurrent);
    if (stab_str > 0.001f &&
        ensure_shared_surface_locked(hist.next, w, h, neural_fmt) &&
        ensure_shared_surface_locked(hist.next_guide, w, h, m_input_format)) {
        const bool seq_valid = hist.prev.valid && hist.prev_guide.valid;
        CBTemporalStab cb_t{};
        cb_t.width         = w;
        cb_t.height        = h;
        cb_t.mode          = 1u;
        cb_t.valid_history = seq_valid ? 1u : 0u;
        cb_t.strength      = stab_str;
        cb_t.sigma_color   = 0.13f;
        cb_t.sigma_signal  = 0.18f;
        cb_t.clamp_gamma   = 1.90f;

        ID3D11ShaderResourceView*  tsrvs[4] = {
            src_srv,
            seq_valid ? hist.prev_guide.srv.Get() : src_srv,
            coarse_tex->srv.Get(),
            seq_valid ? hist.prev.srv.Get() : coarse_tex->srv.Get()
        };
        ID3D11UnorderedAccessView* tuavs[1] = { stab_tex->uav.Get() };
        dispatch_cs_2d_locked(ctx, guard, m_cs_temporal_stab.Get(), &cb_t, sizeof(cb_t),
                              tsrvs, 4, tuavs, 1, w, h, false);

        ctx->CopySubresourceRegion(hist.next.tex.Get(), 0, 0, 0, 0, stab_tex->tex.Get(), 0, nullptr);
        ID3D11Resource* src_res = nullptr;
        src_srv->GetResource(&src_res);
        if (src_res) {
            ctx->CopySubresourceRegion(hist.next_guide.tex.Get(), 0, 0, 0, 0, src_res, 0, nullptr);
            src_res->Release();
        }
        hist.next.valid       = true;
        hist.next_guide.valid = true;
        matte_for_guided         = stab_tex->srv.Get();
    }

    {
        ID3D11ShaderResourceView*  srvs[2] = { src_srv, matte_for_guided };
        ID3D11UnorderedAccessView* uavs[1] = { ab_tex->uav.Get() };
        if (!dispatch_cs_2d_locked(ctx, guard, m_cs_guided_ab.Get(), &cb, sizeof(cb),
                                   srvs, 2, uavs, 1, w, h, false)) {
            return false;
        }
    }

    {
        ID3D11ShaderResourceView*  srvs[3] = { src_srv, ab_tex->srv.Get(), bg_stats->srv.Get() };
        ID3D11UnorderedAccessView* uavs[2] = { dst_uav, m_shared_matte.uav.Get() };
        if (!dispatch_cs_2d_locked(ctx, guard, m_cs_guided_apply.Get(), &cb, sizeof(cb),
                                   srvs, 3, uavs, 2, w, h, false)) {
            return false;
        }
    }

    m_shared_matte.frame_id = static_cast<uint64_t>(frame >= 0 ? frame : 0);
    m_shared_matte.valid    = true;
    return true;
}

bool GpuEngine::run_denoise_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
    uint32_t w, uint32_t h, int frame, const JointDenoiseParams& p) {
    if (!src_srv || !dst_uav) return false;

    if (!p.onnx_path.empty()) {
        OrtRunExtras ex{};
        ex.frame = frame;
        ex.owner = { m_owner.effect, m_owner.object, m_owner.scene, m_owner.reference };
        if (try_run_onnx_locked(ctx, guard, p.onnx_path, src_srv, nullptr, dst_uav,
                                w, h, 0u, false, true, 512u, 64u, 0u, nullptr, ex)) {
            return true;
        }
    }

    ScopedTex guide_tex = acquire_tex_locked(w, h, smartfx_neural_work_format());
    if (!guide_tex) return false;

    CBDenoise cb{};
    cb.width           = w;
    cb.height          = h;
    cb.strength        = clamp_f(p.strength, 0.0f, 3.0f);
    cb.sigma_luma      = clamp_f(p.sigma_luma, 0.01f, 2.0f);
    cb.sigma_chroma    = clamp_f(p.sigma_chroma, 0.01f, 2.5f);
    cb.search_radius   = static_cast<uint32_t>(clamp_i(p.search_radius, 1, 3));
    cb.detail_preserve = clamp_f(p.detail_preserve, 0.0f, 1.0f);
    cb.pad0            = 0.0f;

    {
        ID3D11ShaderResourceView*  srvs[1] = { src_srv };
        ID3D11UnorderedAccessView* uavs[1] = { guide_tex->uav.Get() };
        if (!dispatch_cs_2d_locked(ctx, guard, m_cs_denoise_guide.Get(), &cb, sizeof(cb),
                                   srvs, 1, uavs, 1, w, h, false)) {
            return false;
        }
    }

    {
        ID3D11ShaderResourceView*  srvs[2] = { src_srv, guide_tex->srv.Get() };
        ID3D11UnorderedAccessView* uavs[1] = { dst_uav };
        if (!dispatch_cs_2d_locked(ctx, guard, m_cs_joint_nlm.Get(), &cb, sizeof(cb),
                                   srvs, 2, uavs, 1, w, h, false)) {
            return false;
        }
    }

    return true;
}

bool GpuEngine::run_frame_interp_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
    uint32_t w, uint32_t h, int frame, const FrameInterpParams& p) {
    if (!src_srv || !dst_uav) return false;

    auto& hist = history_locked(AiOp::FrameInterp, frame, w, h, p.onnx_path, p.reset_history);
    if (!ensure_shared_surface_locked(hist.next, w, h, m_input_format)) return false;
    const bool has_prev = hist.prev.valid;
    ID3D11ShaderResourceView* img0_srv = has_prev ? hist.prev.srv.Get() : src_srv;
    ID3D11ShaderResourceView* img1_srv = src_srv;

    bool used_onnx = false;
    if (!p.onnx_path.empty()) {
        OrtRunExtras ex{};
        ex.frame    = frame;
        ex.owner    = { m_owner.effect, m_owner.object, m_owner.scene, m_owner.reference };
        ex.timestep = clamp_f(p.timestep, 0.0f, 1.0f);
        // V07: post_mode == 7u linearly interpolates alpha between prev (img0) and curr (img1) using timestep!
        used_onnx = try_run_onnx_locked(ctx, guard, p.onnx_path, img0_srv, img1_srv, dst_uav,
                                        w, h, 7u, false, false, 512u, 0u, 0u, nullptr, ex);
    }

    if (!used_onnx) {
        CBTemporalStab cb{};
        cb.width         = w;
        cb.height        = h;
        cb.valid_history = has_prev ? 1u : 0u;
        cb.timestep      = clamp_f(p.timestep, 0.0f, 1.0f);
        cb.strength      = clamp_f(p.blend_fallback, 0.0f, 1.0f);

        ID3D11ShaderResourceView*  srvs[2] = { img1_srv, img0_srv };
        ID3D11UnorderedAccessView* uavs[1] = { dst_uav };
        if (!dispatch_cs_2d_locked(ctx, guard, m_cs_frame_interp_fb.Get(), &cb, sizeof(cb),
                                   srvs, 2, uavs, 1, w, h, false)) {
            return false;
        }
    }

    // Store current frame as img0 for next sequential frame
    ID3D11Resource* src_res = nullptr;
    src_srv->GetResource(&src_res);
    if (src_res) {
        ctx->CopySubresourceRegion(hist.next.tex.Get(), 0, 0, 0, 0, src_res, 0, nullptr);
        src_res->Release();
        hist.next.valid = true;
    }
    return true;
}

bool GpuEngine::run_inpaint_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
    uint32_t w, uint32_t h, int frame, const InpaintParams& p) {
    if (!src_srv || !dst_uav) return false;

    const float hw = clamp_f(p.box_w, 0.01f, 1.0f) * 0.5f;
    const float hh = clamp_f(p.box_h, 0.01f, 1.0f) * 0.5f;
    const float box_rect[4] = {
        clamp_f(p.box_x - hw, 0.0f, 1.0f),
        clamp_f(p.box_y - hh, 0.0f, 1.0f),
        clamp_f(p.box_x + hw, 0.0f, 1.0f),
        clamp_f(p.box_y + hh, 0.0f, 1.0f)
    };
    const uint32_t mask_mode = static_cast<uint32_t>(clamp_i(p.mask_mode, 0, 2));
    ID3D11ShaderResourceView* mask_aux_srv = (mask_mode == 2u && m_shared_matte.valid)
        ? m_shared_matte.srv.Get() : nullptr;
    const uint32_t eff_mask_mode = (mask_mode == 2u && !mask_aux_srv) ? 0u : mask_mode;

    if (!p.onnx_path.empty()) {
        OrtRunExtras ex{};
        ex.frame = frame;
        ex.owner = { m_owner.effect, m_owner.object, m_owner.scene, m_owner.reference };
        // V06: post_mode == 8u writes A=1.0 inside inpainted hole and preserves exact input RGBA outside!
        if (try_run_onnx_locked(ctx, guard, p.onnx_path, src_srv, mask_aux_srv, dst_uav,
                                w, h, 8u, false, false, 512u, 0u, eff_mask_mode, box_rect, ex)) {
            return true;
        }
    }

    // Multi-scale GPU harmonic diffusion inpainting fallback
    const int iters = clamp_i(p.refine_iters, 1, 8);
    const DXGI_FORMAT neural_fmt = smartfx_neural_work_format();
    ScopedTex ping = acquire_tex_locked(w, h, neural_fmt);
    ScopedTex pong = acquire_tex_locked(w, h, neural_fmt);
    if (!ping || !pong) return false;

    ID3D11ShaderResourceView* cur_est = src_srv;
    for (int it = 0; it < iters; ++it) {
        const bool is_last = (it == iters - 1);
        const int stride = (std::max)(1, 1 << (std::min)(iters - 1 - it, 3));
        ID3D11UnorderedAccessView* out_u = is_last ? dst_uav : ((it & 1) == 0 ? ping->uav.Get() : pong->uav.Get());

        CBTemporalStab cb{};
        cb.width    = w;
        cb.height   = h;
        cb.mode     = (mask_mode == 2u && !mask_aux_srv) ? 0u : mask_mode;
        cb.strength = static_cast<float>(stride);
        cb.box_x0   = box_rect[0];
        cb.box_y0   = box_rect[1];
        cb.box_x1   = box_rect[2];
        cb.box_y1   = box_rect[3];

        ID3D11ShaderResourceView*  srvs[3] = { src_srv, cur_est, mask_aux_srv ? mask_aux_srv : src_srv };
        ID3D11UnorderedAccessView* uavs[1] = { out_u };
        if (!dispatch_cs_2d_locked(ctx, guard, m_cs_inpaint_fb.Get(), &cb, sizeof(cb),
                                   srvs, 3, uavs, 1, w, h, false)) {
            return false;
        }

        if (!is_last) {
            cur_est = ((it & 1) == 0) ? ping->srv.Get() : pong->srv.Get();
        }
    }
    return true;
}

bool GpuEngine::execute_command(ID3D11Texture2D* obj_tex, int frame, const AiCommand& cmd, int64_t owner) {
    if (!g_cfg_enabled.load(std::memory_order_relaxed)) return false;
    if (!obj_tex || cmd.op == AiOp::None) return true;

    const double cpu_t0_us = qpc_now_us();

    D3D11_TEXTURE2D_DESC desc{};
    obj_tex->GetDesc(&desc);
    if (desc.Width == 0 || desc.Height == 0 || desc.Width > kMaxTextureDim || desc.Height > kMaxTextureDim) {
        return false;
    }
    if (desc.SampleDesc.Count != 1 || desc.ArraySize != 1) {
        log_warn(L"[SmartFX.aux2] Unsupported MSAA or Texture2DArray host texture; skipping safely.");
        return false;
    }
    uint64_t pixels = 0;
    if (!checked_mul_u64(desc.Width, desc.Height, pixels) || pixels > kMaxTexturePixels) {
        return false;
    }

    DXGI_FORMAT work_fmt = DXGI_FORMAT_UNKNOWN;
    switch (desc.Format) {
        case DXGI_FORMAT_R16G16B16A16_FLOAT:
        case DXGI_FORMAT_R16G16B16A16_TYPELESS:
            work_fmt = DXGI_FORMAT_R16G16B16A16_FLOAT;
            break;
        case DXGI_FORMAT_R32G32B32A32_FLOAT:
        case DXGI_FORMAT_R32G32B32A32_TYPELESS:
            work_fmt = DXGI_FORMAT_R32G32B32A32_FLOAT;
            break;
        case DXGI_FORMAT_R16G16B16A16_UNORM:
            work_fmt = DXGI_FORMAT_R16G16B16A16_UNORM;
            break;
        case DXGI_FORMAT_R8G8B8A8_UNORM:
        case DXGI_FORMAT_R8G8B8A8_TYPELESS:
            work_fmt = DXGI_FORMAT_R8G8B8A8_UNORM;
            break;
        case DXGI_FORMAT_R10G10B10A2_UNORM:
        case DXGI_FORMAT_R10G10B10A2_TYPELESS:
            work_fmt = DXGI_FORMAT_R10G10B10A2_UNORM;
            break;
        default:
            log_warn(L"[SmartFX.aux2] Unsupported host texture DXGI_FORMAT; skipping GPU dispatch safely.");
            return false;
    }

    ComPtr<ID3D11Device> dev;
    obj_tex->GetDevice(dev.GetAddressOf());
    if (!dev) return false;

    UINT fmt_support = 0;
    const UINT req_flags = D3D11_FORMAT_SUPPORT_TEXTURE2D |
                           D3D11_FORMAT_SUPPORT_SHADER_SAMPLE |
                           D3D11_FORMAT_SUPPORT_TYPED_UNORDERED_ACCESS_VIEW;
    if (FAILED(dev->CheckFormatSupport(work_fmt, &fmt_support)) || (fmt_support & req_flags) != req_flags) {
        log_warn(L"[SmartFX.aux2] Host texture DXGI_FORMAT lacks CS SRV/UAV hardware support; skipping safely.");
        return false;
    }

    ComPtr<ID3D11DeviceContext> ctx;
    dev->GetImmediateContext(ctx.GetAddressOf());
    if (!ctx) return false;

    bool ok = false;
    double gpu_ms = 0.0;
    double vram_kb = 0.0;
    int dispatches = 0;
    int readbacks  = 0;

    {
        std::lock_guard<std::mutex> lk(m_gpu_mtx);
        if (!ensure_device_locked(dev.Get())) {
            return false;
        }

        const auto& stamp = aul2box_bus::current_render;
        m_owner = {owner, stamp.object_id, stamp.scene_id, stamp.reference};
        m_input_format = work_fmt;
        m_frame_dispatches = 0;
        m_frame_readbacks  = 0;

        // Canonical PublicSDK D3D11StateGuard saves & restores ALL graphics & compute pipeline stages!
        D3D11StateGuard state_guard(ctx.Get());

        if (m_pending_flush.exchange(false, std::memory_order_acq_rel)) {
            state_guard.flush_vram_reclaim();
        }

        // Triple-buffered non-blocking hardware GPU timestamp query ring (0 pipeline stalls!)
        ScopedGpuTimer gpu_timer(m_gpu_timer, dev.Get(), ctx.Get());

        aul2box::FrameGraph io(dev.Get(), ctx.Get(), obj_tex, desc, work_fmt);
        ScopedTex src_copy, fallback_dst;
        if (!io.input) src_copy = acquire_tex_locked(desc.Width, desc.Height, work_fmt);
        if (!io.output) fallback_dst = acquire_tex_locked(desc.Width, desc.Height, work_fmt);
        if ((!io.input && !src_copy) || (!io.output && !fallback_dst)) {
            return false;
        }
        if (src_copy)
            ctx->CopySubresourceRegion(src_copy->tex.Get(), 0, 0, 0, 0, obj_tex, 0, nullptr);
        auto* src_srv = io.input ? io.input : src_copy->srv.Get();
        auto* dst_uav = io.output ? io.output : fallback_dst->uav.Get();

        switch (cmd.op) {
            case AiOp::Anime4K:
                ok = run_anime4k_locked(ctx.Get(), state_guard, src_srv, dst_uav,
                                        desc.Width, desc.Height, frame, cmd.anime4k);
                break;
            case AiOp::DepthRelight:
                ok = run_depth_relight_locked(ctx.Get(), state_guard, src_srv, dst_uav,
                                              desc.Width, desc.Height, frame, cmd.depth);
                break;
            case AiOp::SmartMatting:
                ok = run_matting_locked(ctx.Get(), state_guard, src_srv, dst_uav,
                                        desc.Width, desc.Height, frame, cmd.matting);
                break;
            case AiOp::JointDenoise:
                ok = run_denoise_locked(ctx.Get(), state_guard, src_srv, dst_uav,
                                        desc.Width, desc.Height, frame, cmd.denoise);
                break;
            case AiOp::FrameInterp:
                ok = run_frame_interp_locked(ctx.Get(), state_guard, src_srv, dst_uav,
                                             desc.Width, desc.Height, frame, cmd.interp);
                break;
            case AiOp::Inpaint:
                ok = run_inpaint_locked(ctx.Get(), state_guard, src_srv, dst_uav,
                                        desc.Width, desc.Height, frame, cmd.inpaint);
                break;
            default:
                ok = false;
                break;
        }

        if (ok) io.commit(state_guard, fallback_dst ? fallback_dst->tex.Get() : nullptr);

        gpu_ms     = gpu_timer.last_ms();
        vram_kb    = static_cast<double>(m_vram_used_bytes + m_ort.interop_vram_bytes()) / 1024.0;
        dispatches = m_frame_dispatches;
        readbacks  = m_frame_readbacks;
    }

    // Report true hardware GPU milliseconds + CPU submission time to PerfOpt v2 telemetry bus!
    const double cpu_us = (std::max)(0.0, qpc_now_us() - cpu_t0_us);
    aul2box_bus::report_gpu_metrics("SmartFX", cpu_us, gpu_ms, vram_kb, dispatches, readbacks);

    return ok;
}

} // namespace sai
