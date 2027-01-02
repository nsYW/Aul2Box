#include "gpu_comp_engine.hpp"
#include "../../PublicSDK/frame_graph.hpp"

#include "cs_luma_extract_dxbc.hpp"
#include "cs_pyramid_down_dxbc.hpp"
#include "cs_flow_lk_refine_dxbc.hpp"
#include "cs_flow_smooth_dxbc.hpp"
#include "cs_flow_reduce_dxbc.hpp"
#include "cs_planar_track_sample_dxbc.hpp"
#include "cs_rsmb_tile_max_dxbc.hpp"
#include "cs_rsmb_neighbor_max_dxbc.hpp"
#include "cs_rsmb_blur_dxbc.hpp"
#include "cs_flow_retime_mosh_dxbc.hpp"
#include "cs_planar_warp_dxbc.hpp"
#include "cs_svgf_temporal_dxbc.hpp"
#include "cs_svgf_atrous_dxbc.hpp"
#include "cs_ibk_cleanplate_init_dxbc.hpp"
#include "cs_ibk_cleanplate_stack_dxbc.hpp"
#include "cs_ibk_matte_dxbc.hpp"
#include "cs_ibk_edge_extend_dxbc.hpp"
#include "cs_ibk_gauss_h_dxbc.hpp"
#include "cs_ibk_gauss_v_dxbc.hpp"
#include "cs_ibk_refine_wrap_dxbc.hpp"
#include "cs_bezier_roto_dxbc.hpp"
#include "cs_optical_flares_dxbc.hpp"
#include "cs_zdefocus_coc_dxbc.hpp"
#include "cs_zdefocus_tile_coc_dxbc.hpp"
#include "cs_zdefocus_dilate_coc_dxbc.hpp"
#include "cs_zdefocus_bokeh_dxbc.hpp"
#include "cs_smartvector_init_dxbc.hpp"
#include "cs_smartvector_advect_dxbc.hpp"
#include "cs_smartvector_resolve_dxbc.hpp"
#include "cs_lap_prep_inputs_dxbc.hpp"
#include "cs_lap_reduce_h_dxbc.hpp"
#include "cs_lap_reduce_v_dxbc.hpp"
#include "cs_lap_blend_band_dxbc.hpp"
#include "cs_lap_reconstruct_dxbc.hpp"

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
    float    pred_a0;
    float    pred_a1;
    float    pred_b0;
    float    pred_b1;
    uint32_t use_irls;
    float    irls_sigma;
    float    pad0;
    float    pad1;
    float    quad_c01[4];
    float    quad_c23[4];
};
static_assert(sizeof(CBFlow) == 112 && (sizeof(CBFlow) % 16) == 0);

struct alignas(16) CBRsmb {
    uint32_t width;
    uint32_t height;
    float    shutter_scale;
    uint32_t samples;
    float    max_blur_px;
    float    center_weight;
    uint32_t viz_mode;
    uint32_t frame;
    uint32_t tile_w;
    uint32_t tile_h;
    uint32_t dilate_stride;
    uint32_t pad0;
};
static_assert(sizeof(CBRsmb) == 48 && (sizeof(CBRsmb) % 16) == 0);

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
    uint32_t has_bidir;
    float    pad1;
    int32_t  profile;
    float    dx,dy,cx,cy;
    float    basis_x,basis_y, mix, amplitude;
    float    phase, cycles, zoom, seed;
    uint32_t slot, used, capacity, hold;
    uint32_t codec_tear;
    float    scatter_density;
    float    block_vary;
    float    dir_bias;
    float    dir_cos;
    float    dir_sin;
    float    motion_mix;
    float    match_block;
};
static_assert(sizeof(CBFlowRetimeMosh) == 144 && (sizeof(CBFlowRetimeMosh) % 16) == 0);

struct alignas(16) CBPlanarWarp {
    uint32_t width;
    uint32_t height;
    uint32_t border_mode;
    uint32_t overlay_mode;
    float    h_row0[4];
    float    h_row1[4];
    float    h_row2[4];
    float    quad_c01[4];
    float    quad_c23[4];
    float    grid[64][2];
};
static_assert(sizeof(CBPlanarWarp) == 608 && (sizeof(CBPlanarWarp) % 16) == 0);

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
    float    clean_plate_amt;
    float    edge_extend;
    uint32_t step_px;
    uint32_t has_bg_plate;
    uint32_t pad0;
};
static_assert(sizeof(CBIbkKeyer) == 96 && (sizeof(CBIbkKeyer) % 16) == 0);

struct alignas(16) RotoShapeGpu {
    uint32_t meta[4];        // seg_count, bool_op, invert, enabled
    float    params[4];      // feather_inner, feather_outer, expansion, opacity
    float    aabb[4];        // min_x, min_y, max_x, max_y
    float    seg_p01[8][4];
    float    seg_p23[8][4];
    float    edge_f03[4];
    float    edge_f47[4];
};
static_assert(sizeof(RotoShapeGpu) == 336);

struct alignas(16) CBBezierRoto {
    uint32_t     width;
    uint32_t     height;
    uint32_t     shape_count;
    uint32_t     global_invert;
    uint32_t     view_mode;
    uint32_t     use_homography;
    uint32_t     pad0;
    uint32_t     pad1;
    float        inv_h0[4];
    float        inv_h1[4];
    float        inv_h2[4];
    RotoShapeGpu shapes[8];
};
static_assert(sizeof(CBBezierRoto) == 2768 && sizeof(CBBezierRoto) <= CompGpuEngine::kDynamicCbBytes && (sizeof(CBBezierRoto) % 16) == 0);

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
    uint32_t tile_w;
    uint32_t tile_h;
    uint32_t dilate_stride;
    uint32_t pad0;
};
static_assert(sizeof(CBZDefocus) == 80 && (sizeof(CBZDefocus) % 16) == 0);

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

} // namespace

uint64_t CompGpuEngine::flow_cache_budget_bytes() const noexcept {
    const int mb = std::clamp(g_compkit_flow_cache_mb.load(std::memory_order_relaxed), 32, 512);
    return static_cast<uint64_t>(mb) * 1024ULL * 1024ULL;
}

DXGI_FORMAT CompGpuEngine::flow_texture_format() const noexcept {
    return g_compkit_use_fp16.load(std::memory_order_relaxed)
        ? DXGI_FORMAT_R16G16_FLOAT
        : DXGI_FORMAT_R32G32_FLOAT;
}

void CompGpuEngine::trim_to_budget() {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    const uint64_t freed = evict_lru_to_budget_locked(0ULL, 0ULL);
    if (freed > 0ULL) {
        m_pending_flush.store(true, std::memory_order_release);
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

bool CompGpuEngine::get_aov_meta(uint32_t channel_id, Aul2AovMeta* out_meta) const noexcept {
    if (!out_meta || out_meta->struct_size < sizeof(Aul2AovMeta)) return false;
    if (channel_id != aul2box_bus::kAovChannelFlow) return false;
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    if (!m_has_flow_meta || !m_shared_flow) return false;
    Aul2AovMeta meta = m_flow_meta;
    meta.struct_size = static_cast<uint32_t>(sizeof(Aul2AovMeta));
    meta.gpu_time_ms = m_last_flow_gpu_ms.load(std::memory_order_relaxed);
    *out_meta = meta;
    return true;
}

bool CompGpuEngine::get_last_planar_corners(float out_corners[4][2]) const noexcept {
    if (!out_corners) return false;
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    if (m_planar_records.empty()) return false;

    const bool has_stamp  = (aul2box_bus::current_render.valid != 0u);
    const int32_t cur_sc  = has_stamp ? aul2box_bus::current_render.scene_id  : 0;
    const int64_t cur_obj = has_stamp ? aul2box_bus::current_render.object_id : 0;
    const uint32_t cur_rf = has_stamp ? aul2box_bus::current_render.reference : 0u;

    const PlanarMatrixRecord* best = nullptr;
    for (const auto& kv : m_planar_records) {
        const PlanarMatrixRecord& rec = kv.second;
        if (has_stamp) {
            if (rec.scene_id != cur_sc || rec.reference != cur_rf) continue;
            if (cur_obj != 0 && rec.object_id != cur_obj) continue;
        }
        if (!best || rec.last_tick > best->last_tick) {
            best = &rec;
        }
    }
    if (!best) return false;
    for (int i = 0; i < 4; ++i) {
        out_corners[i][0] = best->corners[i][0];
        out_corners[i][1] = best->corners[i][1];
    }
    return true;
}

void CompGpuEngine::release_instance(uint64_t uid) {
    if (uid == 0ULL) return;
    const auto belongs = [uid](uint64_t key) {
        return (key & (kCreated | kUidMask)) == (kCreated | (uid & kUidMask));
    };
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    for (uint32_t i = 0; i < kReduceRingSlots; ++i) {
        if (belongs(m_reduce_ring[i].owner_key)) {
            m_reduce_ring[i].pending   = false;
            m_reduce_ring[i].owner_key = 0;
            m_reduce_ring[i].frame     = (std::numeric_limits<int>::min)();
        }
    }
    for (auto it = m_reduce_mailbox.begin(); it != m_reduce_mailbox.end();) {
        if (belongs(it->first)) it = m_reduce_mailbox.erase(it);
        else ++it;
    }
    for (auto it = m_planar_records.begin(); it != m_planar_records.end();) {
        if (belongs(it->first)) it = m_planar_records.erase(it);
        else ++it;
    }
    for (auto it = m_instances.begin(); it != m_instances.end();) {
        if (!belongs(it->first)) { ++it; continue; }
        uint64_t b = it->second->total_bytes();
        m_vram_used_bytes = (m_vram_used_bytes >= b) ? (m_vram_used_bytes - b) : 0ULL;
        it = m_instances.erase(it);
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

    for (uint32_t i = 0; i < kReduceRingSlots; ++i) {
        m_reduce_ring[i].pending   = false;
        m_reduce_ring[i].owner_key = 0;
        m_reduce_ring[i].frame     = (std::numeric_limits<int>::min)();
    }
    m_reduce_mailbox.clear();
    m_planar_records.clear();

    freed += m_shared_flow.bytes + m_shared_conf.bytes;
    m_shared_flow.reset();
    m_shared_conf.reset();
    m_has_flow_meta = false;

    uint64_t rem = 0ULL;
    for (const auto& pt : m_pool) rem += pt->gpu.bytes;
    m_vram_used_bytes = rem;

    m_pending_flush.store(true, std::memory_order_release);
    return freed;
}

uint64_t CompGpuEngine::evict_for_pressure(int pressure_level) {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    if (pressure_level <= aul2box_bus::kPressureOk) return 0ULL;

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

    if (pressure_level >= aul2box_bus::kPressureCrit) {
        for (auto& kv : m_instances) {
            freed += kv.second->total_bytes();
        }
        m_instances.clear();
        for (uint32_t i = 0; i < kReduceRingSlots; ++i) {
            m_reduce_ring[i].pending   = false;
            m_reduce_ring[i].owner_key = 0;
            m_reduce_ring[i].frame     = (std::numeric_limits<int>::min)();
        }
        m_reduce_mailbox.clear();
        m_planar_records.clear();
        freed += m_shared_flow.bytes + m_shared_conf.bytes;
        m_shared_flow.reset();
        m_shared_conf.reset();
        m_has_flow_meta = false;
    } else if (m_instances.size() > 1) {
        // Under Warn pressure, evict oldest inactive temporal instances
        uint64_t newest_tick = 0ULL;
        for (const auto& kv : m_instances) {
            newest_tick = (std::max)(newest_tick, kv.second->last_tick);
        }
        for (auto it = m_instances.begin(); it != m_instances.end(); ) {
            if (it->second->last_tick < newest_tick) {
                const uint64_t victim_key = it->first;
                freed += it->second->total_bytes();
                it = m_instances.erase(it);
                clear_async_reduction_owner_locked(victim_key);
                m_planar_records.erase(victim_key);
            } else {
                ++it;
            }
        }
    }

    uint64_t rem = m_shared_flow.bytes + m_shared_conf.bytes;
    for (const auto& pt : m_pool) rem += pt->gpu.bytes;
    for (const auto& kv : m_instances) rem += kv.second->total_bytes();
    m_vram_used_bytes = rem;

    if (freed > 0ULL) {
        m_pending_flush.store(true, std::memory_order_release);
    }
    return freed;
}

void CompGpuEngine::release_device_resources_locked() {
    m_gpu_timer.reset();
    m_pool.clear();
    m_instances.clear();
    m_reduce_mailbox.clear();
    m_planar_records.clear();
    m_shared_flow.reset();
    m_shared_conf.reset();
    m_has_flow_meta   = false;
    m_vram_used_bytes = 0ULL;

    for (uint32_t i = 0; i < kReduceRingSlots; ++i) {
        m_reduce_ring[i].reset();
    }
    m_reduce_write_idx = 0;
    m_reduce_uav.Reset();
    m_reduce_buf.Reset();

    m_planar_uav.Reset();
    m_planar_buf.Reset();
    m_planar_staging.Reset();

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
    m_cs_planar_track_sample.Reset();
    m_cs_rsmb_tile_max.Reset();
    m_cs_rsmb_neighbor_max.Reset();
    m_cs_rsmb_blur.Reset();
    m_cs_flow_retime_mosh.Reset();
    m_cs_planar_warp.Reset();
    m_cs_svgf_temporal.Reset();
    m_cs_svgf_atrous.Reset();
    m_cs_ibk_cleanplate_init.Reset();
    m_cs_ibk_cleanplate_stack.Reset();
    m_cs_ibk_matte.Reset();
    m_cs_ibk_edge_extend.Reset();
    m_cs_ibk_gauss_h.Reset();
    m_cs_ibk_gauss_v.Reset();
    m_cs_ibk_refine_wrap.Reset();
    m_cs_bezier_roto.Reset();
    m_cs_optical_flares.Reset();
    m_cs_zdefocus_coc.Reset();
    m_cs_zdefocus_tile_coc.Reset();
    m_cs_zdefocus_dilate_coc.Reset();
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

    if (m_device.Get() == dev && m_cb_dynamic && m_cs_zdefocus_bokeh && m_reduce_uav && m_planar_uav) {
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

    // 6-DOF Stabilizer / SVGF flow reduction raw buffer + triple-buffered zero-stall async staging ring
    {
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
        for (uint32_t i = 0; i < kReduceRingSlots; ++i) {
            if (FAILED(dev->CreateBuffer(&stg, nullptr, m_reduce_ring[i].staging.GetAddressOf()))) {
                release_device_resources_locked();
                return false;
            }
        }
    }

    // 4-Point Planar Tracker 64-sample correspondence raw buffer + staging
    {
        D3D11_BUFFER_DESC pbd{};
        pbd.ByteWidth = kPlanarBufBytes;
        pbd.Usage     = D3D11_USAGE_DEFAULT;
        pbd.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
        pbd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
        if (FAILED(dev->CreateBuffer(&pbd, nullptr, m_planar_buf.GetAddressOf()))) {
            release_device_resources_locked();
            return false;
        }

        D3D11_UNORDERED_ACCESS_VIEW_DESC uavd{};
        uavd.Format              = DXGI_FORMAT_R32_TYPELESS;
        uavd.ViewDimension       = D3D11_UAV_DIMENSION_BUFFER;
        uavd.Buffer.FirstElement = 0;
        uavd.Buffer.NumElements  = kPlanarBufBytes / 4u;
        uavd.Buffer.Flags        = D3D11_BUFFER_UAV_FLAG_RAW;
        if (FAILED(dev->CreateUnorderedAccessView(m_planar_buf.Get(), &uavd, m_planar_uav.GetAddressOf()))) {
            release_device_resources_locked();
            return false;
        }

        D3D11_BUFFER_DESC stg{};
        stg.ByteWidth      = kPlanarBufBytes;
        stg.Usage          = D3D11_USAGE_STAGING;
        stg.BindFlags      = 0;
        stg.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(dev->CreateBuffer(&stg, nullptr, m_planar_staging.GetAddressOf()))) {
            release_device_resources_locked();
            return false;
        }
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
        make_cs(g_cs_luma_extract_dxbc,         sizeof(g_cs_luma_extract_dxbc),         m_cs_luma_extract) &&
        make_cs(g_cs_pyramid_down_dxbc,         sizeof(g_cs_pyramid_down_dxbc),         m_cs_pyramid_down) &&
        make_cs(g_cs_flow_lk_refine_dxbc,       sizeof(g_cs_flow_lk_refine_dxbc),       m_cs_flow_lk_refine) &&
        make_cs(g_cs_flow_smooth_dxbc,          sizeof(g_cs_flow_smooth_dxbc),          m_cs_flow_smooth) &&
        make_cs(g_cs_flow_reduce_dxbc,          sizeof(g_cs_flow_reduce_dxbc),          m_cs_flow_reduce) &&
        make_cs(g_cs_planar_track_sample_dxbc,  sizeof(g_cs_planar_track_sample_dxbc),  m_cs_planar_track_sample) &&
        make_cs(g_cs_rsmb_tile_max_dxbc,        sizeof(g_cs_rsmb_tile_max_dxbc),        m_cs_rsmb_tile_max) &&
        make_cs(g_cs_rsmb_neighbor_max_dxbc,    sizeof(g_cs_rsmb_neighbor_max_dxbc),    m_cs_rsmb_neighbor_max) &&
        make_cs(g_cs_rsmb_blur_dxbc,            sizeof(g_cs_rsmb_blur_dxbc),            m_cs_rsmb_blur) &&
        make_cs(g_cs_flow_retime_mosh_dxbc,     sizeof(g_cs_flow_retime_mosh_dxbc),     m_cs_flow_retime_mosh) &&
        make_cs(g_cs_planar_warp_dxbc,          sizeof(g_cs_planar_warp_dxbc),          m_cs_planar_warp) &&
        make_cs(g_cs_svgf_temporal_dxbc,        sizeof(g_cs_svgf_temporal_dxbc),        m_cs_svgf_temporal) &&
        make_cs(g_cs_svgf_atrous_dxbc,          sizeof(g_cs_svgf_atrous_dxbc),          m_cs_svgf_atrous) &&
        make_cs(g_cs_ibk_cleanplate_init_dxbc,  sizeof(g_cs_ibk_cleanplate_init_dxbc),  m_cs_ibk_cleanplate_init) &&
        make_cs(g_cs_ibk_cleanplate_stack_dxbc, sizeof(g_cs_ibk_cleanplate_stack_dxbc), m_cs_ibk_cleanplate_stack) &&
        make_cs(g_cs_ibk_matte_dxbc,            sizeof(g_cs_ibk_matte_dxbc),            m_cs_ibk_matte) &&
        make_cs(g_cs_ibk_edge_extend_dxbc,      sizeof(g_cs_ibk_edge_extend_dxbc),      m_cs_ibk_edge_extend) &&
        make_cs(g_cs_ibk_gauss_h_dxbc,          sizeof(g_cs_ibk_gauss_h_dxbc),          m_cs_ibk_gauss_h) &&
        make_cs(g_cs_ibk_gauss_v_dxbc,          sizeof(g_cs_ibk_gauss_v_dxbc),          m_cs_ibk_gauss_v) &&
        make_cs(g_cs_ibk_refine_wrap_dxbc,      sizeof(g_cs_ibk_refine_wrap_dxbc),      m_cs_ibk_refine_wrap) &&
        make_cs(g_cs_bezier_roto_dxbc,          sizeof(g_cs_bezier_roto_dxbc),          m_cs_bezier_roto) &&
        make_cs(g_cs_optical_flares_dxbc,       sizeof(g_cs_optical_flares_dxbc),       m_cs_optical_flares) &&
        make_cs(g_cs_zdefocus_coc_dxbc,         sizeof(g_cs_zdefocus_coc_dxbc),         m_cs_zdefocus_coc) &&
        make_cs(g_cs_zdefocus_tile_coc_dxbc,    sizeof(g_cs_zdefocus_tile_coc_dxbc),    m_cs_zdefocus_tile_coc) &&
        make_cs(g_cs_zdefocus_dilate_coc_dxbc,  sizeof(g_cs_zdefocus_dilate_coc_dxbc),  m_cs_zdefocus_dilate_coc) &&
        make_cs(g_cs_zdefocus_bokeh_dxbc,       sizeof(g_cs_zdefocus_bokeh_dxbc),       m_cs_zdefocus_bokeh) &&
        make_cs(g_cs_smartvector_init_dxbc,     sizeof(g_cs_smartvector_init_dxbc),     m_cs_smartvector_init) &&
        make_cs(g_cs_smartvector_advect_dxbc,   sizeof(g_cs_smartvector_advect_dxbc),   m_cs_smartvector_advect) &&
        make_cs(g_cs_smartvector_resolve_dxbc,  sizeof(g_cs_smartvector_resolve_dxbc),  m_cs_smartvector_resolve) &&
        make_cs(g_cs_lap_prep_inputs_dxbc,      sizeof(g_cs_lap_prep_inputs_dxbc),      m_cs_lap_prep_inputs) &&
        make_cs(g_cs_lap_reduce_h_dxbc,         sizeof(g_cs_lap_reduce_h_dxbc),         m_cs_lap_reduce_h) &&
        make_cs(g_cs_lap_reduce_v_dxbc,         sizeof(g_cs_lap_reduce_v_dxbc),         m_cs_lap_reduce_v) &&
        make_cs(g_cs_lap_blend_band_dxbc,       sizeof(g_cs_lap_blend_band_dxbc),       m_cs_lap_blend_band) &&
        make_cs(g_cs_lap_reconstruct_dxbc,      sizeof(g_cs_lap_reconstruct_dxbc),      m_cs_lap_reconstruct);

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
    const uint64_t budget = flow_cache_budget_bytes();

    while (m_vram_used_bytes + incoming_bytes > budget) {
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
                clear_async_reduction_owner_locked(inst_victim);
                m_planar_records.erase(inst_victim);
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

bool CompGpuEngine::dispatch_cs_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ComputeShader* cs,
    const void* cb_data, size_t cb_size,
    ID3D11ShaderResourceView* const* srvs, UINT num_srvs,
    ID3D11UnorderedAccessView* const* uavs, UINT num_uavs,
    uint32_t dispatch_w, uint32_t dispatch_h,
    bool bind_sampler,
    uint32_t group_x, uint32_t group_y) {
    if (!ctx || !cs || dispatch_w == 0u || dispatch_h == 0u) return false;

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
    ctx->Dispatch(div_ceil_u32(dispatch_w, (std::max)(group_x, 1u)),
                  div_ceil_u32(dispatch_h, (std::max)(group_y, 1u)), 1u);
    ++m_frame_draws;
    guard.unbind_compute_io();
    return true;
}

CompGpuEngine::TemporalInstance* CompGpuEngine::prepare_temporal_frame_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11Texture2D* src_tex, ID3D11ShaderResourceView* src_srv,
    uint64_t instance_key, uint32_t w, uint32_t h, int frame,
    bool& out_has_prev, bool& out_same_frame, bool keep_older, int max_gap, bool pyramid) {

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
        clear_async_reduction_owner_locked(instance_key);
        m_planar_records.erase(instance_key);
        inst.width  = w;
        inst.height = h;
    }

    FrameSlot& cur_slot  = inst.slots[inst.curr_idx];
    FrameSlot& prev_slot = inst.slots[1 - inst.curr_idx];

    auto follows = [frame,max_gap](const FrameSlot& slot) {
        const int64_t delta=int64_t(frame)-slot.frame;
        return slot.valid && delta>0 && delta<=max_gap;
    };
    if (cur_slot.valid && cur_slot.frame == frame) {
        out_same_frame = true;
        out_has_prev   = follows(prev_slot);
    } else if (keep_older && prev_slot.valid && prev_slot.frame == frame &&
               inst.older.valid && int64_t(inst.older.frame) + 1 == frame) {
        // The current input is refreshed below. Never feed a future frame to flow.
        std::swap(prev_slot, inst.older);
        inst.older.valid = false;
        out_has_prev = true;
    } else if (follows(cur_slot)) {
        if (keep_older && prev_slot.valid) std::swap(prev_slot, inst.older);
        inst.curr_idx = 1 - inst.curr_idx;
        out_has_prev  = true;
    } else {
        inst.older.valid          = false;
        inst.slots[0].valid       = false;
        inst.slots[1].valid       = false;
        inst.mosh_valid           = false;
        inst.svgf_valid           = false;
        inst.svgf_prev_valid      = false;
        inst.svgf_frame           = (std::numeric_limits<int>::min)();
        inst.svgf_ema_luma        = -1.0;
        inst.svgf_last_ratio      = 1.0;
        inst.sv_valid             = false;
        inst.sv_prev_valid        = false;
        inst.sv_frame             = (std::numeric_limits<int>::min)();
        inst.planar_init          = false;
        inst.planar_has_input_quad = false;
        inst.planar_ref_frame     = (std::numeric_limits<int>::min)();
        inst.planar_last_quad_rev = 0ULL;
        mat3_identity(inst.planar_H);
        inst.stab.reset();
        inst.motion_grid = {};
        inst.curr_idx             = 0;
        out_has_prev              = false;
        clear_async_reduction_owner_locked(instance_key);
        m_planar_records.erase(instance_key);
    }

    FrameSlot& dst_slot = inst.slots[inst.curr_idx];

    if (pyramid && !inst.slots[1 - inst.curr_idx].has_pyramid) out_has_prev = false;
    bool slot_complete = static_cast<bool>(dst_slot.color);
    for (uint32_t lvl = 0; pyramid && lvl < kPyrLevels && slot_complete; ++lvl) {
        slot_complete = static_cast<bool>(dst_slot.pyr[lvl]);
    }

    if (!slot_complete) {
        uint64_t old_b = dst_slot.total_bytes();
        m_vram_used_bytes = (m_vram_used_bytes >= old_b) ? (m_vram_used_bytes - old_b) : 0ULL;
        dst_slot.reset();

        uint64_t est_bytes = static_cast<uint64_t>(w) * h * (bytes_per_pixel(src_desc.Format) + (pyramid ? 3ULL : 0ULL));
        evict_lru_to_budget_locked(est_bytes, instance_key);

        if (!create_gpu_tex_locked(w, h, src_desc.Format, dst_slot.color)) {
            dst_slot.reset();
            return nullptr;
        }
        m_vram_used_bytes += dst_slot.color.bytes;

        uint32_t pw = w;
        uint32_t ph = h;
        for (uint32_t lvl = 0; pyramid && lvl < kPyrLevels; ++lvl) {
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

    ctx->CopySubresourceRegion(dst_slot.color.tex.Get(), 0, 0, 0, 0, src_tex, 0, nullptr);
    dst_slot.frame = frame;
    dst_slot.valid = true;
    dst_slot.has_pyramid = false;

    if (pyramid) {
        CBPyramid cb0{ w, h, w, h };
        ID3D11ShaderResourceView*  srvs0[1] = { src_srv };
        ID3D11UnorderedAccessView* uavs0[1] = { dst_slot.pyr[0].uav.Get() };
        if (!dispatch_cs_locked(ctx, guard, m_cs_luma_extract.Get(), &cb0, sizeof(cb0),
                                srvs0, 1, uavs0, 1, w, h, false)) return nullptr;

        for (uint32_t lvl = 1; lvl < kPyrLevels; ++lvl) {
            const GpuTex& src_l = dst_slot.pyr[lvl - 1];
            const GpuTex& dst_l = dst_slot.pyr[lvl];
            CBPyramid cbd{ dst_l.width, dst_l.height, src_l.width, src_l.height };
            ID3D11ShaderResourceView*  srvs[1] = { src_l.srv.Get() };
            ID3D11UnorderedAccessView* uavs[1] = { dst_l.uav.Get() };
            if (!dispatch_cs_locked(ctx, guard, m_cs_pyramid_down.Get(), &cbd, sizeof(cbd),
                                    srvs, 1, uavs, 1, dst_l.width, dst_l.height, true)) return nullptr;
        }
        dst_slot.has_pyramid = true;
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

    const int qual = std::clamp(g_compkit_flow_quality.load(std::memory_order_relaxed), 0, 2);
    const DXGI_FORMAT flow_fmt = flow_texture_format();

    static constexpr uint32_t kLevelItersByQual[3][kPyrLevels] = {
        { 1u, 2u, 3u, 3u }, // 0 = Fast Preview
        { 2u, 3u, 4u, 5u }, // 1 = Balanced (default)
        { 4u, 5u, 6u, 7u }, // 2 = Cinema High
    };
    static constexpr uint32_t kLevelRadByQual[3][kPyrLevels] = {
        { 1u, 1u, 2u, 2u },
        { 1u, 2u, 2u, 2u },
        { 2u, 2u, 2u, 2u },
    };
    static constexpr int kStartLevelByQual[3] = {
        static_cast<int>(kPyrLevels) - 2, // 3 pyramid levels for Fast
        static_cast<int>(kPyrLevels) - 1, // 4 pyramid levels for Balanced
        static_cast<int>(kPyrLevels) - 1, // 4 pyramid levels for Cinema High
    };
    static constexpr float kLevelMaxD[kPyrLevels] = { 64.0f, 32.0f, 16.0f, 8.0f };

    for (int lvl = kStartLevelByQual[qual]; lvl >= 0; --lvl) {
        const uint32_t lw = src_slot.pyr[lvl].width;
        const uint32_t lh = src_slot.pyr[lvl].height;

        ScopedTex raw_flow = acquire_tex_locked(lw, lh, flow_fmt, protect_key);
        ScopedTex raw_conf = acquire_tex_locked(lw, lh, DXGI_FORMAT_R16_FLOAT, protect_key);
        if (!raw_flow || !raw_conf) return false;

        CBFlow cbf{};
        cbf.width        = lw;
        cbf.height       = lh;
        cbf.has_coarse   = coarse_flow ? 1u : 0u;
        cbf.iters        = kLevelItersByQual[qual][lvl];
        cbf.scale_x      = coarse_flow ? (static_cast<float>(lw) / static_cast<float>((std::max)(coarse_w, 1u))) : 2.0f;
        cbf.scale_y      = coarse_flow ? (static_cast<float>(lh) / static_cast<float>((std::max)(coarse_h, 1u))) : 2.0f;
        cbf.max_disp     = (std::max)(kLevelMaxD[lvl], 0.35f * static_cast<float>((std::max)(lw, lh)));
        cbf.patch_rad    = kLevelRadByQual[qual][lvl];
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
        if (!dispatch_cs_locked(ctx, guard, m_cs_flow_lk_refine.Get(), &cbf, sizeof(cbf),
                                srvs_lk, 3, uavs_lk, 2, lw, lh, true)) return false;

        const bool is_finest = (lvl == 0);
        ScopedTex smooth_flow;
        ScopedTex smooth_conf;
        ID3D11UnorderedAccessView* out_flow_uav = final_flow_uav;
        ID3D11UnorderedAccessView* out_conf_uav = final_conf_uav;

        if (!is_finest) {
            smooth_flow = acquire_tex_locked(lw, lh, flow_fmt, protect_key);
            smooth_conf = acquire_tex_locked(lw, lh, DXGI_FORMAT_R16_FLOAT, protect_key);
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
        if (!dispatch_cs_locked(ctx, guard, m_cs_flow_smooth.Get(), &cbf, sizeof(cbf),
                                srvs_sm, 4, uavs_sm, 2, lw, lh, false)) return false;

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
    TemporalInstance& inst, bool has_prev, uint32_t w, uint32_t h, int frame) {

    const double t0 = qpc_now_ms();
    const DXGI_FORMAT flow_fmt = flow_texture_format();

    if (!m_shared_flow || m_shared_flow.width != w || m_shared_flow.height != h || m_shared_flow.format != flow_fmt) {
        const bool had_old = static_cast<bool>(m_shared_flow);
        uint64_t old_b = m_shared_flow.bytes + m_shared_conf.bytes;
        m_vram_used_bytes = (m_vram_used_bytes >= old_b) ? (m_vram_used_bytes - old_b) : 0ULL;
        m_shared_flow.reset();
        m_shared_conf.reset();
        m_has_flow_meta = false;

        const uint64_t need = static_cast<uint64_t>(w) * h * (bytes_per_pixel(flow_fmt) + 2ULL);
        evict_lru_to_budget_locked(need, inst.key);

        if (!create_gpu_tex_locked(w, h, flow_fmt, m_shared_flow) ||
            !create_gpu_tex_locked(w, h, DXGI_FORMAT_R16_FLOAT, m_shared_conf)) {
            m_shared_flow.reset();
            m_shared_conf.reset();
            return false;
        }
        m_vram_used_bytes += m_shared_flow.bytes + m_shared_conf.bytes;
        if (had_old) {
            m_pending_flush.store(true, std::memory_order_release);
        }
    }

    if (!has_prev) {
        const float zero4[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        const float one4[4]  = { 1.0f, 1.0f, 1.0f, 1.0f };
        ctx->ClearUnorderedAccessViewFloat(m_shared_flow.uav.Get(), zero4);
        ctx->ClearUnorderedAccessViewFloat(m_shared_conf.uav.Get(), one4);
    } else {
        const FrameSlot& curr = inst.slots[inst.curr_idx];
        const FrameSlot& prev = inst.slots[1 - inst.curr_idx];
        if (!compute_flow_pair_locked(ctx, guard, curr, prev, m_shared_flow.uav.Get(), m_shared_conf.uav.Get(), inst.key, w, h)) {
            return false;
        }
    }

    const double dt_ms = (std::max)(qpc_now_ms() - t0, 0.0);
    m_last_flow_cpu_ms.store(dt_ms, std::memory_order_relaxed);
    m_flow_computed_this_frame = true;
    m_flow_meta.struct_size = static_cast<uint32_t>(sizeof(Aul2AovMeta));
    m_flow_meta.frame_id    = static_cast<uint64_t>((std::max)(frame, 0));
    m_flow_meta.width       = w;
    m_flow_meta.height      = h;
    m_flow_meta.flags       = aul2box_bus::kAovFlagValid | aul2box_bus::kAovFlagHasMotion;
    m_flow_meta.gpu_time_ms = m_last_flow_gpu_ms.load(std::memory_order_relaxed);
    m_has_flow_meta         = true;
    return true;
}

void CompGpuEngine::clear_async_reduction_owner_locked(uint64_t owner_key) noexcept {
    if (owner_key == 0ULL) return;
    for (uint32_t i = 0; i < kReduceRingSlots; ++i) {
        if (m_reduce_ring[i].owner_key == owner_key) {
            m_reduce_ring[i].pending   = false;
            m_reduce_ring[i].owner_key = 0;
            m_reduce_ring[i].frame     = (std::numeric_limits<int>::min)();
        }
    }
    m_reduce_mailbox.erase(owner_key);
}

void CompGpuEngine::drain_async_reduction_ring_locked(ID3D11DeviceContext* ctx) {
    if (!ctx) return;

    // Drain oldest completed slots first using D3D11_MAP_FLAG_DO_NOT_WAIT (ZERO GPU pipeline stall!)
    // Completed slots for ANY owner are delivered to that owner's mailbox so alternating instances
    // never discard each other's readbacks or clog the shared ring.
    for (uint32_t step = 0; step < kReduceRingSlots; ++step) {
        const uint32_t idx = (m_reduce_write_idx + step) % kReduceRingSlots;
        AsyncReduceSlot& slot = m_reduce_ring[idx];
        if (!slot.pending || !slot.staging) continue;

        D3D11_MAPPED_SUBRESOURCE mapped{};
        const HRESULT hr = ctx->Map(slot.staging.Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped);
        if (SUCCEEDED(hr)) {
            ++m_frame_readbacks;
            if (slot.owner_key != 0ULL && m_instances.find(slot.owner_key) != m_instances.end()) {
                AsyncReduceResult res{};
                res.frame     = slot.frame;
                res.width     = slot.width;
                res.height    = slot.height;
                res.stride    = slot.stride;
                res.rhs_scale = slot.rhs_scale;
                res.tick      = ++m_tick;
                std::memcpy(res.raw, mapped.pData, sizeof(int32_t) * 14);

                auto it = m_reduce_mailbox.find(slot.owner_key);
                if (it == m_reduce_mailbox.end() || res.frame >= it->second.frame) {
                    m_reduce_mailbox[slot.owner_key] = res;
                }
            }
            ctx->Unmap(slot.staging.Get(), 0);
            slot.pending   = false;
            slot.owner_key = 0;
            slot.frame     = (std::numeric_limits<int>::min)();
        }
        // DXGI_ERROR_WAS_STILL_DRAWING: skip cleanly without stalling!
    }

    while (m_reduce_mailbox.size() > 256u) {
        auto oldest = m_reduce_mailbox.begin();
        for (auto it = m_reduce_mailbox.begin(); it != m_reduce_mailbox.end(); ++it) {
            if (it->second.tick < oldest->second.tick) oldest = it;
        }
        m_reduce_mailbox.erase(oldest);
    }
}

bool CompGpuEngine::poll_async_reduction_locked(
    ID3D11DeviceContext* ctx, uint64_t owner_key,
    uint32_t expected_w, uint32_t expected_h, int cur_frame,
    int32_t out_raw[14], uint32_t& out_w, uint32_t& out_h, uint32_t& out_stride, float& out_rhs_scale) {

    std::memset(out_raw, 0, sizeof(int32_t) * 14);
    out_rhs_scale = 16.0f;
    if (!ctx || owner_key == 0ULL) return false;

    drain_async_reduction_ring_locked(ctx);

    auto it = m_reduce_mailbox.find(owner_key);
    if (it == m_reduce_mailbox.end()) return false;

    const AsyncReduceResult res = it->second;
    m_reduce_mailbox.erase(it);

    // Reject stale results after resolution change or timeline jump
    if (res.width != expected_w || res.height != expected_h) return false;
    const int64_t age = static_cast<int64_t>(cur_frame) - static_cast<int64_t>(res.frame);
    if (age < 0 || age > static_cast<int64_t>(kReduceRingSlots + 2u)) return false;

    std::memcpy(out_raw, res.raw, sizeof(int32_t) * 14);
    out_w         = res.width;
    out_h         = res.height;
    out_stride    = res.stride;
    out_rhs_scale = res.rhs_scale;
    return true;
}

void CompGpuEngine::submit_async_reduction_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ShaderResourceView* luma_srv,
    ID3D11ShaderResourceView* flow_srv,
    ID3D11ShaderResourceView* conf_srv,
    uint64_t owner_key, uint32_t w, uint32_t h, int frame,
    bool use_irls, const Affine6DofDelta& pred) {

    if (!ctx || !m_reduce_uav || !m_reduce_buf) return;

    // Reclaim any completed slots into per-owner mailboxes before selecting a free slot
    drain_async_reduction_ring_locked(ctx);

    // Pick a free staging slot without ever stalling or overwriting an in-flight GPU copy
    int free_idx = -1;
    for (uint32_t step = 0; step < kReduceRingSlots; ++step) {
        const uint32_t idx = (m_reduce_write_idx + step) % kReduceRingSlots;
        if (!m_reduce_ring[idx].pending && m_reduce_ring[idx].staging) {
            free_idx = static_cast<int>(idx);
            break;
        }
    }
    if (free_idx < 0) return;

    const UINT zeros[4] = { 0u, 0u, 0u, 0u };
    ctx->ClearUnorderedAccessViewUint(m_reduce_uav.Get(), zeros);

    const uint32_t stride   = compute_flow_reduce_stride(w, h);
    const float    max_disp = std::clamp(0.35f * static_cast<float>((std::max)(w, h)), 64.0f, 512.0f);
    const float    rhs_s    = static_cast<float>(compute_flow_reduce_rhs_scale(w, h, stride, max_disp));
    CBFlow cb{};
    cb.width      = w;
    cb.height     = h;
    cb.max_disp   = max_disp;
    cb.patch_rad  = stride;
    cb.pred_tx    = static_cast<float>(pred.tx);
    cb.pred_ty    = static_cast<float>(pred.ty);
    cb.pred_a0    = static_cast<float>(pred.a0);
    cb.pred_a1    = static_cast<float>(pred.a1);
    cb.pred_b0    = static_cast<float>(pred.b0);
    cb.pred_b1    = static_cast<float>(pred.b1);
    cb.use_irls   = use_irls ? 1u : 0u;
    cb.irls_sigma = 2.5f;
    cb.pad0       = rhs_s;

    ID3D11ShaderResourceView*  srvs[4] = { luma_srv, nullptr, flow_srv, conf_srv };
    ID3D11UnorderedAccessView* uavs[3] = { nullptr, nullptr, m_reduce_uav.Get() };

    const uint32_t sub_w = div_ceil_u32(w, stride);
    const uint32_t sub_h = div_ceil_u32(h, stride);
    dispatch_cs_locked(ctx, guard, m_cs_flow_reduce.Get(), &cb, sizeof(cb),
                       srvs, 4, uavs, 3, sub_w, sub_h, false);

    AsyncReduceSlot& slot = m_reduce_ring[static_cast<uint32_t>(free_idx)];
    ctx->CopyResource(slot.staging.Get(), m_reduce_buf.Get());
    slot.owner_key = owner_key;
    slot.frame     = frame;
    slot.width     = w;
    slot.height    = h;
    slot.stride    = stride;
    slot.rhs_scale = rhs_s;
    slot.pending   = true;
    m_reduce_write_idx = (static_cast<uint32_t>(free_idx) + 1u) % kReduceRingSlots;
}

bool CompGpuEngine::run_rsmb_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11Texture2D* src_tex, ID3D11ShaderResourceView* src_srv,
    ID3D11UnorderedAccessView* dst_uav,
    uint64_t inst_key, uint32_t w, uint32_t h, int frame, const RsmbParams& p) {

    bool has_prev = false, same_frame = false;
    TemporalInstance* inst = prepare_temporal_frame_locked(ctx, guard, src_tex, src_srv, inst_key, w, h, frame, has_prev, same_frame);
    if (!inst) return false;

    if (!compute_optical_flow_locked(ctx, guard, *inst, has_prev, w, h, frame)) return false;

    const uint32_t tile_w = div_ceil_u32(w, 16u);
    const uint32_t tile_h = div_ceil_u32(h, 16u);
    const DXGI_FORMAT flow_fmt = flow_texture_format();
    ScopedTex tile_a = acquire_tex_locked(tile_w, tile_h, flow_fmt, inst_key);
    ScopedTex tile_b = acquire_tex_locked(tile_w, tile_h, flow_fmt, inst_key);
    if (!tile_a || !tile_b) return false;

    CBRsmb cb{};
    cb.width         = w;
    cb.height        = h;
    cb.shutter_scale = (clamp_f(p.shutter_angle, 0.0f, 720.0f) / 360.0f) * clamp_f(p.sensitivity, 0.0f, 4.0f);
    cb.samples       = static_cast<uint32_t>(clamp_i(p.samples, 2, 24));
    cb.max_blur_px   = clamp_f(p.max_blur_px, 1.0f, 192.0f);
    cb.center_weight = clamp_f(p.center_weight, 0.1f, 4.0f);
    cb.viz_mode      = static_cast<uint32_t>(clamp_i(p.viz_mode, 0, 2));
    cb.frame         = static_cast<uint32_t>(frame);
    cb.tile_w        = tile_w;
    cb.tile_h        = tile_h;
    cb.dilate_stride = 1u;

    // Pass 1: McGuire 2012 16x16 TileMax velocity reduction
    {
        ID3D11ShaderResourceView*  srvs[2] = { nullptr, m_shared_flow.srv.Get() };
        ID3D11UnorderedAccessView* uavs[2] = { nullptr, tile_a->gpu.uav.Get() };
        dispatch_cs_locked(ctx, guard, m_cs_rsmb_tile_max.Get(), &cb, sizeof(cb), srvs, 2, uavs, 2, w, h, false);
    }

    // Pass 2: Multi-scale gapless NeighborMax tile dilation (stride 1 -> +/-16px, stride 2 -> +/-48px, stride 4 -> +/-112px)
    PoolTexture* cur_tile = tile_a.get();
    PoolTexture* nxt_tile = tile_b.get();
    const uint32_t strides[3] = { 1u, 2u, 4u };
    const int n_dilate = (cb.max_blur_px > 96.0f) ? 3 : ((cb.max_blur_px > 32.0f) ? 2 : 1);
    for (int d = 0; d < n_dilate; ++d) {
        cb.dilate_stride = strides[d];
        ID3D11ShaderResourceView*  srvs[4] = { nullptr, nullptr, nullptr, cur_tile->gpu.srv.Get() };
        ID3D11UnorderedAccessView* uavs[2] = { nullptr, nxt_tile->gpu.uav.Get() };
        dispatch_cs_locked(ctx, guard, m_cs_rsmb_neighbor_max.Get(), &cb, sizeof(cb), srvs, 4, uavs, 2, tile_w, tile_h, false);
        std::swap(cur_tile, nxt_tile);
    }

    // Pass 3: McGuire 2012 soft foreground/background depth-ordered reconstruction blur
    {
        ID3D11ShaderResourceView*  srvs[4] = { src_srv, m_shared_flow.srv.Get(), m_shared_conf.srv.Get(), cur_tile->gpu.srv.Get() };
        ID3D11UnorderedAccessView* uavs[1] = { dst_uav };
        dispatch_cs_locked(ctx, guard, m_cs_rsmb_blur.Get(), &cb, sizeof(cb), srvs, 4, uavs, 1, w, h, true);
    }
    return true;
}

bool CompGpuEngine::run_retime_mosh_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11Texture2D* src_tex, ID3D11ShaderResourceView* src_srv,
    ID3D11UnorderedAccessView* dst_uav,
    uint64_t inst_key, uint32_t w, uint32_t h, int frame, double fps, const RetimeMoshParams& p, bool& preserve_input) {

    bool has_prev = false, same_frame = false;
    if (p.mode != 0 && p.frame_plus_one > 0) frame = p.frame_plus_one - 1;
    const int profile = p.mode == 1 ? clamp_i(p.motion_profile,0,79) : 0;
    const int codec_tear = p.mode == 1 ? clamp_i(p.codec_tear, 0, 2) : 0;
    const float motion_mix = p.mode == 1 ? clamp_f(p.motion_mix, 0.0f, 1.0f) : 0.0f;
    const bool need_pframe = (p.mode == 2) || (p.mode == 1 && codec_tear == 2);
    const bool flow = (p.mode == 1 && (profile == 0 || profile == 5 ||
        (profile >= 7 && profile <= 9) || (profile >= 16 && profile <= 76) ||
        motion_mix > 0.001f)) || need_pframe;
    // Swap derives only the motion pyramid from the donor. Colour and feedback
    // always belong to the receiving object, even for mismatched dimensions.
    ScopedTex donor;
    if (profile == 75) {
        if (!p.donor || p.donor == src_tex) {
            preserve_input = true;
            auto it = m_instances.find(inst_key);
            if (it != m_instances.end()) it->second->mosh_valid = false;
            return true;
        }
        D3D11_TEXTURE2D_DESC desc{};
        p.donor->GetDesc(&desc);
        if (!is_supported_color_format(desc.Format) || desc.ArraySize != 1 ||
            desc.SampleDesc.Count != 1 || desc.Width > kMaxTextureDim || desc.Height > kMaxTextureDim ||
            uint64_t(desc.Width) * desc.Height > kMaxTexturePixels) return false;
        // Snapshot first: the host framebuffer may still be bound as an RTV.
        auto copy = acquire_tex_locked(desc.Width, desc.Height, desc.Format, inst_key);
        if (!copy) return false;
        ctx->CopySubresourceRegion(copy->gpu.tex.Get(), 0, 0, 0, 0, p.donor, 0, nullptr);
        if (desc.Width == w && desc.Height == h) {
            donor = std::move(copy);
        } else {
            donor = acquire_tex_locked(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, inst_key);
            if (!donor) return false;
            CBFlowRetimeMosh resize{};
            resize.width = w; resize.height = h; resize.mode = 5;
            ID3D11ShaderResourceView* inputs[] = {copy->gpu.srv.Get()};
            ID3D11UnorderedAccessView* outputs[] = {donor->gpu.uav.Get()};
            if (!dispatch_cs_locked(ctx, guard, m_cs_flow_retime_mosh.Get(), &resize,
                    sizeof(resize), inputs, 1, outputs, 1, w, h, true)) return false;
        }
    }
    TemporalInstance* inst = prepare_temporal_frame_locked(ctx, guard,
        donor ? donor->gpu.tex.Get() : src_tex, donor ? donor->gpu.srv.Get() : src_srv,
        inst_key, w, h, frame, has_prev, same_frame, p.mode == 0, 1, p.mode == 0 || flow);
    if (!inst) return false;

    const int mode = clamp_i(p.mode, 0, 2);
    if (mode == 0 && !compute_optical_flow_locked(ctx, guard, *inst, has_prev, w, h, frame)) return false;
    const int source = profile == 75 ? p.donor_layer : -1;
    if (inst->mosh_mode != mode || inst->mosh_source != source) {
        inst->mosh_source = source;
        inst->mosh_valid = false;
        inst->mosh_mode = mode;
    }

    if (mode == 0) {
        const FrameSlot& curr_slot = inst->slots[inst->curr_idx];
        const FrameSlot& prev_slot = inst->slots[1 - inst->curr_idx];

        // True Bidirectional Optical Flow: also compute flow_0to1 (prev -> curr) for occlusion-aware synthesis!
        ScopedTex flow_0to1, conf_0to1;
        bool has_bidir = false;
        if (has_prev && prev_slot.color) {
            flow_0to1 = acquire_tex_locked(w, h, flow_texture_format(), inst->key);
            conf_0to1 = acquire_tex_locked(w, h, DXGI_FORMAT_R16_FLOAT, inst->key);
            if (flow_0to1 && conf_0to1 &&
                compute_flow_pair_locked(ctx, guard, prev_slot, curr_slot,
                                         flow_0to1->gpu.uav.Get(), conf_0to1->gpu.uav.Get(), inst->key, w, h)) {
                has_bidir = true;
            }
        }

        CBFlowRetimeMosh cb{};
        cb.width     = w;
        cb.height    = h;
        cb.mode      = 0u;
        cb.blend_t   = clamp_f(p.blend_t, 0.0f, 1.0f);
        cb.has_prev  = (has_prev && prev_slot.color) ? 1u : 0u;
        cb.has_bidir = has_bidir ? 1u : 0u;

        ID3D11ShaderResourceView* srvs[6] = {
            src_srv,
            (has_prev && prev_slot.color) ? prev_slot.color.srv.Get() : src_srv,
            m_shared_flow.srv.Get(),
            m_shared_conf.srv.Get(),
            has_bidir ? flow_0to1->gpu.srv.Get() : m_shared_flow.srv.Get(),
            has_bidir ? conf_0to1->gpu.srv.Get() : m_shared_conf.srv.Get()
        };
        ID3D11UnorderedAccessView* uavs[1] = { dst_uav };
        return dispatch_cs_locked(ctx, guard, m_cs_flow_retime_mosh.Get(), &cb, sizeof(cb), srvs, 6, uavs, 1, w, h, true);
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

    if (!inst->mosh_prior || inst->mosh_prior.width != w || inst->mosh_prior.height != h) {
        m_vram_used_bytes -= (std::min)(m_vram_used_bytes, inst->mosh_prior.bytes);
        inst->mosh_prior.reset();
        evict_lru_to_budget_locked(static_cast<uint64_t>(w) * h * 8ULL, inst->key);
        if (!create_gpu_tex_locked(w,h,DXGI_FORMAT_R16G16B16A16_FLOAT,inst->mosh_prior)) return false;
        m_vram_used_bytes += inst->mosh_prior.bytes;
        inst->mosh_valid = false;
    }
    // A redraw always starts from the previous frame, never from its own last output.
    const FrameSlot& previous = inst->slots[1 - inst->curr_idx];
    const bool redraw = same_frame && inst->mosh_valid && inst->mosh_frame == frame;
    const bool valid = has_prev && inst->mosh_valid &&
        (redraw ? inst->mosh_prior_valid : inst->mosh_frame == previous.frame);
    GpuTex& history = redraw ? inst->mosh_prior : inst->mosh_accum;
    GpuTex& next = redraw ? inst->mosh_accum : inst->mosh_prior;

    CBFlowRetimeMosh cb{};
    cb.width         = w;
    cb.height        = h;
    cb.mode          = static_cast<uint32_t>(mode);
    const float progress = p.duration > 1 ? clamp_f(float(frame) / (p.duration - 1), 0.f, 1.f) : 0.f;
    const float ramp = mode == 1 ? clamp_f(p.ramp, -1.f, 1.f) : 0.f;
    cb.advect_scale  = clamp_f(p.advect_scale, 0.0f, 6.0f) * (1.f + ramp * progress);
    cb.mix = mode == 1 ? clamp_f(p.mix, 0.f, 1.f) : 1.f;
    cb.amplitude = clamp_f(p.amplitude, -512.f, 512.f);
    const double secs = frame / std::clamp(fps, 1., 1000.);
    cb.phase = static_cast<float>(std::fmod(secs * clamp_f(p.speed,-30.f,30.f) +
        clamp_f(p.phase,-360.f,360.f) / 360., 1.));
    cb.cycles = clamp_f(p.cycles, .01f, 64.f);
    cb.zoom = clamp_f(p.zoom,-80.f,200.f) * .01f;
    cb.seed = static_cast<float>(clamp_i(p.seed,0,999999));
    cb.hold = static_cast<uint32_t>(clamp_i(p.hold,1,120));
    cb.refresh_rate  = clamp_f(p.refresh_rate, 0.0f, 1.0f);
    cb.block_size    = clamp_f(p.block_size, 1.0f, 64.0f);
    if (mode == 1) cb.block_size = static_cast<float>(clamp_i(p.tile,4,512));
    cb.motion_thresh = clamp_f(p.motion_thresh, 0.0f, 16.0f);
    cb.pad1          = static_cast<float>(frame & 0xffffff);
    cb.has_prev      = valid && !p.reset_mosh && cb.refresh_rate < 1.0f && p.advect_scale > 0 ? 1u : 0u;
    cb.profile       = profile;
    cb.codec_tear      = static_cast<uint32_t>(codec_tear);
    cb.scatter_density = clamp_f(p.scatter_density, 0.02f, 1.0f);
    cb.block_vary      = clamp_f(p.block_vary, 0.0f, 1.0f);
    cb.dir_bias        = clamp_f(p.dir_bias, -1.0f, 1.0f);
    const float dir_rad = clamp_f(p.dir_angle, -360.0f, 360.0f) * 0.01745329252f;
    cb.dir_cos         = std::cos(dir_rad);
    cb.dir_sin         = std::sin(dir_rad);
    cb.motion_mix      = motion_mix;
    cb.match_block     = clamp_f(p.block_size, 8.0f, 64.0f);
    // Inverse map from current pixel centers to the previous feedback surface.
    // The center is in pixels around image center. Positive angles turn clockwise.
    const float gain = cb.advect_scale;
    if (profile==1 || profile==4 || (profile>=7 && profile<=9) || profile==11) {
        cb.dx = gain * clamp_f(p.pan_x,-1024.f,1024.f);
        cb.dy = gain * clamp_f(p.pan_y,-1024.f,1024.f);
    }
    cb.cx = .5f * w + clamp_f(p.center_x,-8192.f,8192.f);
    cb.cy = .5f * h + clamp_f(p.center_y,-8192.f,8192.f);
    const float radians = profile==2 || profile==4 ? gain * clamp_f(p.angle,-180.f,180.f) * .01745329252f : 0.f;
    const float mag = profile==3 || profile==4 ? clamp_f(1.f+gain*.01f*clamp_f(p.zoom,-80.f,200.f),.1f,13.f) : 1.f;
    cb.basis_x=std::cos(radians)/mag;
    cb.basis_y=std::sin(radians)/mag;

    auto& ring = inst->mosh_vectors;
    const DXGI_FORMAT flow_fmt = flow_texture_format();
    // One spare slice permits a same-frame redraw without losing the oldest vector.
    constexpr uint32_t windows[] = {3,5,10,15, 0,0,0,0, 3,5,10};
    const uint32_t window = profile >= 29 && profile <= 39 ? windows[profile - 29] : 0;
    if (ring.capacity && (!window || ring.capacity != window + 1 || ring.format != flow_fmt)) {
        m_vram_used_bytes -= (std::min)(m_vram_used_bytes, ring.bytes);
        ring = {};
    }
    if (!cb.has_prev) {
        ring.count = 0;
        // The unmodified source is already in the host. Only seed private history.
        preserve_input = true;
        if (!donor && inst->slots[inst->curr_idx].color.format == next.format) {
            ctx->CopySubresourceRegion(next.tex.Get(), 0, 0, 0, 0, src_tex, 0, nullptr);
        } else {
            ID3D11ShaderResourceView* inputs[] = {src_srv};
            ID3D11UnorderedAccessView* outputs[] = {next.uav.Get()};
            if (!dispatch_cs_locked(ctx, guard, m_cs_flow_retime_mosh.Get(), &cb, sizeof(cb),
                                    inputs, 1, outputs, 1, w, h, true)) return false;
        }
    } else {
        ScopedTex vectors;
        if (need_pframe) {
            const bool has_flow = compute_optical_flow_locked(ctx, guard, *inst, true, w, h, frame);
            const float saved_block = cb.block_size;
            const uint32_t block = static_cast<uint32_t>(std::round(clamp_f(mode == 2 ? cb.block_size : cb.match_block, 8.f, 64.f)));
            const uint32_t bw = (w + block - 1) / block, bh = (h + block - 1) / block;
            vectors = acquire_tex_locked(bw, bh, DXGI_FORMAT_R16G16B16A16_FLOAT, inst_key);
            if (!vectors) return false;
            cb.block_size = static_cast<float>(block);
            cb.match_block = static_cast<float>(block);
            cb.has_bidir = has_flow ? 1u : 0u;
            cb.mode = 3;
            ID3D11ShaderResourceView* pairs[] = {
                src_srv,
                previous.color.srv.Get(),
                has_flow ? m_shared_flow.srv.Get() : nullptr,
                has_flow ? m_shared_conf.srv.Get() : nullptr
            };
            ID3D11UnorderedAccessView* result[] = {vectors->gpu.uav.Get()};
            if (!dispatch_cs_locked(ctx, guard, m_cs_flow_retime_mosh.Get(), &cb, sizeof(cb),
                                    pairs, 4, result, 1, bw, bh, true)) return false;
            cb.block_size = mode == 2 ? static_cast<float>(block) : saved_block;
            cb.mode = static_cast<uint32_t>(mode);
        } else if (flow && !compute_optical_flow_locked(ctx, guard, *inst, true, w, h, frame)) {
            return false;
        }
        if (window) {
            if (!ring.texture) {
                // Preserve all requested frames. Only reduce spatial resolution
                // when flow history alone would take over a quarter of the budget.
                const uint64_t bpp = bytes_per_pixel(flow_fmt);
                const uint64_t budget = flow_cache_budget_bytes();
                D3D11_TEXTURE2D_DESC desc{};
                desc.Width = w; desc.Height = h; desc.ArraySize = window + 1;
                desc.MipLevels = 1; desc.SampleDesc.Count = 1;
                desc.Format = flow_fmt;
                desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
                auto size = [&] { return bpp * desc.Width * desc.Height * desc.ArraySize; };
                while (size() > budget / 4 && (desc.Width > 16u || desc.Height > 16u)) {
                    desc.Width = (desc.Width + 1) / 2;
                    desc.Height = (desc.Height + 1) / 2;
                }
                evict_lru_to_budget_locked(size(), inst_key);
                VectorHistory fresh;
                if (FAILED(m_device->CreateTexture2D(&desc, nullptr, fresh.texture.GetAddressOf())) ||
                    FAILED(m_device->CreateShaderResourceView(fresh.texture.Get(), nullptr, fresh.srv.GetAddressOf())) ||
                    FAILED(m_device->CreateUnorderedAccessView(fresh.texture.Get(), nullptr, fresh.uav.GetAddressOf())))
                    return false;
                fresh.format = flow_fmt;
                fresh.width = desc.Width; fresh.height = desc.Height;
                fresh.capacity = desc.ArraySize;
                fresh.bytes = size();
                m_vram_used_bytes += fresh.bytes;
                ring = std::move(fresh);
            }
            cb.capacity = ring.capacity;
            cb.slot = static_cast<uint32_t>(frame) % ring.capacity;
            if (ring.count && ring.last_frame == frame)
                cb.used = ring.count - 1;
            else if (int64_t(ring.last_frame) + 1 == frame)
                cb.used = (std::min)(window, ring.count);
        }
        ID3D11ShaderResourceView* srvs[] = {
            src_srv, history.srv.Get(),
            (flow && m_shared_flow) ? m_shared_flow.srv.Get() : nullptr,
            (flow && m_shared_conf) ? m_shared_conf.srv.Get() : nullptr,
            nullptr, nullptr, vectors ? vectors->gpu.srv.Get() : nullptr, ring.srv.Get()
        };
        ID3D11UnorderedAccessView* outputs[] = {dst_uav, next.uav.Get()};
        if (!dispatch_cs_locked(ctx, guard, m_cs_flow_retime_mosh.Get(), &cb, sizeof(cb),
                                srvs, 8, outputs, 2, w, h, true)) return false;
        if (window) {
            // dispatch_cs_locked unbinds t7 before the array is written.
            cb.mode = 4; cb.width = ring.width; cb.height = ring.height;
            ID3D11ShaderResourceView* inputs[] = {nullptr, nullptr, m_shared_flow.srv.Get()};
            ID3D11UnorderedAccessView* record[] = {nullptr, nullptr, ring.uav.Get()};
            if (!dispatch_cs_locked(ctx, guard, m_cs_flow_retime_mosh.Get(), &cb, sizeof(cb),
                                    inputs, 3, record, 3, ring.width, ring.height, true)) return false;
            ring.count = cb.used + 1;
            ring.last_frame = frame;
        }
    }

    if (!redraw) {
        inst->mosh_prior_valid = valid;
        std::swap(inst->mosh_prior, inst->mosh_accum);
    }
    inst->mosh_frame = frame;
    inst->mosh_valid = true;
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

    if (!compute_optical_flow_locked(ctx, guard, *inst, has_prev, w, h, frame)) return false;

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
        inst->svgf_valid      = false;
        inst->svgf_prev_valid = false;
        inst->svgf_frame      = (std::numeric_limits<int>::min)();
        inst->svgf_ema_luma   = -1.0;
        inst->svgf_last_ratio = 1.0;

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

    // Separate prev (last committed frame < frame) and curr (this frame) slots so
    // redrawing the same frame ALWAYS reads prev and overwrites curr, never double-accumulating.
    const bool redraw   = same_frame && inst->svgf_valid && inst->svgf_frame == frame;
    const bool use_hist = has_prev && inst->svgf_valid && (redraw ? inst->svgf_prev_valid : true);
    const int  write_i  = redraw ? inst->svgf_idx : (1 - inst->svgf_idx);
    const int  read_i   = 1 - write_i;

    // Zero-stall async exposure deflicker via triple-buffered staging ring (ZERO blocking Map!)
    float deflicker_gain = 1.0f;
    const float deflicker_amt = clamp_f(p.deflicker, 0.0f, 1.0f);
    if (deflicker_amt > 0.001f) {
        if (!redraw) {
            inst->svgf_last_ratio = 1.0;
            int32_t raw[14] = {};
            uint32_t rw = w, rh = h, rstride = 2u;
            float rrhs = 16.0f;
            if (poll_async_reduction_locked(ctx, inst->key, w, h, frame, raw, rw, rh, rstride, rrhs)) {
                Affine6DofDelta sd = solve_affine_6dof_wls(raw, rw, rh, false, false, false, rstride, rrhs);
                if (sd.mean_luma > 1e-4) {
                    if (inst->svgf_ema_luma <= 0.0 || !has_prev) {
                        inst->svgf_ema_luma = sd.mean_luma;
                    } else {
                        inst->svgf_ema_luma = 0.85 * inst->svgf_ema_luma + 0.15 * sd.mean_luma;
                    }
                    inst->svgf_last_ratio = std::clamp(inst->svgf_ema_luma / sd.mean_luma, 0.65, 1.55);
                }
            }
            const FrameSlot& curr_slot = inst->slots[inst->curr_idx];
            Affine6DofDelta zero_pred{};
            submit_async_reduction_locked(ctx, guard, curr_slot.pyr[0].srv.Get(),
                                          m_shared_flow.srv.Get(), m_shared_conf.srv.Get(),
                                          inst->key, w, h, frame, false, zero_pred);
        }
        deflicker_gain = static_cast<float>(1.0 + (inst->svgf_last_ratio - 1.0) * deflicker_amt);
    }

    CBSvgf cbt{};
    cbt.width             = w;
    cbt.height            = h;
    cbt.has_history       = use_hist ? 1u : 0u;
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
        (cbt.has_history != 0u) ? inst->svgf_color[read_i].srv.Get()   : nullptr,
        (cbt.has_history != 0u) ? inst->svgf_moments[read_i].srv.Get() : nullptr,
        m_shared_flow.srv.Get(),
        m_shared_conf.srv.Get()
    };
    ID3D11UnorderedAccessView* uavs_t[2] = {
        inst->svgf_color[write_i].uav.Get(),
        inst->svgf_moments[write_i].uav.Get()
    };
    dispatch_cs_locked(ctx, guard, m_cs_svgf_temporal.Get(), &cbt, sizeof(cbt), srvs_t, 5, uavs_t, 2, w, h, true);

    inst->svgf_idx        = write_i;
    inst->svgf_frame      = frame;
    inst->svgf_valid      = true;
    inst->svgf_prev_valid = use_hist;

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

        if (pass == 0 && !is_last) {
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

    const float grid_strength = p.automatic ? .75f : clamp_f(p.grid_strength, 0.f, 1.f);
    const bool use_grid = grid_strength > 0.f && m_planar_uav && m_planar_buf && m_planar_staging;

    // Deterministic parameter hash (FNV-1a 64-bit) for bounded per-instance trajectory cache
    auto hash_stabilizer_params = [&]() noexcept -> uint64_t {
        uint64_t hv = 14695981039346656037ULL;
        auto mix = [&](uint64_t v) noexcept {
            hv ^= v;
            hv *= 1099511628211ULL;
        };
        auto qf = [](float v, float scale) noexcept -> uint64_t {
            return static_cast<uint64_t>(static_cast<int64_t>(std::llround(static_cast<double>(v) * scale)));
        };
        mix(static_cast<uint64_t>(w));
        mix(static_cast<uint64_t>(h));
        mix(static_cast<uint64_t>(std::llround(std::clamp(fps, 1.0, 240.0) * 100.0)));
        mix(p.automatic ? 1ULL : 0ULL);
        mix(use_grid ? 1ULL : 0ULL);
        mix(qf(clamp_f(p.strength, 0.f, 1.f), 10000.f));
        mix(qf(grid_strength, 10000.f));
        mix(qf(clamp_f(p.min_cutoff, 0.02f, 10.f), 10000.f));
        mix(qf(clamp_f(p.beta, 0.f, 5.f), 10000.f));
        mix(p.stab_rotation ? 1ULL : 0ULL);
        mix(p.stab_scale ? 1ULL : 0ULL);
        mix(p.stab_shear ? 1ULL : 0ULL);
        mix(p.auto_zoom ? 1ULL : 0ULL);
        mix(qf(clamp_f(p.max_zoom, 1.f, 2.f), 10000.f));
        mix(static_cast<uint64_t>(clamp_i(p.border_mode, 0, 2)));
        return hv;
    };
    const uint64_t param_hash = hash_stabilizer_params();

    auto clear_pending_reduce = [&]() noexcept {
        clear_async_reduction_owner_locked(inst->key);
    };

    if (p.reset_track) {
        inst->stab_cache.clear();
    }

    // Check bounded per-instance frame trajectory cache before re-analyzing:
    // revisiting a previously analyzed frame on timeline scrub/seek replays
    // the exact deterministic stabilized transform and restores trajectory state
    // so subsequent forward frames continue seamlessly.
    if (!p.reset_track) {
        for (auto& entry : inst->stab_cache) {
            if (entry.frame == frame && entry.param_hash == param_hash &&
                entry.width == w && entry.height == h) {
                entry.last_used_tick = m_tick;
                inst->stab           = entry.stab_snapshot;
                inst->motion_grid    = entry.grid_snapshot;
                if (!same_frame) clear_pending_reduce();

                CBPlanarWarp cb{};
                cb.width        = w;
                cb.height       = h;
                cb.border_mode  = entry.border_mode;
                cb.overlay_mode = entry.overlay_mode;
                if (entry.overlay_mode == 2u) {
                    std::memcpy(cb.grid, entry.cb_grid, sizeof(cb.grid));
                }
                cb.h_row0[0] = entry.inv_H[0]; cb.h_row0[1] = entry.inv_H[1]; cb.h_row0[2] = entry.inv_H[2];
                cb.h_row1[0] = entry.inv_H[3]; cb.h_row1[1] = entry.inv_H[4]; cb.h_row1[2] = entry.inv_H[5];
                cb.h_row2[0] = entry.inv_H[6]; cb.h_row2[1] = entry.inv_H[7]; cb.h_row2[2] = entry.inv_H[8];

                ID3D11ShaderResourceView*  srvs[1] = { src_srv };
                ID3D11UnorderedAccessView* uavs[1] = { dst_uav };
                dispatch_cs_locked(ctx, guard, m_cs_planar_warp.Get(), &cb, sizeof(cb), srvs, 1, uavs, 1, w, h, false);
                return true;
            }
        }
    }

    if (p.reset_track || !has_prev || inst->motion_grid.enabled != use_grid ||
        inst->motion_grid.automatic != p.automatic) {
        inst->stab.reset();
        inst->motion_grid = {};
        inst->motion_grid.enabled = use_grid;
        inst->motion_grid.automatic = p.automatic;
        clear_pending_reduce();
    }

    if (!compute_optical_flow_locked(ctx, guard, *inst, has_prev, w, h, frame)) return false;

    const double dt = 1.0 / std::clamp(fps, 1.0, 240.0);
    const double max_shift_x = (std::max)(32.0, 0.35 * static_cast<double>(w));
    const double max_shift_y = (std::max)(32.0, 0.35 * static_cast<double>(h));

    const double eff_strength = clamp_f(p.strength, 0.0f, 1.0f);

    if (use_grid && has_prev && !same_frame && !p.reset_track) {
        // Reuse the planar tracker buffers and backward flow. Swap the luma
        // views because the regular grid is in the current image.
        CBFlow sample_cb{};
        sample_cb.width = w;
        sample_cb.height = h;
        sample_cb.quad_c01[2] = sample_cb.quad_c23[0] = static_cast<float>(w);
        sample_cb.quad_c23[1] = sample_cb.quad_c23[3] = static_cast<float>(h);
        ID3D11ShaderResourceView* inputs[4] = {
            inst->slots[1 - inst->curr_idx].pyr[0].srv.Get(),
            inst->slots[inst->curr_idx].pyr[0].srv.Get(),
            m_shared_flow.srv.Get(), m_shared_conf.srv.Get()
        };
        ID3D11UnorderedAccessView* outputs[3] = { nullptr, nullptr, m_planar_uav.Get() };
        dispatch_cs_locked(ctx, guard, m_cs_planar_track_sample.Get(), &sample_cb, sizeof(sample_cb),
                           inputs, 4, outputs, 3, 8u, 8u, true, 8u, 8u);
        ctx->CopyResource(m_planar_staging.Get(), m_planar_buf.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        PlanarCorrSample samples[64]{};
        double luma_diff = -1.0;
        if (SUCCEEDED(ctx->Map(m_planar_staging.Get(), 0, D3D11_MAP_READ, 0, &mapped))) {
            ++m_frame_readbacks;
            const auto* bytes = static_cast<const uint8_t*>(mapped.pData);
            std::memcpy(samples, bytes, sizeof(samples));
            float luma_means[2] = { 0.0f, 0.0f };
            std::memcpy(luma_means, bytes + 64u * 24u, sizeof(luma_means));
            ctx->Unmap(m_planar_staging.Get(), 0);
            if (std::isfinite(luma_means[0]) && std::isfinite(luma_means[1])) {
                const double y0 = static_cast<double>((std::max)(luma_means[0], 0.0f));
                const double y1 = static_cast<double>((std::max)(luma_means[1], 0.0f));
                luma_diff = std::abs(y0 - y1) / (std::max)(1.0, (std::max)(y0, y1));
            }
        }
        const double cutoff = p.automatic ? .7 : clamp_f(p.min_cutoff, 0.02f, 10.f);
        const double beta = p.automatic ? .002 : clamp_f(p.beta, 0.f, 5.f);
        const auto motion = inst->motion_grid.advance(samples, w, h, dt, cutoff, beta,
                                                     p.automatic || p.stab_rotation,
                                                     p.automatic || p.stab_scale, p.automatic || p.stab_shear,
                                                     luma_diff);
        if (motion.valid_pixels > 0) {
            inst->stab.update(motion, dt, cutoff, beta, eff_strength,
                              max_shift_x, 0.25, p.automatic, max_shift_y);
        } else if (inst->motion_grid.scene_cut) {
            // Abrupt scene cut detected: reset cleanly so the new shot starts unwarped.
            inst->stab.reset();
            inst->motion_grid = {};
            inst->motion_grid.enabled = true;
            inst->motion_grid.automatic = p.automatic;
        } else {
            // Transient whip-pan blur or occlusion: motion_grid.advance() already
            // smoothly decayed local/rolling-shutter mesh offsets; smoothly decay
            // global trajectory correction toward identity without a 1-frame snap.
            inst->stab.decay_toward_identity(dt);
        }
    } else if (!use_grid && has_prev && !same_frame && !p.reset_track) {
        // Default affine path stays asynchronous.
        int32_t raw[14] = {};
        uint32_t rw = w, rh = h, rstride = 2u;
        float rrhs = 16.0f;
        if (poll_async_reduction_locked(ctx, inst->key, w, h, frame, raw, rw, rh, rstride, rrhs)) {
            Affine6DofDelta est = solve_affine_6dof_wls(
                raw, rw, rh, p.stab_rotation, p.stab_scale, p.stab_shear, rstride, rrhs);
            const bool luma_cut = (inst->stab.last_mean_luma >= 0.0 && est.mean_luma > 0.0 &&
                                   std::abs(est.mean_luma - inst->stab.last_mean_luma) > 0.32);
            if (est.valid_motion && est.valid_pixels >= 16 && est.total_weight > 1e-4) {
                inst->stab.update(est, dt,
                                  clamp_f(p.min_cutoff, 0.02f, 10.0f),
                                  clamp_f(p.beta, 0.0f, 5.0f),
                                  eff_strength,
                                  max_shift_x, 0.25, false, max_shift_y);
            } else if (luma_cut) {
                inst->stab.reset();
                inst->stab.last_mean_luma = est.mean_luma;
            } else {
                inst->stab.decay_toward_identity(dt);
            }
        }

        const FrameSlot& curr_slot = inst->slots[inst->curr_idx];
        submit_async_reduction_locked(ctx, guard, curr_slot.pyr[0].srv.Get(),
                                      m_shared_flow.srv.Get(), m_shared_conf.srv.Get(),
                                      inst->key, w, h, frame,
                                      inst->stab.has_delta, inst->stab.last_delta);
    }

    // Apply current strength dynamically to unscaled trajectory estimate so scrubbing
    // strength while paused immediately reflects 1 -> 0 (exact identity) -> 0.5!
    inst->stab.apply_strength(eff_strength);
    float inv_H[9] = {};
    inst->stab.build_inverse_warp_matrix(w, h, p.auto_zoom && !use_grid, clamp_f(p.max_zoom, 1.0f, 2.0f), inv_H, eff_strength);

    CBPlanarWarp cb{};
    cb.width        = w;
    cb.height       = h;
    cb.border_mode  = static_cast<uint32_t>(clamp_i(p.border_mode, 0, 2));
    cb.overlay_mode = 0u;
    if (use_grid) {
        cb.overlay_mode = 2u;
        const float gain = grid_strength * static_cast<float>(eff_strength) *
                           (p.automatic ? inst->motion_grid.coverage : 1.f);
        float margin[2]{};
        for (int i = 0; i != 64; ++i) for (int ax = 0; ax != 2; ++ax) {
            cb.grid[i][ax] = gain * inst->motion_grid.offset[i][ax];
            margin[ax] = (std::max)(margin[ax], std::abs(cb.grid[i][ax]));
        }
        if (p.automatic && eff_strength > 0.0) {
            inst->motion_grid.frame_crop(inv_H,float(w),float(h),margin,clamp_f(p.max_zoom,1.f,2.f),
                                         dt,same_frame);
            cb.border_mode=1u;
        } else if (p.auto_zoom && !p.automatic && eff_strength > 0.0) {
            const float cx = w * 0.5f, cy = h * 0.5f;
            const float offset_x = std::abs(inv_H[0]*cx + inv_H[1]*cy + inv_H[2] - cx) + margin[0];
            const float offset_y = std::abs(inv_H[3]*cx + inv_H[4]*cy + inv_H[5] - cy) + margin[1];
            const float extent_x = std::abs(inv_H[0])*cx + std::abs(inv_H[1])*cy;
            const float extent_y = std::abs(inv_H[3])*cx + std::abs(inv_H[4])*cy;
            const float required = (std::max)(extent_x / (std::max)(cx-offset_x, 1.f),
                                              extent_y / (std::max)(cy-offset_y, 1.f));
            // Scale the linear transform around the image center exactly once.
            if (required > 1.f) {
                const float zoom = (std::min)(clamp_f(p.max_zoom, 1.f, 2.f), required);
                for (int k : {0, 3}) {
                    inv_H[k+2] += (1.f - 1.f/zoom)*(inv_H[k]*cx + inv_H[k+1]*cy);
                    inv_H[k] /= zoom;
                    inv_H[k+1] /= zoom;
                }
            }
        }
    }
    cb.h_row0[0] = inv_H[0]; cb.h_row0[1] = inv_H[1]; cb.h_row0[2] = inv_H[2]; cb.h_row0[3] = 0.0f;
    cb.h_row1[0] = inv_H[3]; cb.h_row1[1] = inv_H[4]; cb.h_row1[2] = inv_H[5]; cb.h_row1[3] = 0.0f;
    cb.h_row2[0] = inv_H[6]; cb.h_row2[1] = inv_H[7]; cb.h_row2[2] = inv_H[8]; cb.h_row2[3] = 0.0f;

    // Cache analyzed stabilization transform & trajectory snapshot for deterministic seek/scrub replay.
    {
        TemporalInstance::StabCacheEntry fresh{};
        fresh.frame          = frame;
        fresh.param_hash     = param_hash;
        fresh.width          = w;
        fresh.height         = h;
        fresh.last_used_tick = m_tick;
        std::memcpy(fresh.inv_H, inv_H, sizeof(fresh.inv_H));
        std::memcpy(fresh.cb_grid, cb.grid, sizeof(fresh.cb_grid));
        fresh.border_mode    = cb.border_mode;
        fresh.overlay_mode   = cb.overlay_mode;
        fresh.stab_snapshot  = inst->stab;
        fresh.grid_snapshot  = inst->motion_grid;

        bool replaced = false;
        for (auto& e : inst->stab_cache) {
            if (e.frame == frame && e.param_hash == param_hash && e.width == w && e.height == h) {
                e = fresh;
                replaced = true;
                break;
            }
        }
        if (!replaced) {
            if (inst->stab_cache.size() >= kMaxStabCacheEntries) {
                size_t lru_idx = 0;
                uint64_t oldest = inst->stab_cache[0].last_used_tick;
                for (size_t i = 1; i < inst->stab_cache.size(); ++i) {
                    if (inst->stab_cache[i].last_used_tick < oldest) {
                        oldest = inst->stab_cache[i].last_used_tick;
                        lru_idx = i;
                    }
                }
                inst->stab_cache[lru_idx] = fresh;
            } else {
                inst->stab_cache.push_back(fresh);
            }
        }
    }

    ID3D11ShaderResourceView*  srvs[1] = { src_srv };
    ID3D11UnorderedAccessView* uavs[1] = { dst_uav };
    dispatch_cs_locked(ctx, guard, m_cs_planar_warp.Get(), &cb, sizeof(cb), srvs, 1, uavs, 1, w, h, false);
    return true;
}

bool CompGpuEngine::run_ibk_keyer_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11Texture2D* src_tex, ID3D11ShaderResourceView* src_srv,
    ID3D11UnorderedAccessView* dst_uav,
    uint64_t inst_key, uint32_t w, uint32_t h, const IbkKeyerParams& p) {

    // Optional real Background Light-Wrap plate capture (persistent per instance)
    if (p.capture_bg && inst_key != 0ULL && src_tex) {
        ++m_tick;
        D3D11_TEXTURE2D_DESC sd{};
        src_tex->GetDesc(&sd);
        auto& inst_ptr = m_instances[inst_key];
        if (!inst_ptr) {
            inst_ptr = std::make_unique<TemporalInstance>();
            inst_ptr->key = inst_key;
        }
        TemporalInstance& inst = *inst_ptr;
        inst.last_tick = m_tick;
        if (!inst.ibk_bg_plate || inst.ibk_bg_plate.width != w || inst.ibk_bg_plate.height != h ||
            inst.ibk_bg_plate.format != sd.Format) {
            uint64_t old_b = inst.ibk_bg_plate.bytes;
            m_vram_used_bytes = (m_vram_used_bytes >= old_b) ? (m_vram_used_bytes - old_b) : 0ULL;
            inst.ibk_bg_plate.reset();
            evict_lru_to_budget_locked(static_cast<uint64_t>(w) * h * bytes_per_pixel(sd.Format), inst_key);
            if (!create_gpu_tex_locked(w, h, sd.Format, inst.ibk_bg_plate)) return false;
            m_vram_used_bytes += inst.ibk_bg_plate.bytes;
        }
        ctx->CopyResource(inst.ibk_bg_plate.tex.Get(), src_tex);
        inst.ibk_bg_valid = true;
    }

    ID3D11ShaderResourceView* bg_plate_srv = nullptr;
    if (inst_key != 0ULL) {
        auto it = m_instances.find(inst_key);
        if (it != m_instances.end() && it->second->ibk_bg_valid && it->second->ibk_bg_plate) {
            it->second->last_tick = ++m_tick;
            bg_plate_srv = it->second->ibk_bg_plate.srv.Get();
        }
    }

    CBIbkKeyer cb{};
    cb.width           = w;
    cb.height          = h;
    cb.screen_type     = static_cast<uint32_t>(clamp_i(p.screen_type, 0, 2));
    cb.view_mode       = static_cast<uint32_t>(clamp_i(p.view_mode, 0, 4));
    cb.screen_r        = clamp_f(p.screen_r, 0.0f, 1.0f);
    cb.screen_g        = clamp_f(p.screen_g, 0.0f, 1.0f);
    cb.screen_b        = clamp_f(p.screen_b, 0.0f, 1.0f);
    cb.screen_balance  = clamp_f(p.screen_balance, 0.0f, 1.0f);
    cb.screen_gain     = clamp_f(p.screen_gain, 0.25f, 4.0f);
    cb.clip_black      = clamp_f(p.clip_black, 0.0f, 0.95f);
    cb.clip_white      = clamp_f(p.clip_white, cb.clip_black + 0.01f, 1.0f);
    cb.edge_softness   = clamp_f(p.edge_softness, 0.0f, 8.0f);
    cb.despill         = clamp_f(p.despill, 0.0f, 1.0f);
    cb.choke           = clamp_f(p.choke, -6.0f, 6.0f);
    cb.light_wrap      = clamp_f(p.light_wrap, 0.0f, 2.0f);
    cb.wrap_radius     = clamp_f(p.wrap_radius, 1.0f, 32.0f);
    cb.wrap_r          = clamp_f(p.wrap_r, 0.0f, 4.0f);
    cb.wrap_g          = clamp_f(p.wrap_g, 0.0f, 4.0f);
    cb.wrap_b          = clamp_f(p.wrap_b, 0.0f, 4.0f);
    cb.clean_plate_amt = clamp_f(p.clean_plate, 0.0f, 1.0f);
    cb.edge_extend     = clamp_f(p.edge_extend, 0.0f, 1.0f);
    cb.step_px         = 1u;
    cb.has_bg_plate    = bg_plate_srv ? 1u : 0u;

    // Pass 1 & 2: Auto-Iterative IBK Clean-Plate Generation (multi-scale jump-flood hole fill!)
    ScopedTex cp_a, cp_b;
    ID3D11ShaderResourceView* clean_srv = m_dummy_rgba_srv.Get();
    if (cb.clean_plate_amt > 0.001f || cb.view_mode == 4u) {
        cp_a = acquire_tex_locked(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, inst_key);
        cp_b = acquire_tex_locked(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, inst_key);
        if (!cp_a || !cp_b) return false;

        ID3D11ShaderResourceView*  srvs_i[1] = { src_srv };
        ID3D11UnorderedAccessView* uavs_i[1] = { cp_a->gpu.uav.Get() };
        dispatch_cs_locked(ctx, guard, m_cs_ibk_cleanplate_init.Get(), &cb, sizeof(cb), srvs_i, 1, uavs_i, 1, w, h, false);

        PoolTexture* cur_cp = cp_a.get();
        PoolTexture* nxt_cp = cp_b.get();
        static constexpr uint32_t kCleanSteps[6] = { 1u, 2u, 4u, 8u, 16u, 32u };
        for (int s = 0; s < 6; ++s) {
            cb.step_px = kCleanSteps[s];
            ID3D11ShaderResourceView*  srvs_s[2] = { nullptr, cur_cp->gpu.srv.Get() };
            ID3D11UnorderedAccessView* uavs_s[1] = { nxt_cp->gpu.uav.Get() };
            dispatch_cs_locked(ctx, guard, m_cs_ibk_cleanplate_stack.Get(), &cb, sizeof(cb), srvs_s, 2, uavs_s, 1, w, h, false);
            std::swap(cur_cp, nxt_cp);
        }
        clean_srv = cur_cp->gpu.srv.Get();
    }

    // Pass 3: Per-pixel Clean-Plate IBK Screen Subtraction + Oklab Despill
    ScopedTex mid = acquire_tex_locked(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, inst_key);
    if (!mid) return false;
    {
        ID3D11ShaderResourceView*  srvs1[2] = { src_srv, clean_srv };
        ID3D11UnorderedAccessView* uavs1[1] = { mid->gpu.uav.Get() };
        dispatch_cs_locked(ctx, guard, m_cs_ibk_matte.Get(), &cb, sizeof(cb), srvs1, 2, uavs1, 1, w, h, false);
    }

    cp_a.release();
    cp_b.release();

    // Pass 4: Edge-Extend foreground interior color bleed (eliminates green/dark edge fringe!)
    ScopedTex mid_ext;
    ID3D11ShaderResourceView* matte_srv = mid->gpu.srv.Get();
    if (cb.edge_extend > 0.001f && cb.view_mode != 4u) {
        mid_ext = acquire_tex_locked(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, inst_key);
        if (!mid_ext) return false;
        ID3D11ShaderResourceView*  srvs_e[1] = { mid->gpu.srv.Get() };
        ID3D11UnorderedAccessView* uavs_e[1] = { mid_ext->gpu.uav.Get() };
        dispatch_cs_locked(ctx, guard, m_cs_ibk_edge_extend.Get(), &cb, sizeof(cb), srvs_e, 1, uavs_e, 1, w, h, false);
        matte_srv = mid_ext->gpu.srv.Get();
    }

    // Pass 5 & 6: True Separable Gaussian Background Light-Wrap (H then V)
    ScopedTex wrap_h, wrap_v;
    ID3D11ShaderResourceView* wrap_srv = m_dummy_rgba_srv.Get();
    if (cb.light_wrap > 0.001f && cb.view_mode != 4u) {
        wrap_h = acquire_tex_locked(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, inst_key);
        wrap_v = acquire_tex_locked(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, inst_key);
        if (!wrap_h || !wrap_v) return false;

        ID3D11ShaderResourceView*  srvs_gh[3] = { matte_srv, nullptr, bg_plate_srv ? bg_plate_srv : m_dummy_rgba_srv.Get() };
        ID3D11UnorderedAccessView* uavs_gh[1] = { wrap_h->gpu.uav.Get() };
        dispatch_cs_locked(ctx, guard, m_cs_ibk_gauss_h.Get(), &cb, sizeof(cb), srvs_gh, 3, uavs_gh, 1, w, h, true);

        ID3D11ShaderResourceView*  srvs_gv[4] = { nullptr, nullptr, nullptr, wrap_h->gpu.srv.Get() };
        ID3D11UnorderedAccessView* uavs_gv[1] = { wrap_v->gpu.uav.Get() };
        dispatch_cs_locked(ctx, guard, m_cs_ibk_gauss_v.Get(), &cb, sizeof(cb), srvs_gv, 4, uavs_gv, 1, w, h, true);
        wrap_srv = wrap_v->gpu.srv.Get();
    }

    // Pass 7: Choke + Edge Softness + Separable Gaussian BG Light-Wrap Composite
    {
        ID3D11ShaderResourceView*  srvs2[4] = { matte_srv, nullptr, nullptr, wrap_srv };
        ID3D11UnorderedAccessView* uavs2[1] = { dst_uav };
        dispatch_cs_locked(ctx, guard, m_cs_ibk_refine_wrap.Get(), &cb, sizeof(cb), srvs2, 4, uavs2, 1, w, h, false);
    }
    return true;
}

bool CompGpuEngine::run_bezier_roto_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
    uint32_t w, uint32_t h, int frame, uint64_t link_source_id, const BezierRotoParams& p) {

    BezierRotoData data = p.shape;
    if (!data.initialized) {
        init_default_bezier_polygon(data, clamp_i(p.seg_count, 4, 8));
    }

    const float fw = static_cast<float>(w);
    const float fh = static_cast<float>(h);
    const float cx = fw * 0.5f;
    const float cy = fh * 0.5f;

    CBBezierRoto cb{};
    cb.width          = w;
    cb.height         = h;
    cb.global_invert  = p.invert ? 1u : 0u;
    cb.view_mode      = static_cast<uint32_t>(clamp_i(p.view_mode, 0, 2));
    cb.use_homography = 0u;
    cb.inv_h0[0] = 1.0f; cb.inv_h1[1] = 1.0f; cb.inv_h2[2] = 1.0f;

    if (p.link_planar_track && !m_planar_records.empty()) {
        const bool     has_stamp = (aul2box_bus::current_render.valid != 0u);
        const int32_t  cur_scene = has_stamp ? aul2box_bus::current_render.scene_id  : 0;
        const int64_t  cur_obj   = has_stamp ? aul2box_bus::current_render.object_id : 0;
        const uint32_t cur_ref   = has_stamp ? aul2box_bus::current_render.reference : 0u;

        auto pick_best = [&](auto&& predicate) -> const PlanarMatrixRecord* {
            const PlanarMatrixRecord* best = nullptr;
            for (const auto& kv : m_planar_records) {
                const PlanarMatrixRecord& rec = kv.second;
                if (rec.width != w || rec.height != h) continue;
                if (rec.scene_id != cur_scene || rec.reference != cur_ref) continue;
                if (!predicate(rec)) continue;
                if (!best) {
                    best = &rec;
                } else {
                    const bool rec_exact  = (rec.frame == frame);
                    const bool best_exact = (best->frame == frame);
                    if ((rec_exact && !best_exact) ||
                        (rec_exact == best_exact && rec.last_tick > best->last_tick)) {
                        best = &rec;
                    }
                }
            }
            return best;
        };

        const PlanarMatrixRecord* chosen = nullptr;
        if (p.planar_source_id != 0ULL) {
            // Priority 1: Explicit cross-object / explicit source link ID
            chosen = pick_best([&](const PlanarMatrixRecord& r) { return r.source_id == p.planar_source_id; });
        } else if (link_source_id != 0ULL) {
            // Priority 2: Matching script instance_id, then same AviUtl2 object_id
            chosen = pick_best([&](const PlanarMatrixRecord& r) { return r.source_id == link_source_id; });
            if (!chosen && cur_obj != 0) {
                chosen = pick_best([&](const PlanarMatrixRecord& r) { return r.object_id == cur_obj; });
            }
        } else if (cur_obj != 0) {
            // Priority 3: Same AviUtl2 object (native filter or same-object script)
            chosen = pick_best([&](const PlanarMatrixRecord& r) { return r.object_id == cur_obj; });
        } else if (!has_stamp) {
            // Priority 4: Legacy host (< 2011400) without render stamp
            chosen = pick_best([&](const PlanarMatrixRecord& r) { return r.object_id == 0; });
        }

        if (chosen) {
            double invH[9] = {};
            if (mat3_invert(chosen->H, invH)) {
                cb.use_homography = 1u;
                cb.inv_h0[0] = static_cast<float>(invH[0]); cb.inv_h0[1] = static_cast<float>(invH[1]); cb.inv_h0[2] = static_cast<float>(invH[2]);
                cb.inv_h1[0] = static_cast<float>(invH[3]); cb.inv_h1[1] = static_cast<float>(invH[4]); cb.inv_h1[2] = static_cast<float>(invH[5]);
                cb.inv_h2[0] = static_cast<float>(invH[6]); cb.inv_h2[1] = static_cast<float>(invH[7]); cb.inv_h2[2] = static_cast<float>(invH[8]);
            }
        }
    }

    uint32_t out_shapes = 0u;
    for (int s = 0; s < BezierRotoData::kMaxShapes; ++s) {
        const RotoShape& src_sh = data.shapes[s];
        if (!src_sh.enabled || src_sh.node_count < 3) continue;

        const int n = clamp_i(src_sh.node_count, 3, 8);
        RotoShapeGpu& dst_sh = cb.shapes[out_shapes++];

        const float fi  = clamp_f(p.use_per_shape_fe ? src_sh.feather_inner : p.feather_inner, 0.0f, 512.0f);
        const float fo  = clamp_f(p.use_per_shape_fe ? src_sh.feather_outer : p.feather_outer, 0.0f, 512.0f);
        const float exp = clamp_f(p.use_per_shape_fe ? src_sh.expansion     : p.expansion,    -256.0f, 256.0f);

        dst_sh.meta[0]   = static_cast<uint32_t>(n);
        dst_sh.meta[1]   = static_cast<uint32_t>(clamp_i(src_sh.bool_op, 0, 2));
        dst_sh.meta[2]   = src_sh.invert ? 1u : 0u;
        dst_sh.meta[3]   = 1u;
        dst_sh.params[0] = fi;
        dst_sh.params[1] = fo;
        dst_sh.params[2] = exp;
        dst_sh.params[3] = clamp_f(src_sh.opacity, 0.0f, 1.0f);

        float min_x =  1e9f, min_y =  1e9f;
        float max_x = -1e9f, max_y = -1e9f;
        float max_ef = 1.0f;

        for (int i = 0; i < n; ++i) {
            const BezierNode& a = src_sh.nodes[i];
            const BezierNode& b = src_sh.nodes[(i + 1) % n];

            const float p0x = cx + a.x * fw;
            const float p0y = cy + a.y * fh;
            const float p1x = cx + (a.x + a.out_dx) * fw;
            const float p1y = cy + (a.y + a.out_dy) * fh;
            const float p2x = cx + (b.x + b.in_dx)  * fw;
            const float p2y = cy + (b.y + b.in_dy)  * fh;
            const float p3x = cx + b.x * fw;
            const float p3y = cy + b.y * fh;

            dst_sh.seg_p01[i][0] = p0x; dst_sh.seg_p01[i][1] = p0y;
            dst_sh.seg_p01[i][2] = p1x; dst_sh.seg_p01[i][3] = p1y;
            dst_sh.seg_p23[i][0] = p2x; dst_sh.seg_p23[i][1] = p2y;
            dst_sh.seg_p23[i][2] = p3x; dst_sh.seg_p23[i][3] = p3y;

            min_x = (std::min)(min_x, (std::min)((std::min)(p0x, p1x), (std::min)(p2x, p3x)));
            min_y = (std::min)(min_y, (std::min)((std::min)(p0y, p1y), (std::min)(p2y, p3y)));
            max_x = (std::max)(max_x, (std::max)((std::max)(p0x, p1x), (std::max)(p2x, p3x)));
            max_y = (std::max)(max_y, (std::max)((std::max)(p0y, p1y), (std::max)(p2y, p3y)));

            const float ef = clamp_f(a.edge_feather > 0.01f ? a.edge_feather : 1.0f, 0.05f, 8.0f);
            max_ef = (std::max)(max_ef, ef);
            if (i < 4) dst_sh.edge_f03[i]     = ef;
            else       dst_sh.edge_f47[i - 4] = ef;
        }

        const float pad = (std::max)(fo * max_ef, 0.0f) + std::abs(exp) + 6.0f;
        dst_sh.aabb[0] = min_x - pad;
        dst_sh.aabb[1] = min_y - pad;
        dst_sh.aabb[2] = max_x + pad;
        dst_sh.aabb[3] = max_y + pad;
    }

    if (out_shapes == 0u) {
        // Safety fallback if user disabled all shapes
        cb.shape_count = 1u;
        cb.shapes[0].meta[3] = 0u;
    } else {
        cb.shape_count = out_shapes;
    }

    ID3D11ShaderResourceView*  srvs[1] = { src_srv };
    ID3D11UnorderedAccessView* uavs[1] = { dst_uav };
    dispatch_cs_locked(ctx, guard, m_cs_bezier_roto.Get(), &cb, sizeof(cb), srvs, 1, uavs, 1, w, h, false);
    return true;
}

bool CompGpuEngine::run_planar_track_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11Texture2D* src_tex, ID3D11ShaderResourceView* src_srv,
    ID3D11UnorderedAccessView* dst_uav,
    uint64_t inst_key, uint64_t source_id, uint32_t w, uint32_t h, int frame, const PlanarTrackParams& p) {

    bool has_prev = false, same_frame = false;
    TemporalInstance* inst = prepare_temporal_frame_locked(ctx, guard, src_tex, src_srv, inst_key, w, h, frame, has_prev, same_frame);
    if (!inst) return false;

    const double fw = static_cast<double>(w);
    const double fh = static_cast<double>(h);
    const double cx = fw * 0.5;
    const double cy = fh * 0.5;

    PlanarTrackData qd = p.quad;
    if (!qd.initialized) init_default_planar_quad(qd);

    bool quad_edited = !inst->planar_has_input_quad || (p.quad_revision != inst->planar_last_quad_rev);
    if (!quad_edited) {
        for (int i = 0; i < 4; ++i) {
            if (std::abs(qd.corners[i][0] - inst->planar_last_input_corners[i][0]) > 1e-6f ||
                std::abs(qd.corners[i][1] - inst->planar_last_input_corners[i][1]) > 1e-6f) {
                quad_edited = true;
                break;
            }
        }
    }

    // Resetting tracking OR editing/resetting the 4 quad corners establishes a new reference frame
    // immediately (do NOT integrate dH on this frame!).
    const bool establish_ref = (!inst->planar_init || p.reset_track || !has_prev || quad_edited);
    if (establish_ref) {
        for (int i = 0; i < 4; ++i) {
            inst->planar_corners[i][0] = cx + static_cast<double>(qd.corners[i][0]) * fw;
            inst->planar_corners[i][1] = cy + static_cast<double>(qd.corners[i][1]) * fh;
            inst->planar_last_input_corners[i][0] = qd.corners[i][0];
            inst->planar_last_input_corners[i][1] = qd.corners[i][1];
        }
        mat3_identity(inst->planar_H);
        inst->planar_init           = true;
        inst->planar_has_input_quad = true;
        inst->planar_last_quad_rev  = p.quad_revision;
        inst->planar_ref_frame      = frame;
    }

    if (!compute_optical_flow_locked(ctx, guard, *inst, has_prev, w, h, frame)) return false;

    if (!establish_ref && has_prev && !same_frame && inst->planar_ref_frame != frame &&
        m_planar_uav && m_planar_buf && m_planar_staging) {
        const FrameSlot& curr_slot = inst->slots[inst->curr_idx];
        const FrameSlot& prev_slot = inst->slots[1 - inst->curr_idx];

        ScopedTex flow_0to1 = acquire_tex_locked(w, h, flow_texture_format(), inst->key);
        ScopedTex conf_0to1 = acquire_tex_locked(w, h, DXGI_FORMAT_R16_FLOAT, inst->key);
        if (flow_0to1 && conf_0to1 &&
            compute_flow_pair_locked(ctx, guard, prev_slot, curr_slot,
                                     flow_0to1->gpu.uav.Get(), conf_0to1->gpu.uav.Get(), inst->key, w, h)) {
            CBFlow cb{};
            cb.width  = w;
            cb.height = h;
            cb.quad_c01[0] = static_cast<float>(inst->planar_corners[0][0]);
            cb.quad_c01[1] = static_cast<float>(inst->planar_corners[0][1]);
            cb.quad_c01[2] = static_cast<float>(inst->planar_corners[1][0]);
            cb.quad_c01[3] = static_cast<float>(inst->planar_corners[1][1]);
            cb.quad_c23[0] = static_cast<float>(inst->planar_corners[2][0]);
            cb.quad_c23[1] = static_cast<float>(inst->planar_corners[2][1]);
            cb.quad_c23[2] = static_cast<float>(inst->planar_corners[3][0]);
            cb.quad_c23[3] = static_cast<float>(inst->planar_corners[3][1]);

            ID3D11ShaderResourceView*  srvs[4] = {
                curr_slot.pyr[0].srv.Get(),
                prev_slot.pyr[0].srv.Get(),
                flow_0to1->gpu.srv.Get(),
                conf_0to1->gpu.srv.Get()
            };
            ID3D11UnorderedAccessView* uavs[3] = { nullptr, nullptr, m_planar_uav.Get() };
            dispatch_cs_locked(ctx, guard, m_cs_planar_track_sample.Get(), &cb, sizeof(cb),
                               srvs, 4, uavs, 3, 8u, 8u, true, 8u, 8u);

            ctx->CopyResource(m_planar_staging.Get(), m_planar_buf.Get());
            D3D11_MAPPED_SUBRESOURCE mapped{};
            if (SUCCEEDED(ctx->Map(m_planar_staging.Get(), 0, D3D11_MAP_READ, 0, &mapped))) {
                ++m_frame_readbacks;
                PlanarCorrSample samples[64]{};
                std::memcpy(samples, mapped.pData, sizeof(samples));
                ctx->Unmap(m_planar_staging.Get(), 0);

                double dH[9] = {};
                if (solve_homography_dlt_irls(samples, 64, dH)) {
                    double next_H[9] = {};
                    mat3_mul(dH, inst->planar_H, next_H);
                    for (int k = 0; k < 9; ++k) inst->planar_H[k] = next_H[k];

                    for (int i = 0; i < 4; ++i) {
                        double nx = 0.0, ny = 0.0;
                        mat3_project(dH, inst->planar_corners[i][0], inst->planar_corners[i][1], nx, ny);
                        if (std::isfinite(nx) && std::isfinite(ny)) {
                            inst->planar_corners[i][0] = std::clamp(nx, -fw, fw * 2.0);
                            inst->planar_corners[i][1] = std::clamp(ny, -fh, fh * 2.0);
                        }
                    }
                }
            }
        }
    }

    // Publish tracked homography & corners keyed strictly by this instance + render context
    {
        PlanarMatrixRecord rec{};
        rec.owner_key = inst->key;
        rec.source_id = source_id;
        rec.scene_id  = aul2box_bus::current_render.valid ? aul2box_bus::current_render.scene_id  : 0;
        rec.object_id = aul2box_bus::current_render.valid ? aul2box_bus::current_render.object_id : 0;
        rec.reference = aul2box_bus::current_render.valid ? aul2box_bus::current_render.reference : 0u;
        rec.frame     = frame;
        rec.width     = w;
        rec.height    = h;
        rec.last_tick = ++m_tick;
        for (int k = 0; k < 9; ++k) rec.H[k] = inst->planar_H[k];
        for (int i = 0; i < 4; ++i) {
            rec.corners[i][0] = static_cast<float>(inst->planar_corners[i][0]);
            rec.corners[i][1] = static_cast<float>(inst->planar_corners[i][1]);
        }
        m_planar_records[inst->key] = rec;
    }

    const int out_mode = clamp_i(p.output_mode, 0, 2);
    double warp_H[9] = {};
    if (out_mode == 1) {
        // Stabilize plane: sample curr at H(dst) so tracked plane returns to reference pose
        for (int k = 0; k < 9; ++k) warp_H[k] = inst->planar_H[k];
    } else {
        // CornerPin warp: map dst through inv(H) back into reference coordinates
        mat3_invert(inst->planar_H, warp_H);
    }

    CBPlanarWarp cb{};
    cb.width        = w;
    cb.height       = h;
    cb.border_mode  = static_cast<uint32_t>(clamp_i(p.border_mode, 0, 2));
    cb.overlay_mode = (out_mode == 2) ? 1u : 0u;
    cb.h_row0[0] = static_cast<float>(warp_H[0]); cb.h_row0[1] = static_cast<float>(warp_H[1]); cb.h_row0[2] = static_cast<float>(warp_H[2]);
    cb.h_row1[0] = static_cast<float>(warp_H[3]); cb.h_row1[1] = static_cast<float>(warp_H[4]); cb.h_row1[2] = static_cast<float>(warp_H[5]);
    cb.h_row2[0] = static_cast<float>(warp_H[6]); cb.h_row2[1] = static_cast<float>(warp_H[7]); cb.h_row2[2] = static_cast<float>(warp_H[8]);
    cb.quad_c01[0] = static_cast<float>(inst->planar_corners[0][0]);
    cb.quad_c01[1] = static_cast<float>(inst->planar_corners[0][1]);
    cb.quad_c01[2] = static_cast<float>(inst->planar_corners[1][0]);
    cb.quad_c01[3] = static_cast<float>(inst->planar_corners[1][1]);
    cb.quad_c23[0] = static_cast<float>(inst->planar_corners[2][0]);
    cb.quad_c23[1] = static_cast<float>(inst->planar_corners[2][1]);
    cb.quad_c23[2] = static_cast<float>(inst->planar_corners[3][0]);
    cb.quad_c23[3] = static_cast<float>(inst->planar_corners[3][1]);

    ID3D11ShaderResourceView*  srvs[1] = { src_srv };
    ID3D11UnorderedAccessView* uavs[1] = { dst_uav };
    dispatch_cs_locked(ctx, guard, m_cs_planar_warp.Get(), &cb, sizeof(cb), srvs, 1, uavs, 1, w, h, false);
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

    for (int source : {1, 2}) {
        if (requested_source != 0 && requested_source != source) continue;
        Aul2DepthInfo info{};
        auto ref = aul2box_bus::acquire_render_depth(dev, source == 1, info);
        if (ref) {
            out_depth_mode = info.encoding;
            ComPtr<ID3D11ShaderResourceView> depth;
            depth.Attach(ref.detach());
            return depth;
        }
    }

    out_depth_mode = 4u;
    return nullptr;
}

bool CompGpuEngine::run_z_defocus_locked(
    ID3D11Device* dev, ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv, ID3D11UnorderedAccessView* dst_uav,
    uint32_t w, uint32_t h, int frame, const ZDefocusParams& p) {

    const uint32_t tile_w = div_ceil_u32(w, 8u);
    const uint32_t tile_h = div_ceil_u32(h, 8u);
    ScopedTex coc_tex = acquire_tex_locked(w, h, DXGI_FORMAT_R16G16_FLOAT, 0ULL);
    ScopedTex tile_a  = acquire_tex_locked(tile_w, tile_h, DXGI_FORMAT_R16G16B16A16_FLOAT, 0ULL);
    ScopedTex tile_b  = acquire_tex_locked(tile_w, tile_h, DXGI_FORMAT_R16G16B16A16_FLOAT, 0ULL);
    if (!coc_tex || !tile_a || !tile_b) return false;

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
    cb.tile_w           = tile_w;
    cb.tile_h           = tile_h;
    cb.dilate_stride    = 1u;

    // Pass 1: Signed CoC & depth map
    {
        ID3D11ShaderResourceView*  srvs1[2] = { src_srv, ext_depth ? ext_depth.Get() : src_srv };
        ID3D11UnorderedAccessView* uavs1[1] = { coc_tex->gpu.uav.Get() };
        dispatch_cs_locked(ctx, guard, m_cs_zdefocus_coc.Get(), &cb, sizeof(cb), srvs1, 2, uavs1, 1, w, h, true);
    }

    // Pass 2: 8x8 tile near-field CoC & depth reduction ([numthreads(8,8,1)])
    {
        ID3D11ShaderResourceView*  srvs_t[2] = { nullptr, coc_tex->gpu.srv.Get() };
        ID3D11UnorderedAccessView* uavs_t[3] = { nullptr, nullptr, tile_a->gpu.uav.Get() };
        dispatch_cs_locked(ctx, guard, m_cs_zdefocus_tile_coc.Get(), &cb, sizeof(cb),
                           srvs_t, 2, uavs_t, 3, w, h, false, 8u, 8u);
    }

    // Pass 3: Multi-scale gapless tile dilation covering full max_coc up to 48px (6 tiles -> strides 1, 2, 4)
    PoolTexture* cur_tile = tile_a.get();
    PoolTexture* nxt_tile = tile_b.get();
    const uint32_t strides[3] = { 1u, 2u, 4u };
    const int n_dil = (cb.max_coc > 24.0f) ? 3 : ((cb.max_coc > 8.0f) ? 2 : 1);
    for (int d = 0; d < n_dil; ++d) {
        cb.dilate_stride = strides[d];
        ID3D11ShaderResourceView*  srvs_d[4] = { nullptr, nullptr, nullptr, cur_tile->gpu.srv.Get() };
        ID3D11UnorderedAccessView* uavs_d[3] = { nullptr, nullptr, nxt_tile->gpu.uav.Get() };
        dispatch_cs_locked(ctx, guard, m_cs_zdefocus_dilate_coc.Get(), &cb, sizeof(cb), srvs_d, 4, uavs_d, 3, tile_w, tile_h, false);
        std::swap(cur_tile, nxt_tile);
    }

    // Pass 4: Multi-Layer Depth-Peel Z-Defocus Bokeh
    {
        ID3D11ShaderResourceView* srvs2[4] = {
            src_srv,
            coc_tex->gpu.srv.Get(),
            stbn_srv ? stbn_srv.get() : m_dummy_stbn_srv.Get(),
            cur_tile->gpu.srv.Get()
        };
        ID3D11UnorderedAccessView* uavs2[2] = { nullptr, dst_uav };
        dispatch_cs_locked(ctx, guard, m_cs_zdefocus_bokeh.Get(), &cb, sizeof(cb), srvs2, 4, uavs2, 2, w, h, true);
    }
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
        inst->sv_valid      = false;
        inst->sv_prev_valid = false;
        inst->sv_frame      = (std::numeric_limits<int>::min)();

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

    if (!compute_optical_flow_locked(ctx, guard, *inst, has_prev, w, h, frame)) return false;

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

    // Separate prev (last committed frame < frame) and curr (this frame) slots so
    // redrawing the same frame ALWAYS reads prev and overwrites curr, never double-advecting.
    const bool redraw  = same_frame && inst->sv_valid && inst->sv_frame == frame;
    const bool do_init = (!has_prev || !inst->sv_valid || p.reset_ref || (redraw && !inst->sv_prev_valid));
    const int  write_i = redraw ? inst->sv_idx : (1 - inst->sv_idx);
    const int  read_i  = 1 - write_i;

    if (do_init) {
        ctx->CopyResource(inst->sv_ref_color.tex.Get(), src_tex);
        ID3D11UnorderedAccessView* init_uavs[2] = { inst->sv_uv[read_i].uav.Get(), inst->sv_conf[read_i].uav.Get() };
        dispatch_cs_locked(ctx, guard, m_cs_smartvector_init.Get(), &cb, sizeof(cb), nullptr, 0, init_uavs, 2, w, h, false);

        ID3D11ShaderResourceView* res_srvs[6] = {
            src_srv, m_shared_flow.srv.Get(), m_shared_flow.srv.Get(),
            inst->sv_uv[read_i].srv.Get(), inst->sv_conf[read_i].srv.Get(), inst->sv_ref_color.srv.Get()
        };
        ID3D11UnorderedAccessView* res_uavs[3] = {
            inst->sv_uv[write_i].uav.Get(), inst->sv_conf[write_i].uav.Get(), dst_uav
        };
        dispatch_cs_locked(ctx, guard, m_cs_smartvector_resolve.Get(), &cb, sizeof(cb), res_srvs, 6, res_uavs, 3, w, h, true);
        inst->sv_idx        = write_i;
        inst->sv_frame      = frame;
        inst->sv_valid      = true;
        inst->sv_prev_valid = false;
        return true;
    }

    ScopedTex bwd_flow = acquire_tex_locked(w, h, flow_texture_format(),    inst->key);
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

    ID3D11ShaderResourceView* adv_srvs[5] = {
        src_srv, m_shared_flow.srv.Get(), bwd_flow->gpu.srv.Get(),
        inst->sv_uv[read_i].srv.Get(), inst->sv_conf[read_i].srv.Get()
    };
    ID3D11UnorderedAccessView* adv_uavs[2] = { adv_uv->gpu.uav.Get(), adv_conf->gpu.uav.Get() };
    dispatch_cs_locked(ctx, guard, m_cs_smartvector_advect.Get(), &cb, sizeof(cb), adv_srvs, 5, adv_uavs, 2, w, h, true);

    ID3D11ShaderResourceView* res_srvs[6] = {
        src_srv, m_shared_flow.srv.Get(), bwd_flow->gpu.srv.Get(),
        adv_uv->gpu.srv.Get(), adv_conf->gpu.srv.Get(), inst->sv_ref_color.srv.Get()
    };
    ID3D11UnorderedAccessView* res_uavs[3] = {
        inst->sv_uv[write_i].uav.Get(), inst->sv_conf[write_i].uav.Get(), dst_uav
    };
    dispatch_cs_locked(ctx, guard, m_cs_smartvector_resolve.Get(), &cb, sizeof(cb), res_srvs, 6, res_uavs, 3, w, h, true);

    inst->sv_idx        = write_i;
    inst->sv_frame      = frame;
    inst->sv_valid      = true;
    inst->sv_prev_valid = true;
    return true;
}

bool CompGpuEngine::run_laplacian_blend_locked(
    ID3D11Device* dev, ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ID3D11Texture2D* src_tex, ID3D11ShaderResourceView* src_srv,
    ID3D11UnorderedAccessView* dst_uav,
    uint64_t inst_key, uint32_t w, uint32_t h, const LaplacianBlendParams& p,
    bool& preserve_input) {

    D3D11_TEXTURE2D_DESC src_desc{};
    src_tex->GetDesc(&src_desc);

    if (p.capture_b) {
        if (inst_key == 0ULL) {
            preserve_input = true;
            return true;
        }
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
        preserve_input = true;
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
        ID3D11ShaderResourceView* srvs[3] = {
            src_srv,
            b_plate_srv ? b_plate_srv : m_dummy_rgba_srv.Get(),
            matte_srv   ? matte_srv.get() : m_dummy_rgba_srv.Get()
        };
        ID3D11UnorderedAccessView* uavs[3] = { gA[0]->gpu.uav.Get(), gB[0]->gpu.uav.Get(), gM[0]->gpu.uav.Get() };
        if (!dispatch_cs_locked(ctx, guard, m_cs_lap_prep_inputs.Get(), &cb, sizeof(cb), srvs, 3, uavs, 3, w, h, true)) {
            return false;
        }
    }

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
        if (!dispatch_cs_locked(ctx, guard, m_cs_lap_reduce_h.Get(), &cbh, sizeof(cbh), s1, 1, u1, 1, sw, sh, true)) {
            return false;
        }

        CBLaplacian cbv{};
        cbv.dst_w = dw; cbv.dst_h = dh; cbv.src_w = sw; cbv.src_h = sh;
        ID3D11ShaderResourceView*  s2[1] = { tmp_h->gpu.srv.Get() };
        ID3D11UnorderedAccessView* u2[1] = { dst_t->gpu.uav.Get() };
        if (!dispatch_cs_locked(ctx, guard, m_cs_lap_reduce_v.Get(), &cbv, sizeof(cbv), s2, 1, u2, 1, dw, dh, true)) {
            return false;
        }
        return true;
    };

    for (int k = 1; k < n_levels; ++k) {
        if (!reduce_level(gA[k - 1], gA[k]) ||
            !reduce_level(gB[k - 1], gB[k]) ||
            !reduce_level(gM[k - 1], gM[k])) {
            return false;
        }
    }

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
        if (!dispatch_cs_locked(ctx, guard, m_cs_lap_blend_band.Get(), &cbb, sizeof(cbb), srvs, 5, uavs, 1, lw[k], lh[k], true)) {
            return false;
        }
    }

    for (int k = 0; k < n_levels; ++k) {
        gA[k].release();
        gB[k].release();
        gM[k].release();
    }

    if (n_levels == 1) {
        // Single-level pyramid (e.g. narrow strip w<8 or h<8): resolve lapOut[0] directly to premultiplied dst_uav.
        CBLaplacian cbr{};
        cbr.dst_w       = lw[0];
        cbr.dst_h       = lh[0];
        cbr.src_w       = lw[0];
        cbr.src_h       = lh[0];
        cbr.is_coarsest = 1u;
        cbr.is_final    = 1u;
        ID3D11ShaderResourceView*  srvs[2] = { lapOut[0]->gpu.srv.Get(), m_dummy_rgba_srv.Get() };
        ID3D11UnorderedAccessView* uavs[1] = { dst_uav };
        return dispatch_cs_locked(ctx, guard, m_cs_lap_reconstruct.Get(), &cbr, sizeof(cbr), srvs, 2, uavs, 1, lw[0], lh[0], true);
    }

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
        cbr.dst_w       = lw[k];
        cbr.dst_h       = lh[k];
        cbr.src_w       = lw[k + 1];
        cbr.src_h       = lh[k + 1];
        cbr.is_coarsest = 0u;
        cbr.is_final    = is_final ? 1u : 0u;

        ID3D11ShaderResourceView*  srvs[2] = { lapOut[k]->gpu.srv.Get(), prev_rec->gpu.srv.Get() };
        ID3D11UnorderedAccessView* uavs[1] = { out_uav };
        if (!dispatch_cs_locked(ctx, guard, m_cs_lap_reconstruct.Get(), &cbr, sizeof(cbr), srvs, 2, uavs, 1, lw[k], lh[k], true)) {
            return false;
        }

        if (!is_final) {
            prev_rec = std::move(cur_rec);
        }
    }

    return true;
}

bool CompGpuEngine::execute_command(
    ID3D11Texture2D* obj_tex, uint64_t instance_key, int frame, double fps, const CompGpuCommand& cmd) {
    if (!g_compkit_enabled.load(std::memory_order_relaxed)) return false;
    if (!obj_tex || cmd.op == CompOp::None) return false;

    ensure_bus_registered();
    const double cpu_t0_us = qpc_now_us();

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

    auto mix64 = [](uint64_t x) noexcept -> uint64_t {
        x += 0x9E3779B97F4A7C15ULL;
        x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
        x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
        return x ^ (x >> 31);
    };
    const uint64_t op_u64    = static_cast<uint64_t>(cmd.op);
    const uint64_t scene_u64 = aul2box_bus::current_render.valid
        ? static_cast<uint64_t>(static_cast<uint32_t>(aul2box_bus::current_render.scene_id))
        : 0ULL;
    const uint64_t ref_bit   = aul2box_bus::current_render.reference ? kReference : 0ULL;

    uint64_t eff_key = 0ULL;
    if (cmd.instance_override != 0ULL) {
        // Never discard op or scene_id when script supplies an explicit instance_id:
        // isolate (scene_id, op, instance_override, reference) while preserving per-op continuity.
        uint64_t h = mix64(cmd.instance_override);
        h = mix64(h ^ (op_u64 * 0xD6E8FEB86659FD93ULL));
        h = mix64(h ^ (scene_u64 * 0xA0761D6478BD642FULL));
        h &= ~(kCreated | kReference);
        if (h == 0ULL) h = 1ULL;
        eff_key = h | ref_bit;
    } else if ((instance_key & kCreated) != 0ULL) {
        eff_key = (instance_key & ~kReference) | ref_bit;
    } else {
        uint64_t h = mix64(instance_key);
        h = mix64(h ^ (op_u64 * 0xD6E8FEB86659FD93ULL));
        h = mix64(h ^ (scene_u64 * 0xA0761D6478BD642FULL));
        h &= ~(kCreated | kReference);
        if (h == 0ULL) h = 1ULL;
        eff_key = h | ref_bit;
    }

    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    if (!ensure_device_locked(dev.Get())) {
        return false;
    }

    if (m_vram_used_bytes > flow_cache_budget_bytes()) {
        evict_lru_to_budget_locked(0ULL, eff_key);
    }

    m_frame_draws              = 0;
    m_frame_readbacks          = 0;
    m_flow_computed_this_frame = false;

    // Canonical PublicSDK RAII State Guard: saves/restores full IA/VS/GS/HS/DS/PS/CS/RS/OM state
    D3D11StateGuard state_guard(ctx.Get());

    if (m_pending_flush.exchange(false, std::memory_order_acq_rel)) {
        state_guard.flush_vram_reclaim();
    }

    const bool timer_started = m_gpu_timer.begin(dev.Get(), ctx.Get());

    aul2box::FrameGraph io(dev.Get(), ctx.Get(), obj_tex, desc, desc.Format);
    ScopedTex src_copy, fallback_dst;
    if (!io.input) src_copy = acquire_tex_locked(desc.Width, desc.Height, desc.Format, eff_key);
    if (!io.output) fallback_dst = acquire_tex_locked(desc.Width, desc.Height, desc.Format, eff_key);
    if ((!io.input && !src_copy) || (!io.output && !fallback_dst)) {
        if (timer_started) m_gpu_timer.end(ctx.Get());
        return false;
    }
    if (src_copy)
        ctx->CopySubresourceRegion(src_copy->gpu.tex.Get(), 0, 0, 0, 0, obj_tex, 0, nullptr);
    auto* src_srv = io.input ? io.input : src_copy->gpu.srv.Get();
    auto* dst_uav = io.output ? io.output : fallback_dst->gpu.uav.Get();
    auto* src_tex = io.input ? io.input_texture() : src_copy->gpu.tex.Get();

    bool ok = false;
    bool preserve_input = false;
    switch (cmd.op) {
        case CompOp::RsmbBlur:
            ok = run_rsmb_locked(ctx.Get(), state_guard, src_tex, src_srv,
                                 dst_uav, eff_key, desc.Width, desc.Height, frame, cmd.rsmb);
            break;
        case CompOp::FlowRetimeMosh:
            ok = run_retime_mosh_locked(ctx.Get(), state_guard, src_tex, src_srv,
                                        dst_uav, eff_key, desc.Width, desc.Height, frame, fps, cmd.retime, preserve_input);
            break;
        case CompOp::SvgfDenoise:
            ok = run_svgf_locked(ctx.Get(), state_guard, src_tex, src_srv,
                                 dst_uav, eff_key, desc.Width, desc.Height, frame, cmd.svgf);
            break;
        case CompOp::PlanarStabilizer:
            ok = run_planar_stabilizer_locked(ctx.Get(), state_guard, src_tex, src_srv,
                                              dst_uav, eff_key, desc.Width, desc.Height, frame, fps, cmd.stab);
            break;
        case CompOp::IbkKeyer:
            ok = run_ibk_keyer_locked(ctx.Get(), state_guard, src_tex, src_srv,
                                      dst_uav, eff_key, desc.Width, desc.Height, cmd.ibk);
            break;
        case CompOp::BezierRoto:
            ok = run_bezier_roto_locked(ctx.Get(), state_guard, src_srv, dst_uav,
                                        desc.Width, desc.Height, frame, cmd.instance_override, cmd.roto);
            break;
        case CompOp::PlanarTrack:
            ok = run_planar_track_locked(ctx.Get(), state_guard, src_tex, src_srv,
                                         dst_uav, eff_key, cmd.instance_override, desc.Width, desc.Height, frame, cmd.planar);
            break;
        case CompOp::OpticalFlares:
            ok = run_optical_flares_locked(ctx.Get(), state_guard, src_srv, dst_uav,
                                           desc.Width, desc.Height, cmd.flare);
            break;
        case CompOp::ZDefocus:
            ok = run_z_defocus_locked(dev.Get(), ctx.Get(), state_guard, src_srv, dst_uav,
                                      desc.Width, desc.Height, frame, cmd.zdefocus);
            break;
        case CompOp::SmartVectorUv:
            ok = run_smartvector_uv_locked(ctx.Get(), state_guard, src_tex, src_srv,
                                           dst_uav, eff_key, desc.Width, desc.Height, frame, cmd.smartvec);
            break;
        case CompOp::LaplacianBlend:
            ok = run_laplacian_blend_locked(dev.Get(), ctx.Get(), state_guard, src_tex, src_srv,
                                            dst_uav, eff_key, desc.Width, desc.Height, cmd.laplacian, preserve_input);
            break;
        default:
            ok = false;
            break;
    }

    if (ok && !preserve_input) io.commit(state_guard, fallback_dst ? fallback_dst->gpu.tex.Get() : nullptr);

    const double gpu_ms = timer_started ? m_gpu_timer.end(ctx.Get()) : m_gpu_timer.poll(ctx.Get());
    m_last_gpu_ms.store(gpu_ms, std::memory_order_relaxed);
    if (m_flow_computed_this_frame) {
        m_last_flow_gpu_ms.store(gpu_ms, std::memory_order_relaxed);
        if (m_has_flow_meta) {
            m_flow_meta.gpu_time_ms = gpu_ms;
        }
    }
    m_last_frame_readbacks.store(m_frame_readbacks, std::memory_order_relaxed);

    if (m_pending_flush.exchange(false, std::memory_order_acq_rel)) {
        state_guard.flush_vram_reclaim();
    }

    const double cpu_us = (std::max)(qpc_now_us() - cpu_t0_us, 0.0);
    aul2box_bus::report_gpu_metrics(
        "CompKit", cpu_us, gpu_ms,
        static_cast<double>(m_vram_used_bytes) / 1024.0,
        m_frame_draws, m_frame_readbacks);

    return ok;
}

} // namespace scomp
