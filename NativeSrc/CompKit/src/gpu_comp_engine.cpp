#include "gpu_comp_engine.hpp"
#include "d3d11_state_guard.hpp"
#include "../../PublicSDK/aul2box_bus.hpp"

#include "../shaders/generated/cs_luma_extract_dxbc.hpp"
#include "../shaders/generated/cs_pyramid_down_dxbc.hpp"
#include "../shaders/generated/cs_flow_lk_refine_dxbc.hpp"
#include "../shaders/generated/cs_flow_smooth_dxbc.hpp"
#include "../shaders/generated/cs_flow_reduce_dxbc.hpp"
#include "../shaders/generated/cs_rsmb_blur_dxbc.hpp"
#include "../shaders/generated/cs_flow_retime_mosh_dxbc.hpp"
#include "../shaders/generated/cs_planar_warp_dxbc.hpp"
#include "../shaders/generated/cs_svgf_temporal_dxbc.hpp"
#include "../shaders/generated/cs_svgf_atrous_dxbc.hpp"
#include "../shaders/generated/cs_ibk_matte_dxbc.hpp"
#include "../shaders/generated/cs_ibk_refine_wrap_dxbc.hpp"
#include "../shaders/generated/cs_bezier_roto_dxbc.hpp"
#include "../shaders/generated/cs_optical_flares_dxbc.hpp"
#include "../shaders/generated/cs_zdefocus_coc_dxbc.hpp"
#include "../shaders/generated/cs_zdefocus_bokeh_dxbc.hpp"
#include "../shaders/generated/cs_smartvector_init_dxbc.hpp"
#include "../shaders/generated/cs_smartvector_advect_dxbc.hpp"
#include "../shaders/generated/cs_smartvector_resolve_dxbc.hpp"
#include "../shaders/generated/cs_lap_prep_inputs_dxbc.hpp"
#include "../shaders/generated/cs_lap_reduce_h_dxbc.hpp"
#include "../shaders/generated/cs_lap_reduce_v_dxbc.hpp"
#include "../shaders/generated/cs_lap_blend_band_dxbc.hpp"
#include "../shaders/generated/cs_lap_reconstruct_dxbc.hpp"

namespace scomp {

using Microsoft::WRL::ComPtr;

namespace {

constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;

struct alignas(16) CBPyramid {
    uint32_t dst_w;
    uint32_t dst_h;
    uint32_t src_w;
    uint32_t src_h;
};
static_assert(sizeof(CBPyramid) == 16 && (sizeof(CBPyramid) % 16) == 0);

struct alignas(16) CBFlow {
    uint32_t width;
    uint32_t height;
    uint32_t has_coarse;
    uint32_t iters;
    float    scale_x;
    float    scale_y;
    float    max_disp;
    uint32_t patch_rad;
    float    reg_lambda;
    float    smooth_sigma;
    float    pred_tx;
    float    pred_ty;
    float    pred_a;
    float    pred_b;
    uint32_t use_irls;
    float    irls_sigma;
};
static_assert(sizeof(CBFlow) == 64 && (sizeof(CBFlow) % 16) == 0);

struct alignas(16) CBRsmb {
    uint32_t width;
    uint32_t height;
    float    shutter_scale;
    uint32_t samples;
    float    max_blur_px;
    float    center_weight;
    uint32_t viz_mode;
    uint32_t frame;
};
static_assert(sizeof(CBRsmb) == 32 && (sizeof(CBRsmb) % 16) == 0);

struct alignas(16) CBFlowRetimeMosh {
    uint32_t width;
    uint32_t height;
    uint32_t mode;
    float    blend_t;
    float    advect_scale;
    float    refresh_rate;
    float    block_size;
    float    motion_thresh;
    uint32_t has_prev;
    float    pad0;
    float    pad1;
    float    pad2;
};
static_assert(sizeof(CBFlowRetimeMosh) == 48 && (sizeof(CBFlowRetimeMosh) % 16) == 0);

struct alignas(16) CBPlanarWarp {
    uint32_t width;
    uint32_t height;
    float    dx;
    float    dy;
    float    cos_r;
    float    sin_r;
    float    inv_scale;
    uint32_t border_mode;
};
static_assert(sizeof(CBPlanarWarp) == 32 && (sizeof(CBPlanarWarp) % 16) == 0);

struct alignas(16) CBSvgf {
    uint32_t width;
    uint32_t height;
    uint32_t has_history;
    uint32_t step_size;
    float    temporal_strength;
    float    clamp_sigma;
    float    sigma_luma;
    float    sigma_chroma;
    float    spatial_strength;
    float    deflicker_gain;
    float    deflicker_local;
    float    max_history;
};
static_assert(sizeof(CBSvgf) == 48 && (sizeof(CBSvgf) % 16) == 0);

struct alignas(16) CBIbkKeyer {
    uint32_t width;
    uint32_t height;
    uint32_t screen_type;
    uint32_t view_mode;
    float    screen_r;
    float    screen_g;
    float    screen_b;
    float    screen_balance;
    float    screen_gain;
    float    clip_black;
    float    clip_white;
    float    edge_softness;
    float    despill;
    float    choke;
    float    light_wrap;
    float    wrap_radius;
    float    wrap_r;
    float    wrap_g;
    float    wrap_b;
    float    pad0;
};
static_assert(sizeof(CBIbkKeyer) == 80 && (sizeof(CBIbkKeyer) % 16) == 0);

struct alignas(16) CBBezierRoto {
    uint32_t width;
    uint32_t height;
    uint32_t seg_count;
    uint32_t invert;
    float    feather_inner;
    float    feather_outer;
    float    expansion;
    uint32_t view_mode;
    float    seg_p01[8][4];
    float    seg_p23[8][4];
};
static_assert(sizeof(CBBezierRoto) == 288 && (sizeof(CBBezierRoto) % 16) == 0);

struct alignas(16) CBOpticalFlares {
    uint32_t width;
    uint32_t height;
    float    light_u;
    float    light_v;
    float    intensity;
    float    scale;
    float    chroma_disp;
    float    anamorphic;
    float    starburst;
    float    blades;
    float    ghost_str;
    float    hoop_str;
    float    dirt_str;
    float    tint_r;
    float    tint_g;
    float    tint_b;
    uint32_t flare_only;
    float    blade_rot;
    float    pad0;
    float    pad1;
};
static_assert(sizeof(CBOpticalFlares) == 80 && (sizeof(CBOpticalFlares) % 16) == 0);

struct alignas(16) CBZDefocus {
    uint32_t width;
    uint32_t height;
    uint32_t depth_mode;
    uint32_t invert_depth;
    float    focal_depth;
    float    aperture;
    float    max_coc;
    float    blades;
    float    blade_rot;
    float    highlight_boost;
    float    depth_scale;
    uint32_t viz_mode;
    float    catseye_strength;
    float    barrel_ratio;
    uint32_t frame_idx;
    uint32_t has_stbn;
};
static_assert(sizeof(CBZDefocus) == 64 && (sizeof(CBZDefocus) % 16) == 0);

struct alignas(16) CBSmartVector {
    uint32_t width;
    uint32_t height;
    uint32_t output_mode;
    uint32_t use_lighting;
    float    inv_occ_sigma2;
    float    blend;
    float    bilateral_sigma;
    float    uv_decay;
};
static_assert(sizeof(CBSmartVector) == 32 && (sizeof(CBSmartVector) % 16) == 0);

struct alignas(16) CBLaplacian {
    uint32_t dst_w;
    uint32_t dst_h;
    uint32_t src_w;
    uint32_t src_h;
    uint32_t mask_mode;
    uint32_t is_coarsest;
    uint32_t is_final;
    uint32_t has_b_plate;
    float    param0;
    float    param1;
    float    param2;
    float    param3;
    float    bg_tint[4];
};
static_assert(sizeof(CBLaplacian) == 64 && (sizeof(CBLaplacian) % 16) == 0);

using FnGetExternalSRV = ID3D11ShaderResourceView* (*)();

ComPtr<ID3D11ShaderResourceView> resolve_plugin_srv_same_device(
    ID3D11Device* dev, const wchar_t* dll_name, const char* export_name) noexcept {
    if (!dev || !dll_name || !export_name) return nullptr;
    HMODULE hm = GetModuleHandleW(dll_name);
    if (!hm) return nullptr;
    auto fn = reinterpret_cast<FnGetExternalSRV>(GetProcAddress(hm, export_name));
    if (!fn) return nullptr;
    ComPtr<ID3D11ShaderResourceView> srv;
    try {
        // Bus ABI v1.1+: producer returns an owning (AddRef'd under lock) SRV; adopt without double-AddRef!
        srv.Attach(fn());
    } catch (...) {
        return nullptr;
    }
    if (!srv) return nullptr;
    ComPtr<ID3D11Device> srv_dev;
    srv->GetDevice(srv_dev.GetAddressOf());
    if (srv_dev.Get() != dev) {
        return nullptr; // ~ComPtr releases srv cleanly
    }
    return srv;
}

}

uint64_t CompGpuEngine::vram_used_bytes() const {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    return m_vram_used_bytes;
}

ID3D11ShaderResourceView* CompGpuEngine::get_last_flow_srv() const noexcept {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    if (ID3D11ShaderResourceView* p = m_shared_flow.srv.Get()) {
        p->AddRef();
        return p;
    }
    return nullptr;
}

void CompGpuEngine::release_instance(uint64_t instance_key) {
    if (instance_key == 0ULL) return;
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    auto it = m_instances.find(instance_key);
    if (it != m_instances.end()) {
        uint64_t b = it->second->total_bytes();
        m_vram_used_bytes = (m_vram_used_bytes >= b) ? (m_vram_used_bytes - b) : 0ULL;
        m_instances.erase(it);
        if (b > 0ULL) {
            m_pending_flush.store(true, std::memory_order_release);
        }
    }
}

uint64_t CompGpuEngine::request_purge() {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    uint64_t freed = 0ULL;

    auto pit = m_pool.begin();
    while (pit != m_pool.end()) {
        if (!(*pit)->in_use) {
            freed += (*pit)->gpu.bytes;
            pit = m_pool.erase(pit);
        } else {
            ++pit;
        }
    }

    for (auto& kv : m_instances) {
        freed += kv.second->total_bytes();
    }
    m_instances.clear();

    freed += m_shared_flow.bytes + m_shared_conf.bytes;
    m_shared_flow.reset();
    m_shared_conf.reset();

    uint64_t rem = 0ULL;
    for (const auto& pt : m_pool) rem += pt->gpu.bytes;
    m_vram_used_bytes = rem;

    // Always arm ClearState()+Flush() on explicit cache clear
    m_pending_flush.store(true, std::memory_order_release);
    return freed;
}

void CompGpuEngine::release_device_resources_locked() {
    m_pool.clear();
    m_instances.clear();
    m_shared_flow.reset();
    m_shared_conf.reset();
    m_vram_used_bytes = 0ULL;

    m_reduce_uav.Reset();
    m_reduce_buf.Reset();
    m_reduce_staging.Reset();

    m_dummy_stbn_srv.Reset();
    m_dummy_stbn_tex.Reset();
    m_dummy_rgba_srv.Reset();
    m_dummy_rgba_tex.Reset();

    m_cs_lap_reconstruct.Reset();
    m_cs_lap_blend_band.Reset();
    m_cs_lap_reduce_v.Reset();
    m_cs_lap_reduce_h.Reset();
    m_cs_lap_prep_inputs.Reset();
    m_cs_smartvector_resolve.Reset();
    m_cs_smartvector_advect.Reset();
    m_cs_smartvector_init.Reset();
    m_cs_luma_extract.Reset();
    m_cs_pyramid_down.Reset();
    m_cs_flow_lk_refine.Reset();
    m_cs_flow_smooth.Reset();
    m_cs_flow_reduce.Reset();
    m_cs_rsmb_blur.Reset();
    m_cs_flow_retime_mosh.Reset();
    m_cs_planar_warp.Reset();
    m_cs_svgf_temporal.Reset();
    m_cs_svgf_atrous.Reset();
    m_cs_ibk_matte.Reset();
    m_cs_ibk_refine_wrap.Reset();
    m_cs_bezier_roto.Reset();
    m_cs_optical_flares.Reset();
    m_cs_zdefocus_coc.Reset();
    m_cs_zdefocus_bokeh.Reset();

    m_samp_linear_clamp.Reset();
    m_cb_dynamic.Reset();
    m_device.Reset();
}

void CompGpuEngine::shutdown() {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    release_device_resources_locked();
}

bool CompGpuEngine::ensure_device_locked(ID3D11Device* dev) {
    if (!dev) return false;

    if (m_device.Get() == dev && m_cb_dynamic && m_cs_zdefocus_bokeh && m_reduce_uav) {
        if (FAILED(dev->GetDeviceRemovedReason())) {
            log_warn(L"CompKit: D3D11 device removed detected; releasing GPU caches");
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

    D3D11_BUFFER_DESC rbd{};
    rbd.ByteWidth = kReduceBufBytes;
    rbd.Usage     = D3D11_USAGE_DEFAULT;
    rbd.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
    rbd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
    if (FAILED(dev->CreateBuffer(&rbd, nullptr, m_reduce_buf.GetAddressOf()))) {
        release_device_resources_locked();
        return false;
    }

    D3D11_UNORDERED_ACCESS_VIEW_DESC uavd{};
    uavd.Format              = DXGI_FORMAT_R32_TYPELESS;
    uavd.ViewDimension       = D3D11_UAV_DIMENSION_BUFFER;
    uavd.Buffer.FirstElement = 0;
    uavd.Buffer.NumElements  = kReduceBufBytes / 4u;
    uavd.Buffer.Flags        = D3D11_BUFFER_UAV_FLAG_RAW;
    if (FAILED(dev->CreateUnorderedAccessView(m_reduce_buf.Get(), &uavd, m_reduce_uav.GetAddressOf()))) {
        release_device_resources_locked();
        return false;
    }

    D3D11_BUFFER_DESC stg{};
    stg.ByteWidth      = kReduceBufBytes;
    stg.Usage          = D3D11_USAGE_STAGING;
    stg.BindFlags      = 0;
    stg.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(dev->CreateBuffer(&stg, nullptr, m_reduce_staging.GetAddressOf()))) {
        release_device_resources_locked();
        return false;
    }

    {
        D3D11_TEXTURE2D_DESC td{};
        td.Width = 1; td.Height = 1; td.MipLevels = 1; td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_IMMUTABLE;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        const float zero4[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        D3D11_SUBRESOURCE_DATA init2{ zero4, sizeof(zero4), 0 };
        if (FAILED(dev->CreateTexture2D(&td, &init2, m_dummy_rgba_tex.GetAddressOf())) ||
            FAILED(dev->CreateShaderResourceView(m_dummy_rgba_tex.Get(), nullptr, m_dummy_rgba_srv.GetAddressOf()))) {
            release_device_resources_locked();
            return false;
        }

        D3D11_TEXTURE3D_DESC td3{};
        td3.Width = 1; td3.Height = 1; td3.Depth = 1; td3.MipLevels = 1;
        td3.Format = DXGI_FORMAT_R8_UNORM;
        td3.Usage = D3D11_USAGE_IMMUTABLE;
        td3.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        const uint8_t half_b = 128u;
        D3D11_SUBRESOURCE_DATA init3{ &half_b, 1u, 1u };
        if (FAILED(dev->CreateTexture3D(&td3, &init3, m_dummy_stbn_tex.GetAddressOf())) ||
            FAILED(dev->CreateShaderResourceView(m_dummy_stbn_tex.Get(), nullptr, m_dummy_stbn_srv.GetAddressOf()))) {
            release_device_resources_locked();
            return false;
        }
    }

    auto make_cs = [&](const unsigned char* bc, size_t sz, ComPtr<ID3D11ComputeShader>& out) -> bool {
        return SUCCEEDED(dev->CreateComputeShader(bc, sz, nullptr, out.GetAddressOf()));
    };

    const bool ok =
        make_cs(g_cs_luma_extract_dxbc,       sizeof(g_cs_luma_extract_dxbc),       m_cs_luma_extract) &&
        make_cs(g_cs_pyramid_down_dxbc,       sizeof(g_cs_pyramid_down_dxbc),       m_cs_pyramid_down) &&
        make_cs(g_cs_flow_lk_refine_dxbc,     sizeof(g_cs_flow_lk_refine_dxbc),     m_cs_flow_lk_refine) &&
        make_cs(g_cs_flow_smooth_dxbc,        sizeof(g_cs_flow_smooth_dxbc),        m_cs_flow_smooth) &&
        make_cs(g_cs_flow_reduce_dxbc,        sizeof(g_cs_flow_reduce_dxbc),        m_cs_flow_reduce) &&
        make_cs(g_cs_rsmb_blur_dxbc,          sizeof(g_cs_rsmb_blur_dxbc),          m_cs_rsmb_blur) &&
        make_cs(g_cs_flow_retime_mosh_dxbc,   sizeof(g_cs_flow_retime_mosh_dxbc),   m_cs_flow_retime_mosh) &&
        make_cs(g_cs_planar_warp_dxbc,        sizeof(g_cs_planar_warp_dxbc),        m_cs_planar_warp) &&
        make_cs(g_cs_svgf_temporal_dxbc,      sizeof(g_cs_svgf_temporal_dxbc),      m_cs_svgf_temporal) &&
        make_cs(g_cs_svgf_atrous_dxbc,        sizeof(g_cs_svgf_atrous_dxbc),        m_cs_svgf_atrous) &&
        make_cs(g_cs_ibk_matte_dxbc,          sizeof(g_cs_ibk_matte_dxbc),          m_cs_ibk_matte) &&
        make_cs(g_cs_ibk_refine_wrap_dxbc,    sizeof(g_cs_ibk_refine_wrap_dxbc),    m_cs_ibk_refine_wrap) &&
        make_cs(g_cs_bezier_roto_dxbc,        sizeof(g_cs_bezier_roto_dxbc),        m_cs_bezier_roto) &&
        make_cs(g_cs_optical_flares_dxbc,     sizeof(g_cs_optical_flares_dxbc),     m_cs_optical_flares) &&
        make_cs(g_cs_zdefocus_coc_dxbc,       sizeof(g_cs_zdefocus_coc_dxbc),       m_cs_zdefocus_coc) &&
        make_cs(g_cs_zdefocus_bokeh_dxbc,     sizeof(g_cs_zdefocus_bokeh_dxbc),     m_cs_zdefocus_bokeh) &&
        make_cs(g_cs_smartvector_init_dxbc,   sizeof(g_cs_smartvector_init_dxbc),   m_cs_smartvector_init) &&
        make_cs(g_cs_smartvector_advect_dxbc, sizeof(g_cs_smartvector_advect_dxbc), m_cs_smartvector_advect) &&
        make_cs(g_cs_smartvector_resolve_dxbc,sizeof(g_cs_smartvector_resolve_dxbc),m_cs_smartvector_resolve) &&
        make_cs(g_cs_lap_prep_inputs_dxbc,    sizeof(g_cs_lap_prep_inputs_dxbc),    m_cs_lap_prep_inputs) &&
        make_cs(g_cs_lap_reduce_h_dxbc,       sizeof(g_cs_lap_reduce_h_dxbc),       m_cs_lap_reduce_h) &&
        make_cs(g_cs_lap_reduce_v_dxbc,       sizeof(g_cs_lap_reduce_v_dxbc),       m_cs_lap_reduce_v) &&
        make_cs(g_cs_lap_blend_band_dxbc,     sizeof(g_cs_lap_blend_band_dxbc),     m_cs_lap_blend_band) &&
        make_cs(g_cs_lap_reconstruct_dxbc,    sizeof(g_cs_lap_reconstruct_dxbc),    m_cs_lap_reconstruct);

    if (!ok) {
        log_error(L"CompKit: failed to create one or more precompiled DXBC compute shaders");
        release_device_resources_locked();
        return false;
    }

    return true;
}

bool CompGpuEngine::create_gpu_tex_locked(uint32_t w, uint32_t h, DXGI_FORMAT fmt, GpuTex& out) {
    out.reset();
    if (!m_device || w == 0u || h == 0u || w > kMaxTextureDim || h > kMaxTextureDim) return false;
    uint64_t pixels = 0ULL;
    uint64_t bytes  = 0ULL;
    if (!checked_mul_u64(w, h, pixels) || pixels > kMaxTexturePixels ||
        !checked_mul_u64(pixels, bytes_per_pixel(fmt), bytes)) {
        return false;
    }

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

    if (FAILED(m_device->CreateTexture2D(&td, nullptr, out.tex.GetAddressOf()))) {
        out.reset();
        return false;
    }
    if (FAILED(m_device->CreateShaderResourceView(out.tex.Get(), nullptr, out.srv.GetAddressOf()))) {
        out.reset();
        return false;
    }
    if (FAILED(m_device->CreateUnorderedAccessView(out.tex.Get(), nullptr, out.uav.GetAddressOf()))) {
        out.reset();
        return false;
    }

    out.width  = w;
    out.height = h;
    out.format = fmt;
    out.bytes  = bytes;
    return true;
}

uint64_t CompGpuEngine::evict_lru_to_budget_locked(uint64_t incoming_bytes, uint64_t protect_instance_key) {
    uint64_t freed = 0ULL;

    while (m_vram_used_bytes + incoming_bytes > kVramBudgetBytes) {
        size_t   pool_victim = static_cast<size_t>(-1);
        uint64_t pool_oldest = (std::numeric_limits<uint64_t>::max)();
        for (size_t i = 0; i < m_pool.size(); ++i) {
            if (!m_pool[i]->in_use && m_pool[i]->last_tick < pool_oldest) {
                pool_oldest = m_pool[i]->last_tick;
                pool_victim = i;
            }
        }

        uint64_t inst_victim = 0ULL;
        uint64_t inst_oldest = (std::numeric_limits<uint64_t>::max)();
        bool     has_inst    = false;
        for (const auto& kv : m_instances) {
            if (kv.first != protect_instance_key && kv.second->last_tick < inst_oldest) {
                inst_oldest = kv.second->last_tick;
                inst_victim = kv.first;
                has_inst    = true;
            }
        }

        if (pool_victim == static_cast<size_t>(-1) && !has_inst) {
            break;
        }

        if (pool_victim != static_cast<size_t>(-1) && (!has_inst || pool_oldest <= inst_oldest)) {
            uint64_t b = m_pool[pool_victim]->gpu.bytes;
            m_vram_used_bytes = (m_vram_used_bytes >= b) ? (m_vram_used_bytes - b) : 0ULL;
            freed += b;
            m_pool.erase(m_pool.begin() + static_cast<ptrdiff_t>(pool_victim));
        } else {
            auto it = m_instances.find(inst_victim);
            if (it != m_instances.end()) {
                uint64_t b = it->second->total_bytes();
                m_vram_used_bytes = (m_vram_used_bytes >= b) ? (m_vram_used_bytes - b) : 0ULL;
                freed += b;
                m_instances.erase(it);
            }
        }
    }

    if (freed >= (8ULL * 1024ULL * 1024ULL)) {
        m_pending_flush.store(true, std::memory_order_release);
    }
    return freed;
}

CompGpuEngine::ScopedTex CompGpuEngine::acquire_tex_locked(
    uint32_t w, uint32_t h, DXGI_FORMAT fmt, uint64_t protect_instance_key) {
    ++m_tick;

    for (auto& pt : m_pool) {
        if (!pt->in_use && pt->gpu.width == w && pt->gpu.height == h && pt->gpu.format == fmt) {
            pt->in_use    = true;
            pt->last_tick = m_tick;
            return ScopedTex(pt.get());
        }
    }

    uint64_t pixels = 0ULL;
    uint64_t bytes  = 0ULL;
    if (!checked_mul_u64(w, h, pixels) || pixels > kMaxTexturePixels ||
        !checked_mul_u64(pixels, bytes_per_pixel(fmt), bytes)) {
        return ScopedTex();
    }

    evict_lru_to_budget_locked(bytes, protect_instance_key);

    auto entry = std::make_unique<PoolTexture>();
    if (!create_gpu_tex_locked(w, h, fmt, entry->gpu)) {
        return ScopedTex();
    }
    entry->last_tick = m_tick;
    entry->in_use    = true;

    m_vram_used_bytes += entry->gpu.bytes;
    PoolTexture* raw = entry.get();
    m_pool.push_back(std::move(entry));
    return ScopedTex(raw);
}

bool CompGpuEngine::upload_cb_locked(ID3D11DeviceContext* ctx, const void* data, size_t size_bytes) {
    if (!ctx || !m_cb_dynamic || !data || size_bytes == 0 || size_bytes > kDynamicCbBytes) return false;
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(m_cb_dynamic.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
        return false;
    }
    std::memcpy(mapped.pData, data, size_bytes);
    ctx->Unmap(m_cb_dynamic.Get(), 0);
    return true;
}

void CompGpuEngine::dispatch_cs_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ComputeShader* cs,
    const void* cb_data, size_t cb_size,
    ID3D11ShaderResourceView* const* srvs, UINT num_srvs,
    ID3D11UnorderedAccessView* const* uavs, UINT num_uavs,
    uint32_t dispatch_w, uint32_t dispatch_h,
    bool bind_sampler) {
    if (!ctx || !cs || dispatch_w == 0u || dispatch_h == 0u) return;

    guard.unbind_compute_io();

    if (cb_data && cb_size > 0) {
        if (!upload_cb_locked(ctx, cb_data, cb_size)) return;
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
    ctx->Dispatch(div_ceil_u32(dispatch_w, 16u), div_ceil_u32(dispatch_h, 16u), 1u);
    guard.unbind_compute_io();
}

CompGpuEngine::TemporalInstance* CompGpuEngine::prepare_temporal_frame_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11Texture2D* src_tex, ID3D11ShaderResourceView* src_srv,
    uint64_t instance_key, uint32_t w, uint32_t h, int frame,
    bool& out_has_prev, bool& out_same_frame) {

    out_has_prev   = false;
    out_same_frame = false;
    ++m_tick;

    D3D11_TEXTURE2D_DESC src_desc{};
    src_tex->GetDesc(&src_desc);

    auto& inst_ptr = m_instances[instance_key];
    if (!inst_ptr) {
        inst_ptr = std::make_unique<TemporalInstance>();
        inst_ptr->key = instance_key;
    }
    TemporalInstance& inst = *inst_ptr;
    inst.last_tick = m_tick;

    if (inst.width != w || inst.height != h ||
        (inst.slots[0].color && inst.slots[0].color.format != src_desc.Format)) {
        uint64_t old_b = inst.total_bytes();
        m_vram_used_bytes = (m_vram_used_bytes >= old_b) ? (m_vram_used_bytes - old_b) : 0ULL;
        inst.reset_all();
        inst.width  = w;
        inst.height = h;
    }

    FrameSlot& cur_slot  = inst.slots[inst.curr_idx];
    FrameSlot& prev_slot = inst.slots[1 - inst.curr_idx];

    if (cur_slot.valid && cur_slot.frame == frame) {
        out_same_frame = true;
        out_has_prev   = prev_slot.valid;
    } else if (cur_slot.valid && std::abs(frame - cur_slot.frame) <= 2) {
        inst.curr_idx = 1 - inst.curr_idx;
        out_has_prev  = true;
    } else {
        inst.slots[0].valid = false;
        inst.slots[1].valid = false;
        inst.mosh_valid     = false;
        inst.svgf_valid     = false;
        inst.sv_valid       = false;
        inst.svgf_ema_luma  = -1.0;
        inst.stab.reset();
        inst.curr_idx       = 0;
        out_has_prev        = false;
    }

    FrameSlot& dst_slot = inst.slots[inst.curr_idx];

    bool slot_complete = static_cast<bool>(dst_slot.color);
    for (uint32_t lvl = 0; lvl < kPyrLevels && slot_complete; ++lvl) {
        slot_complete = static_cast<bool>(dst_slot.pyr[lvl]);
    }

    if (!slot_complete) {
        uint64_t old_b = dst_slot.total_bytes();
        m_vram_used_bytes = (m_vram_used_bytes >= old_b) ? (m_vram_used_bytes - old_b) : 0ULL;
        dst_slot.reset();

        uint64_t est_bytes = static_cast<uint64_t>(w) * h * (bytes_per_pixel(src_desc.Format) + 3ULL);
        evict_lru_to_budget_locked(est_bytes, instance_key);

        if (!create_gpu_tex_locked(w, h, src_desc.Format, dst_slot.color)) {
            dst_slot.reset();
            return nullptr;
        }
        m_vram_used_bytes += dst_slot.color.bytes;

        uint32_t pw = w;
        uint32_t ph = h;
        for (uint32_t lvl = 0; lvl < kPyrLevels; ++lvl) {
            if (!create_gpu_tex_locked(pw, ph, DXGI_FORMAT_R16_FLOAT, dst_slot.pyr[lvl])) {
                uint64_t partial_b = dst_slot.total_bytes();
                m_vram_used_bytes = (m_vram_used_bytes >= partial_b) ? (m_vram_used_bytes - partial_b) : 0ULL;
                dst_slot.reset();
                return nullptr;
            }
            m_vram_used_bytes += dst_slot.pyr[lvl].bytes;
            pw = (std::max)(pw >> 1u, 1u);
            ph = (std::max)(ph >> 1u, 1u);
        }
    }

    ctx->CopyResource(dst_slot.color.tex.Get(), src_tex);
    dst_slot.frame = frame;
    dst_slot.valid = true;

    {
        CBPyramid cb0{ w, h, w, h };
        ID3D11ShaderResourceView*  srvs0[1] = { src_srv };
        ID3D11UnorderedAccessView* uavs0[1] = { dst_slot.pyr[0].uav.Get() };
        dispatch_cs_locked(ctx, guard, m_cs_luma_extract.Get(), &cb0, sizeof(cb0),
                           srvs0, 1, uavs0, 1, w, h, false);

        for (uint32_t lvl = 1; lvl < kPyrLevels; ++lvl) {
            const GpuTex& src_l = dst_slot.pyr[lvl - 1];
            const GpuTex& dst_l = dst_slot.pyr[lvl];
            CBPyramid cbd{ dst_l.width, dst_l.height, src_l.width, src_l.height };
            ID3D11ShaderResourceView*  srvs[1] = { src_l.srv.Get() };
            ID3D11UnorderedAccessView* uavs[1] = { dst_l.uav.Get() };
            dispatch_cs_locked(ctx, guard, m_cs_pyramid_down.Get(), &cbd, sizeof(cbd),
                               srvs, 1, uavs, 1, dst_l.width, dst_l.height, true);
        }
    }

    return &inst;
}

bool CompGpuEngine::compute_flow_pair_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    const FrameSlot& src_slot, const FrameSlot& dst_slot,
    ID3D11UnorderedAccessView* final_flow_uav,
    ID3D11UnorderedAccessView* final_conf_uav,
    uint64_t protect_key, uint32_t , uint32_t ) {

    ScopedTex coarse_flow;
    uint32_t  coarse_w = 0u;
    uint32_t  coarse_h = 0u;

    static constexpr uint32_t kLevelIters[kPyrLevels] = { 2u, 3u, 4u, 5u };
    static constexpr uint32_t kLevelRad[kPyrLevels]   = { 1u, 2u, 2u, 2u };
    static constexpr float    kLevelMaxD[kPyrLevels]  = { 64.0f, 32.0f, 16.0f, 8.0f };

    for (int lvl = static_cast<int>(kPyrLevels) - 1; lvl >= 0; --lvl) {
        const uint32_t lw = src_slot.pyr[lvl].width;
        const uint32_t lh = src_slot.pyr[lvl].height;

        ScopedTex raw_flow = acquire_tex_locked(lw, lh, DXGI_FORMAT_R16G16_FLOAT, protect_key);
        ScopedTex raw_conf = acquire_tex_locked(lw, lh, DXGI_FORMAT_R16_FLOAT,    protect_key);
        if (!raw_flow || !raw_conf) return false;

        CBFlow cbf{};
        cbf.width        = lw;
        cbf.height       = lh;
        cbf.has_coarse   = coarse_flow ? 1u : 0u;
        cbf.iters        = kLevelIters[lvl];
        cbf.scale_x      = coarse_flow ? (static_cast<float>(lw) / static_cast<float>((std::max)(coarse_w, 1u))) : 2.0f;
        cbf.scale_y      = coarse_flow ? (static_cast<float>(lh) / static_cast<float>((std::max)(coarse_h, 1u))) : 2.0f;
        cbf.max_disp     = kLevelMaxD[lvl];
        cbf.patch_rad    = kLevelRad[lvl];
        cbf.reg_lambda   = 1.2e-3f;
        cbf.smooth_sigma = 0.08f;

        ID3D11ShaderResourceView* srvs_lk[3] = {
            src_slot.pyr[lvl].srv.Get(),
            dst_slot.pyr[lvl].srv.Get(),
            coarse_flow ? coarse_flow->gpu.srv.Get() : nullptr
        };
        ID3D11UnorderedAccessView* uavs_lk[2] = {
            raw_flow->gpu.uav.Get(),
            raw_conf->gpu.uav.Get()
        };
        dispatch_cs_locked(ctx, guard, m_cs_flow_lk_refine.Get(), &cbf, sizeof(cbf),
                           srvs_lk, 3, uavs_lk, 2, lw, lh, true);

        const bool is_finest = (lvl == 0);
        ScopedTex smooth_flow;
        ScopedTex smooth_conf;
        ID3D11UnorderedAccessView* out_flow_uav = final_flow_uav;
        ID3D11UnorderedAccessView* out_conf_uav = final_conf_uav;

        if (!is_finest) {
            smooth_flow = acquire_tex_locked(lw, lh, DXGI_FORMAT_R16G16_FLOAT, protect_key);
            smooth_conf = acquire_tex_locked(lw, lh, DXGI_FORMAT_R16_FLOAT,    protect_key);
            if (!smooth_flow || !smooth_conf) return false;
            out_flow_uav = smooth_flow->gpu.uav.Get();
            out_conf_uav = smooth_conf->gpu.uav.Get();
        }

        ID3D11ShaderResourceView* srvs_sm[4] = {
            src_slot.pyr[lvl].srv.Get(),
            nullptr,
            raw_flow->gpu.srv.Get(),
            raw_conf->gpu.srv.Get()
        };
        ID3D11UnorderedAccessView* uavs_sm[2] = { out_flow_uav, out_conf_uav };
        dispatch_cs_locked(ctx, guard, m_cs_flow_smooth.Get(), &cbf, sizeof(cbf),
                           srvs_sm, 4, uavs_sm, 2, lw, lh, false);

        if (!is_finest) {
            coarse_flow = std::move(smooth_flow);
            coarse_w    = lw;
            coarse_h    = lh;
        }
    }
    return true;
}

bool CompGpuEngine::compute_optical_flow_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    TemporalInstance& inst, bool has_prev, uint32_t w, uint32_t h) {

    const double t0 = qpc_now_ms();

    if (!m_shared_flow || m_shared_flow.width != w || m_shared_flow.height != h) {
        uint64_t old_b = m_shared_flow.bytes + m_shared_conf.bytes;
        m_vram_used_bytes = (m_vram_used_bytes >= old_b) ? (m_vram_used_bytes - old_b) : 0ULL;
        m_shared_flow.reset();
        m_shared_conf.reset();

        uint64_t need = static_cast<uint64_t>(w) * h * 6ULL;
        evict_lru_to_budget_locked(need, inst.key);

        if (!create_gpu_tex_locked(w, h, DXGI_FORMAT_R16G16_FLOAT, m_shared_flow) ||
            !create_gpu_tex_locked(w, h, DXGI_FORMAT_R16_FLOAT, m_shared_conf)) {
            m_shared_flow.reset();
            m_shared_conf.reset();
            return false;
        }
        m_vram_used_bytes += m_shared_flow.bytes + m_shared_conf.bytes;
    }

    if (!has_prev) {
        const float zero4[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        const float one4[4]  = { 1.0f, 1.0f, 1.0f, 1.0f };
        ctx->ClearUnorderedAccessViewFloat(m_shared_flow.uav.Get(), zero4);
        ctx->ClearUnorderedAccessViewFloat(m_shared_conf.uav.Get(), one4);
        m_last_flow_ms.store(qpc_now_ms() - t0, std::memory_order_relaxed);
        return true;
    }

    const FrameSlot& curr = inst.slots[inst.curr_idx];
    const FrameSlot& prev = inst.slots[1 - inst.curr_idx];
    if (!compute_flow_pair_locked(ctx, guard, curr, prev, m_shared_flow.uav.Get(), m_shared_conf.uav.Get(), inst.key, w, h)) {
        return false;
    }

    m_last_flow_ms.store(qpc_now_ms() - t0, std::memory_order_relaxed);
    return true;
}

bool CompGpuEngine::readback_flow_reduction_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ShaderResourceView* luma_srv,
    ID3D11ShaderResourceView* flow_srv,
    ID3D11ShaderResourceView* conf_srv,
    uint32_t w, uint32_t h,
    bool use_irls, const SimilarityDelta& pred,
    int32_t out_raw[10]) {

    std::memset(out_raw, 0, sizeof(int32_t) * 10);
    if (!m_reduce_uav || !m_reduce_buf || !m_reduce_staging) return false;

    const UINT zeros[4] = { 0u, 0u, 0u, 0u };
    ctx->ClearUnorderedAccessViewUint(m_reduce_uav.Get(), zeros);

    const uint32_t stride = compute_flow_reduce_stride(w, h);
    const float rad = (std::max)(0.5f * static_cast<float>((std::max)(w, h)), 1.0f);
    CBFlow cb{};
    cb.width      = w;
    cb.height     = h;
    cb.max_disp   = 64.0f;
    cb.patch_rad  = stride;
    cb.pred_tx    = static_cast<float>(pred.tx);
    cb.pred_ty    = static_cast<float>(pred.ty);
    cb.pred_a     = static_cast<float>(pred.scale * rad);
    cb.pred_b     = static_cast<float>(pred.rot   * rad);
    cb.use_irls   = use_irls ? 1u : 0u;
    cb.irls_sigma = 2.0f;

    ID3D11ShaderResourceView*  srvs[4] = { luma_srv, nullptr, flow_srv, conf_srv };
    ID3D11UnorderedAccessView* uavs[3] = { nullptr, nullptr, m_reduce_uav.Get() };

    const uint32_t sub_w = div_ceil_u32(w, stride);
    const uint32_t sub_h = div_ceil_u32(h, stride);
    dispatch_cs_locked(ctx, guard, m_cs_flow_reduce.Get(), &cb, sizeof(cb),
                       srvs, 4, uavs, 3, sub_w, sub_h, false);

    ctx->CopyResource(m_reduce_staging.Get(), m_reduce_buf.Get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(m_reduce_staging.Get(), 0, D3D11_MAP_READ, 0, &mapped))) {
        return false;
    }
    std::memcpy(out_raw, mapped.pData, sizeof(int32_t) * 10);
    ctx->Unmap(m_reduce_staging.Get(), 0);
    return true;
}

bool CompGpuEngine::run_rsmb_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11Texture2D* src_tex, ID3D11ShaderResourceView* src_srv,
    ID3D11UnorderedAccessView* dst_uav,
    uint64_t inst_key, uint32_t w, uint32_t h, int frame, const RsmbParams& p) {

    bool has_prev = false, same_frame = false;
    TemporalInstance* inst = prepare_temporal_frame_locked(ctx, guard, src_tex, src_srv, inst_key, w, h, frame, has_prev, same_frame);
    if (!inst) return false;

    if (!compute_optical_flow_locked(ctx, guard, *inst, has_prev, w, h)) return false;

    CBRsmb cb{};
    cb.width         = w;
    cb.height        = h;
    cb.shutter_scale = (clamp_f(p.shutter_angle, 0.0f, 720.0f) / 360.0f) * clamp_f(p.sensitivity, 0.0f, 4.0f);
    cb.samples       = static_cast<uint32_t>(clamp_i(p.samples, 2, 24));
    cb.max_blur_px   = clamp_f(p.max_blur_px, 1.0f, 192.0f);
    cb.center_weight = clamp_f(p.center_weight, 0.1f, 4.0f);
    cb.viz_mode      = static_cast<uint32_t>(clamp_i(p.viz_mode, 0, 2));
    cb.frame         = static_cast<uint32_t>(frame);

    ID3D11ShaderResourceView*  srvs[3] = { src_srv, m_shared_flow.srv.Get(), m_shared_conf.srv.Get() };
    ID3D11UnorderedAccessView* uavs[1] = { dst_uav };
    dispatch_cs_locked(ctx, guard, m_cs_rsmb_blur.Get(), &cb, sizeof(cb), srvs, 3, uavs, 1, w, h, true);
    return true;
}

bool CompGpuEngine::run_retime_mosh_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11Texture2D* src_tex, ID3D11ShaderResourceView* src_srv,
    ID3D11UnorderedAccessView* dst_uav,
    uint64_t inst_key, uint32_t w, uint32_t h, int frame, const RetimeMoshParams& p) {

    bool has_prev = false, same_frame = false;
    TemporalInstance* inst = prepare_temporal_frame_locked(ctx, guard, src_tex, src_srv, inst_key, w, h, frame, has_prev, same_frame);
    if (!inst) return false;

    if (!compute_optical_flow_locked(ctx, guard, *inst, has_prev, w, h)) return false;

    const int mode = clamp_i(p.mode, 0, 1);

    if (mode == 0) {
        const FrameSlot& prev_slot = inst->slots[1 - inst->curr_idx];
        CBFlowRetimeMosh cb{};
        cb.width      = w;
        cb.height     = h;
        cb.mode       = 0u;
        cb.blend_t    = clamp_f(p.blend_t, 0.0f, 1.0f);
        cb.has_prev   = (has_prev && prev_slot.color) ? 1u : 0u;

        ID3D11ShaderResourceView*  srvs[4] = {
            src_srv,
            (has_prev && prev_slot.color) ? prev_slot.color.srv.Get() : src_srv,
            m_shared_flow.srv.Get(),
            m_shared_conf.srv.Get()
        };
        ID3D11UnorderedAccessView* uavs[1] = { dst_uav };
        dispatch_cs_locked(ctx, guard, m_cs_flow_retime_mosh.Get(), &cb, sizeof(cb), srvs, 4, uavs, 1, w, h, true);
        return true;
    }

    // Mode 1: Datamosh Velocity-Advection (accumulates warped FP16 canvas across time)
    if (!inst->mosh_accum || inst->mosh_accum.width != w || inst->mosh_accum.height != h) {
        uint64_t old_b = inst->mosh_accum.bytes;
        m_vram_used_bytes = (m_vram_used_bytes >= old_b) ? (m_vram_used_bytes - old_b) : 0ULL;
        inst->mosh_accum.reset();
        inst->mosh_valid = false;
        evict_lru_to_budget_locked(static_cast<uint64_t>(w) * h * 8ULL, inst->key);
        if (!create_gpu_tex_locked(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, inst->mosh_accum)) {
            return false;
        }
        m_vram_used_bytes += inst->mosh_accum.bytes;
    }

    if (p.reset_mosh || !has_prev) {
        inst->mosh_valid = false;
    }

    ScopedTex mosh_out = acquire_tex_locked(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, inst->key);
    if (!mosh_out) return false;

    CBFlowRetimeMosh cb{};
    cb.width         = w;
    cb.height        = h;
    cb.mode          = 1u;
    cb.advect_scale  = clamp_f(p.advect_scale, 0.0f, 6.0f);
    cb.refresh_rate  = clamp_f(p.refresh_rate, 0.0f, 1.0f);
    cb.block_size    = clamp_f(p.block_size, 1.0f, 64.0f);
    cb.motion_thresh = clamp_f(p.motion_thresh, 0.0f, 16.0f);
    cb.has_prev      = (has_prev && inst->mosh_valid) ? 1u : 0u;

    ID3D11ShaderResourceView* srvs[4] = {
        src_srv,
        inst->mosh_accum.srv.Get(),
        m_shared_flow.srv.Get(),
        m_shared_conf.srv.Get()
    };
    ID3D11UnorderedAccessView* uavs_acc[1] = { mosh_out->gpu.uav.Get() };
    dispatch_cs_locked(ctx, guard, m_cs_flow_retime_mosh.Get(), &cb, sizeof(cb), srvs, 4, uavs_acc, 1, w, h, true);

    if (!same_frame || !inst->mosh_valid) {
        ctx->CopyResource(inst->mosh_accum.tex.Get(), mosh_out->gpu.tex.Get());
        inst->mosh_valid = true;
    }

    CBFlowRetimeMosh cb_copy{};
    cb_copy.width    = w;
    cb_copy.height   = h;
    cb_copy.mode     = 0u;
    cb_copy.has_prev = 0u;
    ID3D11ShaderResourceView*  srvs_cp[4] = { mosh_out->gpu.srv.Get(), mosh_out->gpu.srv.Get(), m_shared_flow.srv.Get(), m_shared_conf.srv.Get() };
    ID3D11UnorderedAccessView* uavs_cp[1] = { dst_uav };
    dispatch_cs_locked(ctx, guard, m_cs_flow_retime_mosh.Get(), &cb_copy, sizeof(cb_copy), srvs_cp, 4, uavs_cp, 1, w, h, false);
    return true;
}

bool CompGpuEngine::run_svgf_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11Texture2D* src_tex, ID3D11ShaderResourceView* src_srv,
    ID3D11UnorderedAccessView* dst_uav,
    uint64_t inst_key, uint32_t w, uint32_t h, int frame, const SvgfParams& p) {

    bool has_prev = false, same_frame = false;
    TemporalInstance* inst = prepare_temporal_frame_locked(ctx, guard, src_tex, src_srv, inst_key, w, h, frame, has_prev, same_frame);
    if (!inst) return false;

    if (!compute_optical_flow_locked(ctx, guard, *inst, has_prev, w, h)) return false;

    // Lazily allocate persistent SVGF ping-pong color & moments textures (FP16 HDR)
    const bool svgf_ready =
        static_cast<bool>(inst->svgf_color[0])   && inst->svgf_color[0].width == w   && inst->svgf_color[0].height == h &&
        static_cast<bool>(inst->svgf_color[1])   && inst->svgf_color[1].width == w   && inst->svgf_color[1].height == h &&
        static_cast<bool>(inst->svgf_moments[0]) && inst->svgf_moments[0].width == w && inst->svgf_moments[0].height == h &&
        static_cast<bool>(inst->svgf_moments[1]) && inst->svgf_moments[1].width == w && inst->svgf_moments[1].height == h;

    if (!svgf_ready) {
        uint64_t old_b = inst->svgf_color[0].bytes + inst->svgf_color[1].bytes +
                         inst->svgf_moments[0].bytes + inst->svgf_moments[1].bytes;
        m_vram_used_bytes = (m_vram_used_bytes >= old_b) ? (m_vram_used_bytes - old_b) : 0ULL;
        for (int i = 0; i < 2; ++i) {
            inst->svgf_color[i].reset();
            inst->svgf_moments[i].reset();
        }
        inst->svgf_valid    = false;
        inst->svgf_ema_luma = -1.0;

        evict_lru_to_budget_locked(static_cast<uint64_t>(w) * h * 32ULL, inst->key);
        for (int i = 0; i < 2; ++i) {
            if (!create_gpu_tex_locked(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, inst->svgf_color[i]) ||
                !create_gpu_tex_locked(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, inst->svgf_moments[i])) {
                uint64_t partial_b = inst->svgf_color[0].bytes + inst->svgf_color[1].bytes +
                                     inst->svgf_moments[0].bytes + inst->svgf_moments[1].bytes;
                m_vram_used_bytes = (m_vram_used_bytes >= partial_b) ? (m_vram_used_bytes - partial_b) : 0ULL;
                for (int j = 0; j < 2; ++j) {
                    inst->svgf_color[j].reset();
                    inst->svgf_moments[j].reset();
                }
                return false;
            }
            m_vram_used_bytes += inst->svgf_color[i].bytes + inst->svgf_moments[i].bytes;
        }
    }

    float deflicker_gain = 1.0f;
    const float deflicker_amt = clamp_f(p.deflicker, 0.0f, 1.0f);
    if (deflicker_amt > 0.001f) {
        int32_t raw[10] = {};
        SimilarityDelta zero_pred{};
        const FrameSlot& curr_slot = inst->slots[inst->curr_idx];
        if (readback_flow_reduction_locked(ctx, guard, curr_slot.pyr[0].srv.Get(),
                                           m_shared_flow.srv.Get(), m_shared_conf.srv.Get(),
                                           w, h, false, zero_pred, raw)) {
            SimilarityDelta sd = solve_similarity_wls(raw, w, h, false, false);
            if (sd.mean_luma > 1e-4) {
                if (inst->svgf_ema_luma <= 0.0 || !has_prev) {
                    inst->svgf_ema_luma = sd.mean_luma;
                } else if (!same_frame) {
                    inst->svgf_ema_luma = 0.85 * inst->svgf_ema_luma + 0.15 * sd.mean_luma;
                }
                double ratio = std::clamp(inst->svgf_ema_luma / sd.mean_luma, 0.65, 1.55);
                deflicker_gain = static_cast<float>(1.0 + (ratio - 1.0) * deflicker_amt);
            }
        }
    }

    // Always write to the opposite ping-pong buffer so SRVs (prev_i) never alias UAVs (write_i)
    const int prev_i  = inst->svgf_idx;
    const int write_i = 1 - prev_i;

    CBSvgf cbt{};
    cbt.width             = w;
    cbt.height            = h;
    cbt.has_history       = (has_prev && inst->svgf_valid) ? 1u : 0u;
    cbt.step_size         = 1u;
    cbt.temporal_strength = clamp_f(p.temporal_strength, 0.0f, 1.0f);
    cbt.clamp_sigma       = clamp_f(p.clamp_sigma, 0.5f, 4.0f);
    cbt.sigma_luma        = clamp_f(p.sigma_luma, 0.1f, 24.0f);
    cbt.sigma_chroma      = clamp_f(p.sigma_chroma, 0.02f, 2.0f);
    cbt.spatial_strength  = clamp_f(p.spatial_strength, 0.0f, 1.0f);
    cbt.deflicker_gain    = deflicker_gain;
    cbt.deflicker_local   = deflicker_amt * 0.65f;
    cbt.max_history       = clamp_f(p.max_history, 2.0f, 32.0f);

    ID3D11ShaderResourceView* srvs_t[5] = {
        src_srv,
        (cbt.has_history != 0u) ? inst->svgf_color[prev_i].srv.Get()   : nullptr,
        (cbt.has_history != 0u) ? inst->svgf_moments[prev_i].srv.Get() : nullptr,
        m_shared_flow.srv.Get(),
        m_shared_conf.srv.Get()
    };
    ID3D11UnorderedAccessView* uavs_t[2] = {
        inst->svgf_color[write_i].uav.Get(),
        inst->svgf_moments[write_i].uav.Get()
    };
    dispatch_cs_locked(ctx, guard, m_cs_svgf_temporal.Get(), &cbt, sizeof(cbt), srvs_t, 5, uavs_t, 2, w, h, true);

    if (!same_frame || !inst->svgf_valid) {
        inst->svgf_idx   = write_i;
        inst->svgf_valid = true;
    }

    const int passes = clamp_i(p.atrous_passes, 0, 3);
    if (passes == 0 || cbt.spatial_strength <= 0.001f) {
        cbt.spatial_strength = 0.0f;
        ScopedTex dummy_m = acquire_tex_locked(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, inst->key);
        if (!dummy_m) return false;
        ID3D11ShaderResourceView*  srvs_a[3] = { inst->svgf_color[write_i].srv.Get(), nullptr, inst->svgf_moments[write_i].srv.Get() };
        ID3D11UnorderedAccessView* uavs_a[2] = { dst_uav, dummy_m->gpu.uav.Get() };
        dispatch_cs_locked(ctx, guard, m_cs_svgf_atrous.Get(), &cbt, sizeof(cbt), srvs_a, 3, uavs_a, 2, w, h, false);
        return true;
    }

    ScopedTex ping_c = acquire_tex_locked(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, inst->key);
    ScopedTex ping_m = acquire_tex_locked(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, inst->key);
    ScopedTex pong_c = acquire_tex_locked(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, inst->key);
    ScopedTex pong_m = acquire_tex_locked(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, inst->key);
    if (!ping_c || !ping_m || !pong_c || !pong_m) return false;

    ID3D11ShaderResourceView* cur_c_srv = inst->svgf_color[write_i].srv.Get();
    ID3D11ShaderResourceView* cur_m_srv = inst->svgf_moments[write_i].srv.Get();

    for (int pass = 0; pass < passes; ++pass) {
        const bool is_last = (pass == passes - 1);
        CBSvgf cba = cbt;
        cba.step_size = 1u << static_cast<uint32_t>(pass);

        PoolTexture* dst_c_pt = ((pass & 1) == 0) ? ping_c.get() : pong_c.get();
        PoolTexture* dst_m_pt = ((pass & 1) == 0) ? ping_m.get() : pong_m.get();

        ID3D11ShaderResourceView*  srvs_a[3] = { cur_c_srv, nullptr, cur_m_srv };
        ID3D11UnorderedAccessView* uavs_a[2] = {
            is_last ? dst_uav : dst_c_pt->gpu.uav.Get(),
            dst_m_pt->gpu.uav.Get()
        };
        dispatch_cs_locked(ctx, guard, m_cs_svgf_atrous.Get(), &cba, sizeof(cba), srvs_a, 3, uavs_a, 2, w, h, false);

        // Feed the first spatial pass back into temporal history for clean multi-frame convergence (per SVGF paper!)
        if (pass == 0 && !same_frame && !is_last) {
            ctx->CopyResource(inst->svgf_color[write_i].tex.Get(), dst_c_pt->gpu.tex.Get());
        }

        cur_c_srv = dst_c_pt->gpu.srv.Get();
        cur_m_srv = dst_m_pt->gpu.srv.Get();
    }

    return true;
}

bool CompGpuEngine::run_planar_stabilizer_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11Texture2D* src_tex, ID3D11ShaderResourceView* src_srv,
    ID3D11UnorderedAccessView* dst_uav,
    uint64_t inst_key, uint32_t w, uint32_t h, int frame, double fps, const StabilizerParams& p) {

    bool has_prev = false, same_frame = false;
    TemporalInstance* inst = prepare_temporal_frame_locked(ctx, guard, src_tex, src_srv, inst_key, w, h, frame, has_prev, same_frame);
    if (!inst) return false;

    if (p.reset_track) {
        inst->stab.reset();
    }

    if (!compute_optical_flow_locked(ctx, guard, *inst, has_prev, w, h)) return false;

    if (has_prev && !same_frame) {
        const FrameSlot& curr_slot = inst->slots[inst->curr_idx];
        int32_t raw1[10] = {};
        SimilarityDelta pred{};

        if (readback_flow_reduction_locked(ctx, guard, curr_slot.pyr[0].srv.Get(),
                                           m_shared_flow.srv.Get(), m_shared_conf.srv.Get(),
                                           w, h, false, pred, raw1)) {
            SimilarityDelta est1 = solve_similarity_wls(raw1, w, h, p.stab_rotation, p.stab_scale);

            // Pass 2: Robust Cauchy IRLS rejects moving foreground objects!
            int32_t raw2[10] = {};
            SimilarityDelta est2 = est1;
            if (est1.valid_pixels >= 32 &&
                readback_flow_reduction_locked(ctx, guard, curr_slot.pyr[0].srv.Get(),
                                               m_shared_flow.srv.Get(), m_shared_conf.srv.Get(),
                                               w, h, true, est1, raw2)) {
                SimilarityDelta refined = solve_similarity_wls(raw2, w, h, p.stab_rotation, p.stab_scale);
                if (refined.valid_pixels >= 16) {
                    est2 = refined;
                }
            }

            const double dt = 1.0 / std::clamp(fps, 1.0, 240.0);
            const double max_shift = static_cast<double>((std::min)(w, h)) * 0.25;
            inst->stab.update(est2, dt,
                              clamp_f(p.min_cutoff, 0.02f, 10.0f),
                              clamp_f(p.beta, 0.0f, 5.0f),
                              clamp_f(p.strength, 0.0f, 1.0f),
                              max_shift, 0.25);
        }
    }

    // Compute auto edge-zoom factor so black borders never appear under translation/rotation
    double eff_scale = inst->stab.last_corr_scale;
    if (p.auto_zoom) {
        const double abs_x   = std::abs(inst->stab.last_corr_x);
        const double abs_y   = std::abs(inst->stab.last_corr_y);
        const double abs_rot = std::abs(inst->stab.last_corr_rot);
        const double half_w  = (std::max)(0.5 * static_cast<double>(w), 1.0);
        const double half_h  = (std::max)(0.5 * static_cast<double>(h), 1.0);
        const double c_r     = std::cos(abs_rot);
        const double s_r     = std::sin(abs_rot);
        const double req_x   = (half_w * c_r + half_h * s_r + abs_x) / half_w;
        const double req_y   = (half_h * c_r + half_w * s_r + abs_y) / half_h;
        const double zoom_req = (std::max)(1.0, (std::max)(req_x, req_y));
        const double max_z    = clamp_f(p.max_zoom, 1.0f, 2.0f);
        eff_scale = (std::max)(eff_scale, (std::min)(zoom_req, max_z));
    }

    CBPlanarWarp cb{};
    cb.width       = w;
    cb.height      = h;
    cb.dx          = static_cast<float>(-inst->stab.last_corr_x);
    cb.dy          = static_cast<float>(-inst->stab.last_corr_y);
    cb.cos_r       = static_cast<float>(std::cos(-inst->stab.last_corr_rot));
    cb.sin_r       = static_cast<float>(std::sin(-inst->stab.last_corr_rot));
    cb.inv_scale   = static_cast<float>(1.0 / (std::max)(eff_scale, 0.25));
    cb.border_mode = static_cast<uint32_t>(clamp_i(p.border_mode, 0, 2));

    ID3D11ShaderResourceView*  srvs[1] = { src_srv };
    ID3D11UnorderedAccessView* uavs[1] = { dst_uav };
    dispatch_cs_locked(ctx, guard, m_cs_planar_warp.Get(), &cb, sizeof(cb), srvs, 1, uavs, 1, w, h, false);
    return true;
}

bool CompGpuEngine::run_ibk_keyer_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
    uint32_t w, uint32_t h, const IbkKeyerParams& p) {

    ScopedTex mid = acquire_tex_locked(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, 0ULL);
    if (!mid) return false;

    CBIbkKeyer cb{};
    cb.width          = w;
    cb.height         = h;
    cb.screen_type    = static_cast<uint32_t>(clamp_i(p.screen_type, 0, 2));
    cb.view_mode      = static_cast<uint32_t>(clamp_i(p.view_mode, 0, 3));
    cb.screen_r       = clamp_f(p.screen_r, 0.0f, 1.0f);
    cb.screen_g       = clamp_f(p.screen_g, 0.0f, 1.0f);
    cb.screen_b       = clamp_f(p.screen_b, 0.0f, 1.0f);
    cb.screen_balance = clamp_f(p.screen_balance, 0.0f, 1.0f);
    cb.screen_gain    = clamp_f(p.screen_gain, 0.25f, 4.0f);
    cb.clip_black     = clamp_f(p.clip_black, 0.0f, 0.95f);
    cb.clip_white     = clamp_f(p.clip_white, cb.clip_black + 0.01f, 1.0f);
    cb.edge_softness  = clamp_f(p.edge_softness, 0.0f, 8.0f);
    cb.despill        = clamp_f(p.despill, 0.0f, 1.0f);
    cb.choke          = clamp_f(p.choke, -6.0f, 6.0f);
    cb.light_wrap     = clamp_f(p.light_wrap, 0.0f, 2.0f);
    cb.wrap_radius    = clamp_f(p.wrap_radius, 1.0f, 16.0f);
    cb.wrap_r         = clamp_f(p.wrap_r, 0.0f, 4.0f);
    cb.wrap_g         = clamp_f(p.wrap_g, 0.0f, 4.0f);
    cb.wrap_b         = clamp_f(p.wrap_b, 0.0f, 4.0f);

    // Pass 1: Screen-color matte extraction + luminance-preserving Oklab despill
    ID3D11ShaderResourceView*  srvs1[1] = { src_srv };
    ID3D11UnorderedAccessView* uavs1[1] = { mid->gpu.uav.Get() };
    dispatch_cs_locked(ctx, guard, m_cs_ibk_matte.Get(), &cb, sizeof(cb), srvs1, 1, uavs1, 1, w, h, false);

    ID3D11ShaderResourceView*  srvs2[1] = { mid->gpu.srv.Get() };
    ID3D11UnorderedAccessView* uavs2[1] = { dst_uav };
    dispatch_cs_locked(ctx, guard, m_cs_ibk_refine_wrap.Get(), &cb, sizeof(cb), srvs2, 1, uavs2, 1, w, h, false);
    return true;
}

bool CompGpuEngine::run_bezier_roto_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
    uint32_t w, uint32_t h, const BezierRotoParams& p) {

    BezierRotoData shape = p.shape;
    if (!shape.initialized || shape.node_count < 4 || shape.node_count > 8) {
        init_default_bezier_polygon(shape, clamp_i(p.seg_count, 4, 8));
    }

    const int n = clamp_i(shape.node_count, 4, 8);
    const float fw = static_cast<float>(w);
    const float fh = static_cast<float>(h);
    const float cx = fw * 0.5f;
    const float cy = fh * 0.5f;

    CBBezierRoto cb{};
    cb.width         = w;
    cb.height        = h;
    cb.seg_count     = static_cast<uint32_t>(n);
    cb.invert        = p.invert ? 1u : 0u;
    cb.feather_inner = clamp_f(p.feather_inner, 0.0f, 512.0f);
    cb.feather_outer = clamp_f(p.feather_outer, 0.0f, 512.0f);
    cb.expansion     = clamp_f(p.expansion, -256.0f, 256.0f);
    cb.view_mode     = static_cast<uint32_t>(clamp_i(p.view_mode, 0, 2));

    for (int i = 0; i < n; ++i) {
        const BezierNode& a = shape.nodes[i];
        const BezierNode& b = shape.nodes[(i + 1) % n];

        const float p0x = cx + a.x * fw;
        const float p0y = cy + a.y * fh;
        const float p1x = cx + (a.x + a.out_dx) * fw;
        const float p1y = cy + (a.y + a.out_dy) * fh;
        const float p2x = cx + (b.x + b.in_dx)  * fw;
        const float p2y = cy + (b.y + b.in_dy)  * fh;
        const float p3x = cx + b.x * fw;
        const float p3y = cy + b.y * fh;

        cb.seg_p01[i][0] = p0x; cb.seg_p01[i][1] = p0y;
        cb.seg_p01[i][2] = p1x; cb.seg_p01[i][3] = p1y;
        cb.seg_p23[i][0] = p2x; cb.seg_p23[i][1] = p2y;
        cb.seg_p23[i][2] = p3x; cb.seg_p23[i][3] = p3y;
    }

    ID3D11ShaderResourceView*  srvs[1] = { src_srv };
    ID3D11UnorderedAccessView* uavs[1] = { dst_uav };
    dispatch_cs_locked(ctx, guard, m_cs_bezier_roto.Get(), &cb, sizeof(cb), srvs, 1, uavs, 1, w, h, false);
    return true;
}

bool CompGpuEngine::run_optical_flares_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
    uint32_t w, uint32_t h, const OpticalFlaresParams& p) {

    CBOpticalFlares cb{};
    cb.width       = w;
    cb.height      = h;
    cb.light_u     = clamp_f(0.5f + p.light_x, -1.5f, 2.5f);
    cb.light_v     = clamp_f(0.5f + p.light_y, -1.5f, 2.5f);
    cb.intensity   = clamp_f(p.intensity, 0.0f, 16.0f);
    cb.scale       = clamp_f(p.scale, 0.1f, 4.0f);
    cb.chroma_disp = clamp_f(p.chroma_disp, 0.0f, 1.0f);
    cb.anamorphic  = clamp_f(p.anamorphic, 0.0f, 4.0f);
    cb.starburst   = clamp_f(p.starburst, 0.0f, 4.0f);
    cb.blades      = static_cast<float>(clamp_i(p.blades, 4, 12));
    cb.ghost_str   = clamp_f(p.ghost_str, 0.0f, 4.0f);
    cb.hoop_str    = clamp_f(p.hoop_str, 0.0f, 4.0f);
    cb.dirt_str    = clamp_f(p.dirt_str, 0.0f, 3.0f);
    cb.tint_r      = clamp_f(p.tint_r, 0.0f, 4.0f);
    cb.tint_g      = clamp_f(p.tint_g, 0.0f, 4.0f);
    cb.tint_b      = clamp_f(p.tint_b, 0.0f, 4.0f);
    cb.flare_only  = p.flare_only ? 1u : 0u;
    cb.blade_rot   = p.blade_rot * kDegToRad;

    ID3D11ShaderResourceView*  srvs[1] = { src_srv };
    ID3D11UnorderedAccessView* uavs[1] = { dst_uav };
    dispatch_cs_locked(ctx, guard, m_cs_optical_flares.Get(), &cb, sizeof(cb), srvs, 1, uavs, 1, w, h, false);
    return true;
}

ComPtr<ID3D11ShaderResourceView> CompGpuEngine::probe_external_depth_srv_locked(
    ID3D11Device* dev, int requested_source, uint32_t& out_depth_mode) const noexcept {

    if (requested_source == 3) {
        out_depth_mode = 3u;
        return nullptr;
    }
    if (requested_source == 4) {
        out_depth_mode = 4u;
        return nullptr;
    }

    if (requested_source == 0 || requested_source == 1) {
        if (auto s3d_srv = resolve_plugin_srv_same_device(dev, L"Mesh3D.aux2", "Mesh3D_GetLastDepthSRV")) {
            out_depth_mode = 1u;
            return s3d_srv;
        }
    }
    if (requested_source == 0 || requested_source == 2) {
        if (auto sai_srv = resolve_plugin_srv_same_device(dev, L"SmartFX.aux2", "SmartFX_GetLastDepthSRV")) {
            out_depth_mode = 2u;
            return sai_srv;
        }
    }

    out_depth_mode = 4u;
    return nullptr;
}

bool CompGpuEngine::run_z_defocus_locked(
    ID3D11Device* dev, ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
    uint32_t w, uint32_t h, int frame, const ZDefocusParams& p) {

    ScopedTex coc_tex = acquire_tex_locked(w, h, DXGI_FORMAT_R16G16_FLOAT, 0ULL);
    if (!coc_tex) return false;

    uint32_t depth_mode = 4u;
    ComPtr<ID3D11ShaderResourceView> ext_depth = probe_external_depth_srv_locked(dev, clamp_i(p.depth_source, 0, 4), depth_mode);
    aul2box_bus::ScopedSrvRef stbn_srv = aul2box_bus::acquire_stbn_srv(dev);

    CBZDefocus cb{};
    cb.width            = w;
    cb.height           = h;
    cb.depth_mode       = depth_mode;
    cb.invert_depth     = p.invert_depth ? 1u : 0u;
    cb.focal_depth      = clamp_f(p.focal_depth, 0.0f, 1.0f);
    cb.aperture         = clamp_f(p.aperture, 0.1f, 8.0f);
    cb.max_coc          = clamp_f(p.max_coc, 1.0f, 48.0f);
    cb.blades           = static_cast<float>(clamp_i(p.blades, 0, 12));
    cb.blade_rot        = p.blade_rot * kDegToRad;
    cb.highlight_boost  = clamp_f(p.highlight_boost, 0.0f, 4.0f);
    cb.depth_scale      = clamp_f(p.depth_scale, 0.5f, 100.0f);
    cb.viz_mode         = static_cast<uint32_t>(clamp_i(p.viz_mode, 0, 2));
    cb.catseye_strength = clamp_f(p.catseye_strength, 0.0f, 2.5f);
    cb.barrel_ratio     = clamp_f(p.barrel_ratio, 0.75f, 1.6f);
    cb.frame_idx        = static_cast<uint32_t>((std::max)(frame, 0));
    cb.has_stbn         = stbn_srv ? 1u : 0u;

    ID3D11ShaderResourceView*  srvs1[2] = { src_srv, ext_depth ? ext_depth.Get() : src_srv };
    ID3D11UnorderedAccessView* uavs1[1] = { coc_tex->gpu.uav.Get() };
    dispatch_cs_locked(ctx, guard, m_cs_zdefocus_coc.Get(), &cb, sizeof(cb), srvs1, 2, uavs1, 1, w, h, true);

    ID3D11ShaderResourceView*  srvs2[3] = {
        src_srv,
        coc_tex->gpu.srv.Get(),
        stbn_srv ? stbn_srv.get() : m_dummy_stbn_srv.Get()
    };
    ID3D11UnorderedAccessView* uavs2[2] = { nullptr, dst_uav };
    dispatch_cs_locked(ctx, guard, m_cs_zdefocus_bokeh.Get(), &cb, sizeof(cb), srvs2, 3, uavs2, 2, w, h, true);
    return true;
}

bool CompGpuEngine::run_smartvector_uv_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11Texture2D* src_tex, ID3D11ShaderResourceView* src_srv,
    ID3D11UnorderedAccessView* dst_uav,
    uint64_t inst_key, uint32_t w, uint32_t h, int frame, const SmartVectorParams& p) {

    bool has_prev = false, same_frame = false;
    TemporalInstance* inst = prepare_temporal_frame_locked(ctx, guard, src_tex, src_srv, inst_key, w, h, frame, has_prev, same_frame);
    if (!inst) return false;

    D3D11_TEXTURE2D_DESC src_desc{};
    src_tex->GetDesc(&src_desc);

    const bool sv_ready =
        static_cast<bool>(inst->sv_ref_color) && inst->sv_ref_color.width == w && inst->sv_ref_color.height == h &&
        inst->sv_ref_color.format == src_desc.Format &&
        static_cast<bool>(inst->sv_uv[0])     && inst->sv_uv[0].width == w && inst->sv_uv[0].height == h &&
        static_cast<bool>(inst->sv_uv[1])     && inst->sv_uv[1].width == w && inst->sv_uv[1].height == h &&
        static_cast<bool>(inst->sv_conf[0])   && inst->sv_conf[0].width == w && inst->sv_conf[0].height == h &&
        static_cast<bool>(inst->sv_conf[1])   && inst->sv_conf[1].width == w && inst->sv_conf[1].height == h;

    if (!sv_ready) {
        uint64_t old_b = inst->sv_ref_color.bytes + inst->sv_uv[0].bytes + inst->sv_uv[1].bytes +
                         inst->sv_conf[0].bytes + inst->sv_conf[1].bytes;
        m_vram_used_bytes = (m_vram_used_bytes >= old_b) ? (m_vram_used_bytes - old_b) : 0ULL;
        inst->sv_ref_color.reset();
        inst->sv_uv[0].reset(); inst->sv_uv[1].reset();
        inst->sv_conf[0].reset(); inst->sv_conf[1].reset();
        inst->sv_valid = false;

        uint64_t need = static_cast<uint64_t>(w) * h * (bytes_per_pixel(src_desc.Format) + 20ULL);
        evict_lru_to_budget_locked(need, inst->key);

        bool alloc_ok =
            create_gpu_tex_locked(w, h, src_desc.Format,           inst->sv_ref_color) &&
            create_gpu_tex_locked(w, h, DXGI_FORMAT_R32G32_FLOAT,  inst->sv_uv[0]) &&
            create_gpu_tex_locked(w, h, DXGI_FORMAT_R32G32_FLOAT,  inst->sv_uv[1]) &&
            create_gpu_tex_locked(w, h, DXGI_FORMAT_R16_FLOAT,     inst->sv_conf[0]) &&
            create_gpu_tex_locked(w, h, DXGI_FORMAT_R16_FLOAT,     inst->sv_conf[1]);
        if (!alloc_ok) {
            inst->sv_ref_color.reset();
            inst->sv_uv[0].reset(); inst->sv_uv[1].reset();
            inst->sv_conf[0].reset(); inst->sv_conf[1].reset();
            return false;
        }
        m_vram_used_bytes += inst->sv_ref_color.bytes + inst->sv_uv[0].bytes + inst->sv_uv[1].bytes +
                             inst->sv_conf[0].bytes + inst->sv_conf[1].bytes;
    }

    if (!compute_optical_flow_locked(ctx, guard, *inst, has_prev, w, h)) return false;

    const float occ_sig = clamp_f(p.occ_sigma, 0.25f, 16.0f);
    CBSmartVector cb{};
    cb.width           = w;
    cb.height          = h;
    cb.output_mode     = static_cast<uint32_t>(clamp_i(p.output_mode, 0, 2));
    cb.use_lighting    = p.use_lighting ? 1u : 0u;
    cb.inv_occ_sigma2  = 0.5f / (occ_sig * occ_sig);
    cb.blend           = clamp_f(p.blend, 0.0f, 1.0f);
    cb.bilateral_sigma = clamp_f(p.bilateral_sigma, 0.02f, 1.0f);
    cb.uv_decay        = clamp_f(p.uv_decay, 0.5f, 1.0f);

    const int prev_i  = inst->sv_idx;
    const int write_i = 1 - prev_i;

    const bool do_init = (!has_prev || !inst->sv_valid || p.reset_ref);
    if (do_init) {
        ctx->CopyResource(inst->sv_ref_color.tex.Get(), src_tex);
        ID3D11UnorderedAccessView* init_uavs[2] = { inst->sv_uv[prev_i].uav.Get(), inst->sv_conf[prev_i].uav.Get() };
        dispatch_cs_locked(ctx, guard, m_cs_smartvector_init.Get(), &cb, sizeof(cb), nullptr, 0, init_uavs, 2, w, h, false);

        ID3D11ShaderResourceView* res_srvs[6] = {
            src_srv, m_shared_flow.srv.Get(), m_shared_flow.srv.Get(),
            inst->sv_uv[prev_i].srv.Get(), inst->sv_conf[prev_i].srv.Get(), inst->sv_ref_color.srv.Get()
        };
        ID3D11UnorderedAccessView* res_uavs[3] = {
            inst->sv_uv[write_i].uav.Get(), inst->sv_conf[write_i].uav.Get(), dst_uav
        };
        dispatch_cs_locked(ctx, guard, m_cs_smartvector_resolve.Get(), &cb, sizeof(cb), res_srvs, 6, res_uavs, 3, w, h, true);
        inst->sv_idx   = write_i;
        inst->sv_valid = true;
        return true;
    }

    // Compute backward optical flow (prev -> curr) for Sundaram/Brox forward-backward consistency mask!
    ScopedTex bwd_flow = acquire_tex_locked(w, h, DXGI_FORMAT_R16G16_FLOAT, inst->key);
    ScopedTex bwd_conf = acquire_tex_locked(w, h, DXGI_FORMAT_R16_FLOAT,    inst->key);
    ScopedTex adv_uv   = acquire_tex_locked(w, h, DXGI_FORMAT_R32G32_FLOAT, inst->key);
    ScopedTex adv_conf = acquire_tex_locked(w, h, DXGI_FORMAT_R16_FLOAT,    inst->key);
    if (!bwd_flow || !bwd_conf || !adv_uv || !adv_conf) return false;

    const FrameSlot& curr_slot = inst->slots[inst->curr_idx];
    const FrameSlot& prev_slot = inst->slots[1 - inst->curr_idx];
    if (!compute_flow_pair_locked(ctx, guard, prev_slot, curr_slot,
                                  bwd_flow->gpu.uav.Get(), bwd_conf->gpu.uav.Get(), inst->key, w, h)) {
        return false;
    }

    // Stage 1: 5-tap Catmull-Rom advection + Forward-Backward Occlusion Mask
    ID3D11ShaderResourceView* adv_srvs[5] = {
        src_srv, m_shared_flow.srv.Get(), bwd_flow->gpu.srv.Get(),
        inst->sv_uv[prev_i].srv.Get(), inst->sv_conf[prev_i].srv.Get()
    };
    ID3D11UnorderedAccessView* adv_uavs[2] = { adv_uv->gpu.uav.Get(), adv_conf->gpu.uav.Get() };
    dispatch_cs_locked(ctx, guard, m_cs_smartvector_advect.Get(), &cb, sizeof(cb), adv_srvs, 5, adv_uavs, 2, w, h, true);

    // Stage 2: UV Jacobian Fold Guard + Bilateral Heal + Warped Ref / STMap / Confidence Output
    ID3D11ShaderResourceView* res_srvs[6] = {
        src_srv, m_shared_flow.srv.Get(), bwd_flow->gpu.srv.Get(),
        adv_uv->gpu.srv.Get(), adv_conf->gpu.srv.Get(), inst->sv_ref_color.srv.Get()
    };
    ID3D11UnorderedAccessView* res_uavs[3] = {
        inst->sv_uv[write_i].uav.Get(), inst->sv_conf[write_i].uav.Get(), dst_uav
    };
    dispatch_cs_locked(ctx, guard, m_cs_smartvector_resolve.Get(), &cb, sizeof(cb), res_srvs, 6, res_uavs, 3, w, h, true);

    if (!same_frame) {
        inst->sv_idx = write_i;
    }
    return true;
}

bool CompGpuEngine::run_laplacian_blend_locked(
    ID3D11Device* dev, ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11Texture2D* src_tex, ID3D11ShaderResourceView* src_srv,
    ID3D11UnorderedAccessView* dst_uav,
    uint64_t inst_key, uint32_t w, uint32_t h, const LaplacianBlendParams& p) {

    D3D11_TEXTURE2D_DESC src_desc{};
    src_tex->GetDesc(&src_desc);

    if (p.capture_b && inst_key != 0ULL) {
        ++m_tick;
        auto& inst_ptr = m_instances[inst_key];
        if (!inst_ptr) {
            inst_ptr = std::make_unique<TemporalInstance>();
            inst_ptr->key = inst_key;
        }
        TemporalInstance& inst = *inst_ptr;
        inst.last_tick = m_tick;

        if (!inst.lap_plate_b || inst.lap_plate_b.width != w || inst.lap_plate_b.height != h ||
            inst.lap_plate_b.format != src_desc.Format) {
            uint64_t old_b = inst.lap_plate_b.bytes;
            m_vram_used_bytes = (m_vram_used_bytes >= old_b) ? (m_vram_used_bytes - old_b) : 0ULL;
            inst.lap_plate_b.reset();
            evict_lru_to_budget_locked(static_cast<uint64_t>(w) * h * bytes_per_pixel(src_desc.Format), inst_key);
            if (!create_gpu_tex_locked(w, h, src_desc.Format, inst.lap_plate_b)) {
                return false;
            }
            m_vram_used_bytes += inst.lap_plate_b.bytes;
        }
        ctx->CopyResource(inst.lap_plate_b.tex.Get(), src_tex);
        inst.lap_b_valid = true;
        return true;
    }

    ID3D11ShaderResourceView* b_plate_srv = nullptr;
    if (inst_key != 0ULL) {
        auto it = m_instances.find(inst_key);
        if (it != m_instances.end() && it->second->lap_b_valid && it->second->lap_plate_b) {
            it->second->last_tick = ++m_tick;
            b_plate_srv = it->second->lap_plate_b.srv.Get();
        }
    }

    const int req_mask = clamp_i(p.mask_mode, 0, 3);
    aul2box_bus::ScopedSrvRef matte_srv;
    uint32_t eff_mask = static_cast<uint32_t>(req_mask);
    if (req_mask == 3) {
        matte_srv = aul2box_bus::acquire_matte_srv(dev);
        if (!matte_srv) eff_mask = 0u;
    }

    const int max_levels = clamp_i(p.levels, 2, 6);
    int n_levels = 1;
    uint32_t lw[6] = { w, 0, 0, 0, 0, 0 };
    uint32_t lh[6] = { h, 0, 0, 0, 0, 0 };
    for (int k = 1; k < max_levels; ++k) {
        uint32_t nw = (std::max)(lw[k - 1] >> 1u, 1u);
        uint32_t nh = (std::max)(lh[k - 1] >> 1u, 1u);
        if (nw < 4u || nh < 4u) break;
        lw[k] = nw;
        lh[k] = nh;
        ++n_levels;
    }

    ScopedTex gA[6], gB[6], gM[6], lapOut[6];
    for (int k = 0; k < n_levels; ++k) {
        gA[k]     = acquire_tex_locked(lw[k], lh[k], DXGI_FORMAT_R16G16B16A16_FLOAT, inst_key);
        gB[k]     = acquire_tex_locked(lw[k], lh[k], DXGI_FORMAT_R16G16B16A16_FLOAT, inst_key);
        gM[k]     = acquire_tex_locked(lw[k], lh[k], DXGI_FORMAT_R16G16B16A16_FLOAT, inst_key);
        lapOut[k] = acquire_tex_locked(lw[k], lh[k], DXGI_FORMAT_R16G16B16A16_FLOAT, inst_key);
        if (!gA[k] || !gB[k] || !gM[k] || !lapOut[k]) return false;
    }

    // Pass 1: Prepare Level-0 Unpremultiplied A, B (dilated) & Soft Mask M
    CBLaplacian cb{};
    cb.dst_w       = w;
    cb.dst_h       = h;
    cb.src_w       = w;
    cb.src_h       = h;
    cb.mask_mode   = eff_mask;
    cb.has_b_plate = b_plate_srv ? 1u : 0u;
    cb.param0      = clamp_f(p.param0, 0.0f, 1.0f);
    cb.param1      = (eff_mask == 2u) ? (p.param1 * kDegToRad) : clamp_f(p.param1, 0.0f, 1.0f);
    cb.param2      = clamp_f(p.param2, 0.002f, 2.0f);
    cb.param3      = clamp_f(p.param3, 0.002f, 1.0f);
    cb.bg_tint[0]  = clamp_f(p.bg_r, 0.0f, 16.0f);
    cb.bg_tint[1]  = clamp_f(p.bg_g, 0.0f, 16.0f);
    cb.bg_tint[2]  = clamp_f(p.bg_b, 0.0f, 16.0f);
    cb.bg_tint[3]  = p.invert_mask ? 1.0f : 0.0f;

    {
        ID3D11ShaderResourceView*  srvs[3] = {
            src_srv,
            b_plate_srv ? b_plate_srv : m_dummy_rgba_srv.Get(),
            matte_srv   ? matte_srv.get() : m_dummy_rgba_srv.Get()
        };
        ID3D11UnorderedAccessView* uavs[3] = { gA[0]->gpu.uav.Get(), gB[0]->gpu.uav.Get(), gM[0]->gpu.uav.Get() };
        dispatch_cs_locked(ctx, guard, m_cs_lap_prep_inputs.Get(), &cb, sizeof(cb), srvs, 3, uavs, 3, w, h, true);
    }

    // Pass 2: Build Gaussian Pyramids via 3-tap Hardware-Bilinear Burt-Adelson [1,4,6,4,1]/16
    auto reduce_level = [&](const ScopedTex& src_t, const ScopedTex& dst_t) -> bool {
        const uint32_t sw = src_t->gpu.width;
        const uint32_t sh = src_t->gpu.height;
        const uint32_t dw = dst_t->gpu.width;
        const uint32_t dh = dst_t->gpu.height;
        ScopedTex tmp_h = acquire_tex_locked(sw, sh, DXGI_FORMAT_R16G16B16A16_FLOAT, inst_key);
        if (!tmp_h) return false;

        CBLaplacian cbh{};
        cbh.dst_w = sw; cbh.dst_h = sh; cbh.src_w = sw; cbh.src_h = sh;
        ID3D11ShaderResourceView*  s1[1] = { src_t->gpu.srv.Get() };
        ID3D11UnorderedAccessView* u1[1] = { tmp_h->gpu.uav.Get() };
        dispatch_cs_locked(ctx, guard, m_cs_lap_reduce_h.Get(), &cbh, sizeof(cbh), s1, 1, u1, 1, sw, sh, true);

        CBLaplacian cbv{};
        cbv.dst_w = dw; cbv.dst_h = dh; cbv.src_w = sw; cbv.src_h = sh;
        ID3D11ShaderResourceView*  s2[1] = { tmp_h->gpu.srv.Get() };
        ID3D11UnorderedAccessView* u2[1] = { dst_t->gpu.uav.Get() };
        dispatch_cs_locked(ctx, guard, m_cs_lap_reduce_v.Get(), &cbv, sizeof(cbv), s2, 1, u2, 1, dw, dh, true);
        return true;
    };

    for (int k = 1; k < n_levels; ++k) {
        if (!reduce_level(gA[k - 1], gA[k]) ||
            !reduce_level(gB[k - 1], gB[k]) ||
            !reduce_level(gM[k - 1], gM[k])) {
            return false;
        }
    }

    // Pass 3: Single-Pass Fused Signed Laplacian Extraction + Frequency-Matched Spline Blend
    for (int k = 0; k < n_levels; ++k) {
        const bool coarsest = (k == n_levels - 1);
        CBLaplacian cbb{};
        cbb.dst_w       = lw[k];
        cbb.dst_h       = lh[k];
        cbb.src_w       = lw[k];
        cbb.src_h       = lh[k];
        cbb.is_coarsest = coarsest ? 1u : 0u;

        ID3D11ShaderResourceView* srvs[5] = {
            gA[k]->gpu.srv.Get(),
            gB[k]->gpu.srv.Get(),
            gM[k]->gpu.srv.Get(),
            coarsest ? m_dummy_rgba_srv.Get() : gA[k + 1]->gpu.srv.Get(),
            coarsest ? m_dummy_rgba_srv.Get() : gB[k + 1]->gpu.srv.Get()
        };
        ID3D11UnorderedAccessView* uavs[1] = { lapOut[k]->gpu.uav.Get() };
        dispatch_cs_locked(ctx, guard, m_cs_lap_blend_band.Get(), &cbb, sizeof(cbb), srvs, 5, uavs, 1, lw[k], lh[k], true);
    }

    // Release Gaussian pyramids early so pool textures are reusable for reconstruction
    for (int k = 0; k < n_levels; ++k) {
        gA[k].release();
        gB[k].release();
        gM[k].release();
    }

    // Pass 4: Bottom-Up Multi-Band Reconstruction R_k = L_out_k + Expand(R_{k+1})
    ScopedTex prev_rec = std::move(lapOut[n_levels - 1]);
    for (int k = n_levels - 2; k >= 0; --k) {
        const bool is_final = (k == 0);
        ScopedTex cur_rec;
        ID3D11UnorderedAccessView* out_uav = dst_uav;
        if (!is_final) {
            cur_rec = acquire_tex_locked(lw[k], lh[k], DXGI_FORMAT_R16G16B16A16_FLOAT, inst_key);
            if (!cur_rec) return false;
            out_uav = cur_rec->gpu.uav.Get();
        }

        CBLaplacian cbr{};
        cbr.dst_w    = lw[k];
        cbr.dst_h    = lh[k];
        cbr.src_w    = lw[k + 1];
        cbr.src_h    = lh[k + 1];
        cbr.is_final = is_final ? 1u : 0u;

        ID3D11ShaderResourceView*  srvs[2] = { lapOut[k]->gpu.srv.Get(), prev_rec->gpu.srv.Get() };
        ID3D11UnorderedAccessView* uavs[1] = { out_uav };
        dispatch_cs_locked(ctx, guard, m_cs_lap_reconstruct.Get(), &cbr, sizeof(cbr), srvs, 2, uavs, 1, lw[k], lh[k], true);

        if (!is_final) {
            prev_rec = std::move(cur_rec);
        }
    }

    return true;
}

bool CompGpuEngine::execute_command(
    ID3D11Texture2D* obj_tex, uint64_t instance_key, int frame, double fps, const CompGpuCommand& cmd) {
    if (!obj_tex || cmd.op == CompOp::None) return false;

    D3D11_TEXTURE2D_DESC desc{};
    obj_tex->GetDesc(&desc);
    if (desc.Width == 0u || desc.Height == 0u || desc.Width > kMaxTextureDim || desc.Height > kMaxTextureDim) {
        return false;
    }
    if (desc.SampleDesc.Count != 1u || desc.ArraySize != 1u) {
        log_warn(L"CompKit: unsupported MSAA or Texture2DArray host texture skipped safely");
        return false;
    }
    if (!is_supported_color_format(desc.Format)) {
        log_warn(L"CompKit: unsupported texture DXGI_FORMAT skipped safely");
        return false;
    }
    uint64_t pixels = 0ULL;
    if (!checked_mul_u64(desc.Width, desc.Height, pixels) || pixels > kMaxTexturePixels) {
        return false;
    }

    ComPtr<ID3D11Device> dev;
    obj_tex->GetDevice(dev.GetAddressOf());
    if (!dev) return false;

    ComPtr<ID3D11DeviceContext> ctx;
    dev->GetImmediateContext(ctx.GetAddressOf());
    if (!ctx) return false;

    const uint64_t eff_key = (cmd.instance_override != 0ULL) ? cmd.instance_override : instance_key;

    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    if (!ensure_device_locked(dev.Get())) {
        return false;
    }

    // RAII State Guard: saves/restores VP/BS/RS and unbinds all RTV/SRV/UAV hazards
    D3D11StateGuard state_guard(ctx.Get());

    if (m_pending_flush.exchange(false, std::memory_order_acq_rel)) {
        state_guard.flush_vram_reclaim();
    }

    // Snapshot source texture so input SRV never aliases output UAV
    ScopedTex src_copy = acquire_tex_locked(desc.Width, desc.Height, desc.Format, eff_key);
    if (!src_copy) return false;
    ctx->CopySubresourceRegion(src_copy->gpu.tex.Get(), 0, 0, 0, 0, obj_tex, 0, nullptr);

    ComPtr<ID3D11UnorderedAccessView> direct_uav;
    ScopedTex fallback_dst;
    ID3D11UnorderedAccessView* dst_uav = nullptr;

    if ((desc.BindFlags & D3D11_BIND_UNORDERED_ACCESS) != 0 && desc.SampleDesc.Count == 1) {
        if (SUCCEEDED(dev->CreateUnorderedAccessView(obj_tex, nullptr, direct_uav.GetAddressOf()))) {
            dst_uav = direct_uav.Get();
        }
    }
    if (!dst_uav) {
        fallback_dst = acquire_tex_locked(desc.Width, desc.Height, desc.Format, eff_key);
        if (!fallback_dst) return false;
        dst_uav = fallback_dst->gpu.uav.Get();
    }

    bool ok = false;
    switch (cmd.op) {
        case CompOp::RsmbBlur:
            ok = run_rsmb_locked(ctx.Get(), state_guard, src_copy->gpu.tex.Get(), src_copy->gpu.srv.Get(),
                                 dst_uav, eff_key, desc.Width, desc.Height, frame, cmd.rsmb);
            break;
        case CompOp::FlowRetimeMosh:
            ok = run_retime_mosh_locked(ctx.Get(), state_guard, src_copy->gpu.tex.Get(), src_copy->gpu.srv.Get(),
                                        dst_uav, eff_key, desc.Width, desc.Height, frame, cmd.retime);
            break;
        case CompOp::SvgfDenoise:
            ok = run_svgf_locked(ctx.Get(), state_guard, src_copy->gpu.tex.Get(), src_copy->gpu.srv.Get(),
                                 dst_uav, eff_key, desc.Width, desc.Height, frame, cmd.svgf);
            break;
        case CompOp::PlanarStabilizer:
            ok = run_planar_stabilizer_locked(ctx.Get(), state_guard, src_copy->gpu.tex.Get(), src_copy->gpu.srv.Get(),
                                              dst_uav, eff_key, desc.Width, desc.Height, frame, fps, cmd.stab);
            break;
        case CompOp::IbkKeyer:
            ok = run_ibk_keyer_locked(ctx.Get(), state_guard, src_copy->gpu.srv.Get(), dst_uav,
                                      desc.Width, desc.Height, cmd.ibk);
            break;
        case CompOp::BezierRoto:
            ok = run_bezier_roto_locked(ctx.Get(), state_guard, src_copy->gpu.srv.Get(), dst_uav,
                                        desc.Width, desc.Height, cmd.roto);
            break;
        case CompOp::OpticalFlares:
            ok = run_optical_flares_locked(ctx.Get(), state_guard, src_copy->gpu.srv.Get(), dst_uav,
                                           desc.Width, desc.Height, cmd.flare);
            break;
        case CompOp::ZDefocus:
            ok = run_z_defocus_locked(dev.Get(), ctx.Get(), state_guard, src_copy->gpu.srv.Get(), dst_uav,
                                      desc.Width, desc.Height, frame, cmd.zdefocus);
            break;
        case CompOp::SmartVectorUv:
            ok = run_smartvector_uv_locked(ctx.Get(), state_guard, src_copy->gpu.tex.Get(), src_copy->gpu.srv.Get(),
                                           dst_uav, eff_key, desc.Width, desc.Height, frame, cmd.smartvec);
            break;
        case CompOp::LaplacianBlend:
            ok = run_laplacian_blend_locked(dev.Get(), ctx.Get(), state_guard, src_copy->gpu.tex.Get(), src_copy->gpu.srv.Get(),
                                            dst_uav, eff_key, desc.Width, desc.Height, cmd.laplacian);
            break;
        default:
            ok = true;
            break;
    }

    if (ok && fallback_dst) {
        state_guard.unbind_compute_io();
        ctx->CopySubresourceRegion(obj_tex, 0, 0, 0, 0, fallback_dst->gpu.tex.Get(), 0, nullptr);
    }

    if (m_pending_flush.exchange(false, std::memory_order_acq_rel)) {
        state_guard.flush_vram_reclaim();
    }

    return ok;
}

}
