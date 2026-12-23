#include "gpu_engine.hpp"
#include "d3d11_state_guard.hpp"

#include "../shaders/generated/cs_anime4k_feat_dxbc.hpp"
#include "../shaders/generated/cs_anime4k_reconstruct_dxbc.hpp"
#include "../shaders/generated/cs_depth_cues_dxbc.hpp"
#include "../shaders/generated/cs_depth_blur_h_dxbc.hpp"
#include "../shaders/generated/cs_depth_blur_v_dxbc.hpp"
#include "../shaders/generated/cs_depth_guided_refine_dxbc.hpp"
#include "../shaders/generated/cs_depth_relight_dxbc.hpp"
#include "../shaders/generated/cs_matte_border_stats_dxbc.hpp"
#include "../shaders/generated/cs_matte_salience_dxbc.hpp"
#include "../shaders/generated/cs_guided_ab_dxbc.hpp"
#include "../shaders/generated/cs_guided_apply_dxbc.hpp"
#include "../shaders/generated/cs_denoise_guide_dxbc.hpp"
#include "../shaders/generated/cs_joint_nlm_dxbc.hpp"
#include "../shaders/generated/cs_tex_to_nchw_dxbc.hpp"
#include "../shaders/generated/cs_nchw_to_tex_dxbc.hpp"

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
    float    pad0;
};
static_assert(sizeof(CBMatting) == 48 && sizeof(CBMatting) % 16 == 0);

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
    float    norm_mean_r;
    float    norm_mean_g;
    float    norm_mean_b;
    float    norm_inv_std_r;
    float    norm_inv_std_g;
    float    norm_inv_std_b;
    float    out_min;
    float    out_inv_range;
    float    pad0;
    float    pad1;
};
static_assert(sizeof(CBOrtBridge) == 64 && sizeof(CBOrtBridge) % 16 == 0);

}

uint64_t GpuEngine::vram_used_bytes() const {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    return m_vram_used_bytes;
}

OrtCapabilities GpuEngine::ort_capabilities() {
    return m_ort.capabilities();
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
    surf.width  = 0;
    surf.height = 0;
    surf.bytes  = 0;
}

void GpuEngine::release_tensor_buffer_locked(TensorGpuBuffer& tb) {
    if (tb.bytes > 0) {
        m_vram_used_bytes = (m_vram_used_bytes >= tb.bytes) ? (m_vram_used_bytes - tb.bytes) : 0;
    }
    tb.uav.Reset();
    tb.srv.Reset();
    tb.staging_buf.Reset();
    tb.gpu_buf.Reset();
    tb.elem_count = 0;
    tb.bytes      = 0;
}

void GpuEngine::clear_vram_pool_locked() {
    m_scratch_pool.clear();
    release_shared_surface_locked(m_shared_depth);
    release_shared_surface_locked(m_shared_normal);
    release_shared_surface_locked(m_shared_matte);
    release_tensor_buffer_locked(m_ort_in_buf);
    release_tensor_buffer_locked(m_ort_out_buf);
    m_vram_used_bytes = 0;
}

void GpuEngine::clear_vram_cache() {
    {
        std::lock_guard<std::mutex> lk(m_gpu_mtx);
        clear_vram_pool_locked();
        m_pending_flush.store(true, std::memory_order_release);
    }
    m_ort.clear_sessions();
}

void GpuEngine::release_device_resources_locked() {
    clear_vram_pool_locked();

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
    m_cs_tex_to_nchw.Reset();
    m_cs_nchw_to_tex.Reset();

    m_samp_linear_clamp.Reset();
    m_cb_dynamic.Reset();
    m_device.Reset();
}

void GpuEngine::shutdown() {
    {
        std::lock_guard<std::mutex> lk(m_gpu_mtx);
        release_device_resources_locked();
    }
    m_ort.shutdown();
}

bool GpuEngine::ensure_device_locked(ID3D11Device* dev) {
    if (!dev) return false;

    if (m_device.Get() == dev && m_cb_dynamic && m_cs_nchw_to_tex) {
        if (FAILED(dev->GetDeviceRemovedReason())) {
            log_warn(L"SmartFX detected D3D11 device removal; releasing GPU pool");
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

    auto make_cs = [&](const unsigned char* bc, size_t sz, ComPtr<ID3D11ComputeShader>& out) -> bool {
        return SUCCEEDED(dev->CreateComputeShader(bc, sz, nullptr, out.GetAddressOf()));
    };

    bool ok =
        make_cs(g_sai_anime4k_feat_dxbc,   sizeof(g_sai_anime4k_feat_dxbc),   m_cs_anime4k_feat) &&
        make_cs(g_sai_anime4k_recon_dxbc,  sizeof(g_sai_anime4k_recon_dxbc),  m_cs_anime4k_recon) &&
        make_cs(g_sai_depth_cues_dxbc,     sizeof(g_sai_depth_cues_dxbc),     m_cs_depth_cues) &&
        make_cs(g_sai_depth_blur_h_dxbc,   sizeof(g_sai_depth_blur_h_dxbc),   m_cs_depth_blur_h) &&
        make_cs(g_sai_depth_blur_v_dxbc,   sizeof(g_sai_depth_blur_v_dxbc),   m_cs_depth_blur_v) &&
        make_cs(g_sai_depth_refine_dxbc,   sizeof(g_sai_depth_refine_dxbc),   m_cs_depth_refine) &&
        make_cs(g_sai_depth_relight_dxbc,  sizeof(g_sai_depth_relight_dxbc),  m_cs_depth_relight) &&
        make_cs(g_sai_matte_border_dxbc,   sizeof(g_sai_matte_border_dxbc),   m_cs_matte_border) &&
        make_cs(g_sai_matte_salience_dxbc, sizeof(g_sai_matte_salience_dxbc), m_cs_matte_salience) &&
        make_cs(g_sai_guided_ab_dxbc,      sizeof(g_sai_guided_ab_dxbc),      m_cs_guided_ab) &&
        make_cs(g_sai_guided_apply_dxbc,   sizeof(g_sai_guided_apply_dxbc),   m_cs_guided_apply) &&
        make_cs(g_sai_denoise_guide_dxbc,  sizeof(g_sai_denoise_guide_dxbc),  m_cs_denoise_guide) &&
        make_cs(g_sai_joint_nlm_dxbc,      sizeof(g_sai_joint_nlm_dxbc),      m_cs_joint_nlm) &&
        make_cs(g_sai_tex_to_nchw_dxbc,    sizeof(g_sai_tex_to_nchw_dxbc),    m_cs_tex_to_nchw) &&
        make_cs(g_sai_nchw_to_tex_dxbc,    sizeof(g_sai_nchw_to_tex_dxbc),    m_cs_nchw_to_tex);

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

bool GpuEngine::ensure_shared_surface_locked(SharedSurface& surf, uint32_t w, uint32_t h) {
    if (surf.tex && surf.srv && surf.uav && surf.width == w && surf.height == h) {
        return true;
    }
    release_shared_surface_locked(surf);

    uint64_t pixels = 0;
    uint64_t bytes  = 0;
    if (!checked_mul_u64(w, h, pixels) || pixels > kMaxTexturePixels ||
        !checked_mul_u64(pixels, bytes_per_pixel(DXGI_FORMAT_R16G16B16A16_FLOAT), bytes)) {
        return false;
    }

    evict_vram_to_budget_locked(bytes);

    if (!create_tex2d_srv_uav(m_device.Get(), w, h, DXGI_FORMAT_R16G16B16A16_FLOAT,
                              surf.tex, surf.srv, surf.uav)) {
        release_shared_surface_locked(surf);
        return false;
    }
    surf.width  = w;
    surf.height = h;
    surf.bytes  = bytes;
    m_vram_used_bytes += bytes;
    return true;
}

bool GpuEngine::ensure_tensor_buffer_locked(TensorGpuBuffer& tb, uint32_t elem_count, bool staging_read) {
    if (elem_count == 0 || elem_count > 67108864u) return false;
    if (tb.gpu_buf && tb.staging_buf && tb.elem_count >= elem_count) {
        return true;
    }
    release_tensor_buffer_locked(tb);

    const uint64_t byte_sz = static_cast<uint64_t>(elem_count) * sizeof(float);
    evict_vram_to_budget_locked(byte_sz * 2u);

    D3D11_BUFFER_DESC gd{};
    gd.ByteWidth           = static_cast<UINT>(byte_sz);
    gd.Usage               = D3D11_USAGE_DEFAULT;
    gd.BindFlags           = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
    gd.MiscFlags           = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    gd.StructureByteStride = sizeof(float);
    if (FAILED(m_device->CreateBuffer(&gd, nullptr, tb.gpu_buf.GetAddressOf()))) {
        release_tensor_buffer_locked(tb);
        return false;
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
    srvd.Format              = DXGI_FORMAT_UNKNOWN;
    srvd.ViewDimension       = D3D11_SRV_DIMENSION_BUFFER;
    srvd.Buffer.FirstElement = 0;
    srvd.Buffer.NumElements  = elem_count;
    if (FAILED(m_device->CreateShaderResourceView(tb.gpu_buf.Get(), &srvd, tb.srv.GetAddressOf()))) {
        release_tensor_buffer_locked(tb);
        return false;
    }

    D3D11_UNORDERED_ACCESS_VIEW_DESC uavd{};
    uavd.Format              = DXGI_FORMAT_UNKNOWN;
    uavd.ViewDimension       = D3D11_UAV_DIMENSION_BUFFER;
    uavd.Buffer.FirstElement = 0;
    uavd.Buffer.NumElements  = elem_count;
    if (FAILED(m_device->CreateUnorderedAccessView(tb.gpu_buf.Get(), &uavd, tb.uav.GetAddressOf()))) {
        release_tensor_buffer_locked(tb);
        return false;
    }

    D3D11_BUFFER_DESC sd{};
    sd.ByteWidth      = static_cast<UINT>(byte_sz);
    sd.Usage          = D3D11_USAGE_STAGING;
    sd.BindFlags      = 0;
    sd.CPUAccessFlags = staging_read ? D3D11_CPU_ACCESS_READ : D3D11_CPU_ACCESS_WRITE;
    if (FAILED(m_device->CreateBuffer(&sd, nullptr, tb.staging_buf.GetAddressOf()))) {
        release_tensor_buffer_locked(tb);
        return false;
    }

    tb.elem_count = elem_count;
    tb.bytes      = byte_sz * 2u;
    m_vram_used_bytes += tb.bytes;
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

void GpuEngine::dispatch_cs_groups_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ComputeShader* cs,
    const void* cb_data, size_t cb_size,
    ID3D11ShaderResourceView* const* srvs, UINT num_srvs,
    ID3D11UnorderedAccessView* const* uavs, UINT num_uavs,
    uint32_t gx, uint32_t gy, uint32_t gz,
    bool bind_sampler) {
    if (!ctx || !cs || gx == 0 || gy == 0 || gz == 0) return;

    guard.unbind_compute_io();

    if (cb_data && cb_size > 0) {
        if (!upload_cb_locked(ctx, cb_data, cb_size)) return;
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

    guard.unbind_compute_io();
}

void GpuEngine::dispatch_cs_2d_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ComputeShader* cs,
    const void* cb_data, size_t cb_size,
    ID3D11ShaderResourceView* const* srvs, UINT num_srvs,
    ID3D11UnorderedAccessView* const* uavs, UINT num_uavs,
    uint32_t width, uint32_t height,
    bool bind_sampler) {
    dispatch_cs_groups_locked(
        ctx, guard, cs, cb_data, cb_size, srvs, num_srvs, uavs, num_uavs,
        div_ceil_u32(width, 16u), div_ceil_u32(height, 16u), 1u, bind_sampler);
}

bool GpuEngine::try_run_onnx_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    const std::wstring& model_path,
    ID3D11ShaderResourceView* src_srv,
    ID3D11UnorderedAccessView* dst_uav,
    uint32_t tex_w, uint32_t tex_h,
    uint32_t post_mode,
    bool imagenet_norm) {
    if (model_path.empty() || !src_srv || !dst_uav) return false;

    OrtModelSpec spec{};
    if (!m_ort.prepare_model(model_path, m_device.Get(), tex_w, tex_h, spec)) {
        return false;
    }

    const uint32_t in_elems = spec.in_channels * spec.in_height * spec.in_width;
    if (!ensure_tensor_buffer_locked(m_ort_in_buf, in_elems, true)) {
        return false;
    }

    // 1. GPU Compute Preprocess: D3D11 FP16 Texture -> NCHW FP32 Tensor
    CBOrtBridge cb{};
    cb.tex_w      = tex_w;
    cb.tex_h      = tex_h;
    cb.tensor_w   = spec.in_width;
    cb.tensor_h   = spec.in_height;
    cb.channels   = spec.in_channels;
    cb.post_mode  = post_mode;
    if (imagenet_norm) {
        cb.norm_mean_r    = 0.485f; cb.norm_mean_g    = 0.456f; cb.norm_mean_b    = 0.406f;
        cb.norm_inv_std_r = 1.0f / 0.229f; cb.norm_inv_std_g = 1.0f / 0.224f; cb.norm_inv_std_b = 1.0f / 0.225f;
    } else {
        cb.norm_mean_r    = 0.0f; cb.norm_mean_g    = 0.0f; cb.norm_mean_b    = 0.0f;
        cb.norm_inv_std_r = 1.0f; cb.norm_inv_std_g = 1.0f; cb.norm_inv_std_b = 1.0f;
    }
    cb.out_min       = 0.0f;
    cb.out_inv_range = 1.0f;

    ID3D11ShaderResourceView*  pre_srvs[1] = { src_srv };
    ID3D11UnorderedAccessView* pre_uavs[1] = { m_ort_in_buf.uav.Get() };
    dispatch_cs_2d_locked(ctx, guard, m_cs_tex_to_nchw.Get(), &cb, sizeof(cb),
                          pre_srvs, 1, pre_uavs, 1, spec.in_width, spec.in_height, true);

    D3D11_BOX box{ 0, 0, 0, static_cast<UINT>(in_elems * sizeof(float)), 1, 1 };
    ctx->CopySubresourceRegion(m_ort_in_buf.staging_buf.Get(), 0, 0, 0, 0, m_ort_in_buf.gpu_buf.Get(), 0, &box);

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(m_ort_in_buf.staging_buf.Get(), 0, D3D11_MAP_READ, 0, &mapped))) {
        return false;
    }
    std::vector<float> host_in(in_elems);
    std::memcpy(host_in.data(), mapped.pData, static_cast<size_t>(in_elems) * sizeof(float));
    ctx->Unmap(m_ort_in_buf.staging_buf.Get(), 0);

    std::vector<float> host_out;
    uint32_t out_c = 1u, out_h = 0u, out_w = 0u;
    float out_min = 0.0f, out_max = 1.0f;
    if (!m_ort.run_model_nchw(model_path, m_device.Get(), host_in.data(),
                              spec.in_channels, spec.in_height, spec.in_width,
                              host_out, out_c, out_h, out_w, out_min, out_max)) {
        return false;
    }

    const uint32_t out_elems = static_cast<uint32_t>(host_out.size());
    if (out_elems == 0 || !ensure_tensor_buffer_locked(m_ort_out_buf, out_elems, false)) {
        return false;
    }

    D3D11_MAPPED_SUBRESOURCE omap{};
    if (FAILED(ctx->Map(m_ort_out_buf.staging_buf.Get(), 0, D3D11_MAP_WRITE, 0, &omap))) {
        return false;
    }
    std::memcpy(omap.pData, host_out.data(), static_cast<size_t>(out_elems) * sizeof(float));
    ctx->Unmap(m_ort_out_buf.staging_buf.Get(), 0);

    D3D11_BOX obox{ 0, 0, 0, static_cast<UINT>(out_elems * sizeof(float)), 1, 1 };
    ctx->CopySubresourceRegion(m_ort_out_buf.gpu_buf.Get(), 0, 0, 0, 0, m_ort_out_buf.staging_buf.Get(), 0, &obox);

    // 3. GPU Compute Postprocess: NCHW FP32 Tensor -> D3D11 FP16 Texture2D
    cb.tensor_w      = out_w;
    cb.tensor_h      = out_h;
    cb.channels      = out_c;
    cb.post_mode     = post_mode;
    cb.out_min       = out_min;
    const float rng  = out_max - out_min;
    cb.out_inv_range = (rng > 1e-5f) ? (1.0f / rng) : 1.0f;

    ID3D11ShaderResourceView*  post_srvs[2] = { src_srv, m_ort_out_buf.srv.Get() };
    ID3D11UnorderedAccessView* post_uavs[2] = { nullptr, dst_uav };
    dispatch_cs_2d_locked(ctx, guard, m_cs_nchw_to_tex.Get(), &cb, sizeof(cb),
                          post_srvs, 2, post_uavs, 2, tex_w, tex_h, false);
    return true;
}

bool GpuEngine::run_anime4k_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
    uint32_t w, uint32_t h, const Anime4KParams& p) {
    if (!src_srv || !dst_uav) return false;

    if (!p.onnx_path.empty()) {
        if (try_run_onnx_locked(ctx, guard, p.onnx_path, src_srv, dst_uav, w, h, 0u, false)) {
            return true;
        }
    }

    ScopedTex feat0 = acquire_tex_locked(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT);
    ScopedTex feat1 = acquire_tex_locked(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT);
    if (!feat0 || !feat1) return false;

    const int passes = clamp_i(p.passes, 1, 2);
    ScopedTex mid_tex;
    if (passes >= 2) {
        mid_tex = acquire_tex_locked(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT);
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
        dispatch_cs_2d_locked(ctx, guard, m_cs_anime4k_feat.Get(), &cb, sizeof(cb),
                              f_srvs, 1, f_uavs, 2, w, h, false);

        ID3D11ShaderResourceView*  r_srvs[3] = { cur_src, feat0->srv.Get(), feat1->srv.Get() };
        ID3D11UnorderedAccessView* r_uavs[1] = { cur_dst };
        dispatch_cs_2d_locked(ctx, guard, m_cs_anime4k_recon.Get(), &cb, sizeof(cb),
                              r_srvs, 3, r_uavs, 1, w, h, false);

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

    ScopedTex depth_a = acquire_tex_locked(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT);
    ScopedTex depth_b = acquire_tex_locked(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT);
    if (!depth_a || !depth_b) return false;

    bool used_onnx = false;
    if (!p.onnx_path.empty()) {
        used_onnx = try_run_onnx_locked(ctx, guard, p.onnx_path, src_srv, depth_a->uav.Get(), w, h, 1u, true);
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

    ID3D11ShaderResourceView*  ref_srvs[2] = { src_srv, depth_a->srv.Get() };
    ID3D11UnorderedAccessView* ref_uavs[2] = { m_shared_depth.uav.Get(), m_shared_normal.uav.Get() };
    dispatch_cs_2d_locked(ctx, guard, m_cs_depth_refine.Get(), &cb_r, sizeof(cb_r),
                          ref_srvs, 2, ref_uavs, 2, w, h, false);

    ID3D11ShaderResourceView*  lit_srvs[3] = { src_srv, m_shared_depth.srv.Get(), m_shared_normal.srv.Get() };
    ID3D11UnorderedAccessView* lit_uavs[1] = { dst_uav };
    dispatch_cs_2d_locked(ctx, guard, m_cs_depth_relight.Get(), &cb_r, sizeof(cb_r),
                          lit_srvs, 3, lit_uavs, 1, w, h, false);
    return true;
}

bool GpuEngine::run_matting_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
    uint32_t w, uint32_t h, const SmartMattingParams& p) {
    if (!src_srv || !dst_uav) return false;

    if (!ensure_shared_surface_locked(m_shared_matte, w, h)) {
        return false;
    }

    ScopedTex bg_stats    = acquire_tex_locked(4u, 1u, DXGI_FORMAT_R32G32B32A32_FLOAT);
    ScopedTex coarse_tex  = acquire_tex_locked(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT);
    ScopedTex ab_tex      = acquire_tex_locked(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT);
    if (!bg_stats || !coarse_tex || !ab_tex) return false;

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
    cb.pad0          = 0.0f;

    {
        ID3D11ShaderResourceView*  srvs[1] = { src_srv };
        ID3D11UnorderedAccessView* uavs[1] = { bg_stats->uav.Get() };
        dispatch_cs_groups_locked(ctx, guard, m_cs_matte_border.Get(), &cb, sizeof(cb),
                                  srvs, 1, uavs, 1, 1u, 1u, 1u, false);
    }

    // Stage 2: Optional ONNX BiRefNet / RMBG-1.4 / MODNet inference, or zero-download Oklab Salience Map
    bool used_onnx = false;
    if (!p.onnx_path.empty()) {
        used_onnx = try_run_onnx_locked(ctx, guard, p.onnx_path, src_srv, coarse_tex->uav.Get(), w, h, 2u, true);
    }
    if (!used_onnx) {
        ID3D11ShaderResourceView*  srvs[2] = { src_srv, bg_stats->srv.Get() };
        ID3D11UnorderedAccessView* uavs[1] = { coarse_tex->uav.Get() };
        dispatch_cs_2d_locked(ctx, guard, m_cs_matte_salience.Get(), &cb, sizeof(cb),
                              srvs, 2, uavs, 1, w, h, false);
    }

    {
        ID3D11ShaderResourceView*  srvs[2] = { src_srv, coarse_tex->srv.Get() };
        ID3D11UnorderedAccessView* uavs[1] = { ab_tex->uav.Get() };
        dispatch_cs_2d_locked(ctx, guard, m_cs_guided_ab.Get(), &cb, sizeof(cb),
                              srvs, 2, uavs, 1, w, h, false);
    }

    {
        ID3D11ShaderResourceView*  srvs[3] = { src_srv, ab_tex->srv.Get(), bg_stats->srv.Get() };
        ID3D11UnorderedAccessView* uavs[2] = { dst_uav, m_shared_matte.uav.Get() };
        dispatch_cs_2d_locked(ctx, guard, m_cs_guided_apply.Get(), &cb, sizeof(cb),
                              srvs, 3, uavs, 2, w, h, false);
    }

    return true;
}

bool GpuEngine::run_denoise_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
    uint32_t w, uint32_t h, const JointDenoiseParams& p) {
    if (!src_srv || !dst_uav) return false;

    if (!p.onnx_path.empty()) {
        if (try_run_onnx_locked(ctx, guard, p.onnx_path, src_srv, dst_uav, w, h, 0u, false)) {
            return true;
        }
    }

    ScopedTex guide_tex = acquire_tex_locked(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT);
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
        dispatch_cs_2d_locked(ctx, guard, m_cs_denoise_guide.Get(), &cb, sizeof(cb),
                              srvs, 1, uavs, 1, w, h, false);
    }

    {
        ID3D11ShaderResourceView*  srvs[2] = { src_srv, guide_tex->srv.Get() };
        ID3D11UnorderedAccessView* uavs[1] = { dst_uav };
        dispatch_cs_2d_locked(ctx, guard, m_cs_joint_nlm.Get(), &cb, sizeof(cb),
                              srvs, 2, uavs, 1, w, h, false);
    }

    return true;
}

bool GpuEngine::execute_command(ID3D11Texture2D* obj_tex, int frame, const AiCommand& cmd) {
    if (!obj_tex || cmd.op == AiOp::None) return true;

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

    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    if (!ensure_device_locked(dev.Get())) {
        return false;
    }

    // RAII Guard saves/restores Viewports/BlendState/RasterizerState and unbinds all hazards!
    D3D11StateGuard state_guard(ctx.Get());

    // Execute deferred Flush() after cache purge without wiping host pipeline state
    if (m_pending_flush.exchange(false, std::memory_order_acq_rel)) {
        state_guard.flush_vram_reclaim();
    }

    // Zero-copy VRAM-to-VRAM snapshot of object texture so input SRV never aliases output UAV!
    ScopedTex src_copy = acquire_tex_locked(desc.Width, desc.Height, work_fmt);
    if (!src_copy) return false;
    ctx->CopySubresourceRegion(src_copy->tex.Get(), 0, 0, 0, 0, obj_tex, 0, nullptr);

    ComPtr<ID3D11UnorderedAccessView> direct_uav;
    ScopedTex fallback_dst;
    ID3D11UnorderedAccessView* dst_uav = nullptr;

    if ((desc.BindFlags & D3D11_BIND_UNORDERED_ACCESS) != 0 && desc.SampleDesc.Count == 1) {
        D3D11_UNORDERED_ACCESS_VIEW_DESC uavd{};
        uavd.Format             = work_fmt;
        uavd.ViewDimension      = D3D11_UAV_DIMENSION_TEXTURE2D;
        uavd.Texture2D.MipSlice = 0;
        if (SUCCEEDED(dev->CreateUnorderedAccessView(obj_tex, &uavd, direct_uav.GetAddressOf()))) {
            dst_uav = direct_uav.Get();
        }
    }
    if (!dst_uav) {
        fallback_dst = acquire_tex_locked(desc.Width, desc.Height, work_fmt);
        if (!fallback_dst) return false;
        dst_uav = fallback_dst->uav.Get();
    }

    bool ok = false;
    switch (cmd.op) {
        case AiOp::Anime4K:
            ok = run_anime4k_locked(ctx.Get(), state_guard, src_copy->srv.Get(), dst_uav,
                                    desc.Width, desc.Height, cmd.anime4k);
            break;
        case AiOp::DepthRelight:
            ok = run_depth_relight_locked(ctx.Get(), state_guard, src_copy->srv.Get(), dst_uav,
                                          desc.Width, desc.Height, frame, cmd.depth);
            break;
        case AiOp::SmartMatting:
            ok = run_matting_locked(ctx.Get(), state_guard, src_copy->srv.Get(), dst_uav,
                                    desc.Width, desc.Height, cmd.matting);
            break;
        case AiOp::JointDenoise:
            ok = run_denoise_locked(ctx.Get(), state_guard, src_copy->srv.Get(), dst_uav,
                                    desc.Width, desc.Height, cmd.denoise);
            break;
        default:
            ok = true;
            break;
    }

    if (ok && fallback_dst) {
        state_guard.unbind_compute_io();
        ctx->CopySubresourceRegion(obj_tex, 0, 0, 0, 0, fallback_dst->tex.Get(), 0, nullptr);
    }

    return ok;
}

}
