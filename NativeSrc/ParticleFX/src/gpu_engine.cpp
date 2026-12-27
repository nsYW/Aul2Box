#include "gpu_engine.hpp"
#include "../../PublicSDK/d3d11_state_guard.hpp"
#include "../../PublicSDK/aul2box_bus.hpp"

#include "pt_init_dxbc.hpp"
#include "pt_field_cs_dxbc.hpp"
#include "pt_field_hash_dxbc.hpp"
#include "pt_field_contact_dxbc.hpp"
#include "pt_field_advance_dxbc.hpp"
#include "pt_field_vs_dxbc.hpp"
#include "pt_field_ps_dxbc.hpp"
#include "pt_layer_collect_dxbc.hpp"
#include "pt_emit_layer_rgb_dxbc.hpp"
#include "pt_step_dxbc.hpp"
#include "pt_snap_pack_dxbc.hpp"
#include "pt_snap_unpack_dxbc.hpp"
#include "pt_radix_hist_dxbc.hpp"
#include "pt_radix_scan_blk_dxbc.hpp"
#include "pt_radix_scan_spn_dxbc.hpp"
#include "pt_radix_scatter_dxbc.hpp"
#include "pt_draw_vs_dxbc.hpp"
#include "pt_draw_ps_dxbc.hpp"
#include "vol_clouds_half_dxbc.hpp"
#include "vol_clouds_up_dxbc.hpp"
#include "vol_fire_smoke_dxbc.hpp"
#include "vol_fog_rays_dxbc.hpp"
#include "mpm_2d_dxbc.hpp"

namespace volfx {

extern void ensure_bus_registered() noexcept;

using Microsoft::WRL::ComPtr;
using namespace DirectX;

namespace {

struct alignas(16) CBParticleInit {
    uint32_t particle_count;
    uint32_t pow2_count;
    uint32_t emitter_shape;
    uint32_t seed;

    float    emit_radius;
    float    init_speed;
    float    life_sec;
    float    base_size;

    uint32_t src_w;
    uint32_t src_h;
    float    stagger_age;
    float    aspect;

    float    cam_pos_dist[4];
    float    cam_fwd_fov[4];
    float    cam_right_grid[4];
    float    cam_up_grid[4];
};
static_assert(sizeof(CBParticleInit) == 112 && sizeof(CBParticleInit) % 16 == 0);

struct alignas(16) CBParticleStep {
    uint32_t   particle_count;
    uint32_t   depth_source_type;
    uint32_t   emitter_shape;
    uint32_t   seed;

    uint32_t   step_index;
    uint32_t   attractor_type;
    uint32_t   floor_enabled;
    uint32_t   use_obstacle;

    float      dt;
    float      sim_time;
    float      emit_radius;
    float      init_speed;

    float      life_sec;
    float      curl_strength;
    float      curl_freq;
    float      attractor_force;

    float      gravity;
    float      vortex_strength;
    float      drag;
    float      floor_y;

    float      restitution;
    float      aspect;
    float      src_w;
    float      src_h;

    float      cam_pos_dist[4];
    float      cam_fwd_fov[4];
    float      cam_right_near[4];
    float      cam_up_far[4];
    float      depth_params[4];
    XMFLOAT4X4 view_proj;
};
static_assert(sizeof(CBParticleStep) == 240 && sizeof(CBParticleStep) % 16 == 0);

struct alignas(16) CBRadixSort {
    uint32_t count;
    uint32_t num_groups;
    uint32_t total_hist;
    uint32_t bit_shift;
    uint32_t num_scan_blocks;
    uint32_t pad0;
    uint32_t pad1;
    uint32_t pad2;
};
static_assert(sizeof(CBRadixSort) == 32 && sizeof(CBRadixSort) % 16 == 0);

struct alignas(16) CBParticleDraw {
    XMFLOAT4X4 view_proj;
    float      cam_right_size[4];
    float      cam_up_stretch[4];
    float      cam_fwd_hdr[4];
    float      col_start_time[4];
    float      col_end_alpha[4];
    uint32_t   particle_count;
    uint32_t   use_sorted;
    uint32_t   shape_mode;
    uint32_t   blend_mode;
};
static_assert(sizeof(CBParticleDraw) == 160 && sizeof(CBParticleDraw) % 16 == 0);

struct alignas(16) CBVolClouds {
    uint32_t width;
    uint32_t height;
    uint32_t march_steps;
    uint32_t tonemap_mode;

    float    coverage;
    float    density_scale;
    float    cloud_bottom;
    float    cloud_top;

    float    silver_lining;
    float    wind_speed;
    float    sim_time;
    float    exposure_ev;

    float    sun_dir_intensity[4];
    float    sun_color_comp[4];
    float    sky_color_frame[4];
    uint32_t stbn_params[4]; // x=has_stbn, y=frame_idx, z=half_w, w=half_h
    uint32_t source_mode, depth_kind, reserved[2];
};
static_assert(sizeof(CBVolClouds) == 128 && sizeof(CBVolClouds) % 16 == 0);

struct alignas(16) CBVolFireSmoke {
    uint32_t width;
    uint32_t height;
    uint32_t sub_mode;
    uint32_t march_steps;

    float    temp_kelvin;
    float    curl_turb;
    float    density_scale;
    float    emission_boost;

    float    rise_speed;
    float    plume_scale;
    float    smoke_extinct;
    float    sim_time;

    uint32_t tonemap_mode;
    uint32_t composite_src;
    float    frame_index;
    uint32_t has_stbn;
    uint32_t source_mode, depth_kind, reserved[2];
};
static_assert(sizeof(CBVolFireSmoke) == 80 && sizeof(CBVolFireSmoke) % 16 == 0);

struct alignas(16) CBVolFogRays {
    uint32_t width;
    uint32_t height;
    uint32_t march_steps;
    uint32_t depth_source_type;

    float    fog_density;
    float    height_falloff;
    float    godray_intensity;
    float    cone_angle;

    float    light_x;
    float    light_y;
    float    light_z;
    float    sim_time;

    float    light_color_tm[4];
    float    misc_params[4];
    uint32_t stbn_params[4];
};
static_assert(sizeof(CBVolFogRays) == 96 && sizeof(CBVolFogRays) % 16 == 0);

struct alignas(16) CBMpm2D {
    uint32_t particle_count;
    uint32_t material_id;
    uint32_t emitter_shape;
    uint32_t seed;

    uint32_t step_index;
    uint32_t width;
    uint32_t height;
    uint32_t tonemap_mode;

    float    dt_sub;
    float    gravity_x;
    float    gravity_y;
    float    young_e;

    float    poisson_nu;
    float    viscosity;
    float    friction_sin;
    float    hardening;

    float    theta_c;
    float    theta_s;
    float    particle_radius;
    float    hdr_intensity;

    float    col_a_comp[4];
    float    col_b_obs[4];
    float    misc_params[4];

    uint32_t grid_res;
    uint32_t splat_res;
    uint32_t collect_gw;
    uint32_t collect_gh;
    float follow;
    float reserved[3];
};
static_assert(sizeof(CBMpm2D) == 160 && sizeof(CBMpm2D) % 16 == 0);

uint64_t hash_mpm_init_config(const Mpm2DParams& p, uint32_t grid_res) noexcept {
    uint64_t h = 14695981039346656037ULL;
    auto mix_u32 = [&](uint32_t v) {
        h ^= static_cast<uint64_t>(v);
        h *= 1099511628211ULL;
    };
    mix_u32(p.particle_count);
    mix_u32(static_cast<uint32_t>(p.material_id));
    mix_u32(static_cast<uint32_t>(p.emitter_shape));
    mix_u32(p.seed);
    mix_u32(grid_res);
    mix_u32(static_cast<uint32_t>(clamp_f(p.source_follow,0.f,1.f)*10000.f));
    return h;
}

uint64_t hash_particle_init_config(const ParticleParams& p) noexcept {
    uint64_t h = 14695981039346656037ULL;
    auto mix_u32 = [&](uint32_t v) {
        h ^= static_cast<uint64_t>(v);
        h *= 1099511628211ULL;
    };
    auto mix_f = [&](float f) {
        uint32_t u = 0;
        std::memcpy(&u, &f, sizeof(u));
        mix_u32(u);
    };
    mix_u32(p.particle_count);
    mix_u32(static_cast<uint32_t>(p.emitter_shape));
    mix_u32(p.seed);
    mix_f(p.emit_radius);
    mix_f(p.init_speed);
    mix_f(p.life_sec);
    mix_f(p.stagger_age);
    mix_f(p.particle_size);
    return h;
}

struct CameraBasis {
    XMFLOAT3   pos{};
    XMFLOAT3   right{};
    XMFLOAT3   up{};
    XMFLOAT3   fwd{};
    float      dist         = 6.2f;
    float      tan_half_fov = 0.41421356f;
    XMFLOAT4X4 view_proj_t{};
};

CameraBasis build_orbit_camera(
    uint32_t w, uint32_t h,
    float yaw_deg, float pitch_deg, float orbit_speed_deg,
    float dist, float fov_deg, float sim_time) noexcept {

    CameraBasis cb{};
    const float aspect  = static_cast<float>(w) / static_cast<float>((std::max)(h, 1u));
    const float yaw     = (yaw_deg + orbit_speed_deg * sim_time) * kDegToRad;
    const float pitch   = clamp_f(pitch_deg, -85.0f, 85.0f) * kDegToRad;
    const float r       = clamp_f(dist, 0.5f, 80.0f);
    const float fov_rad = clamp_f(fov_deg, 12.0f, 125.0f) * kDegToRad;

    const float cp = std::cos(pitch);
    const float sp = std::sin(pitch);
    const float cy = std::cos(yaw);
    const float sy = std::sin(yaw);

    XMVECTOR eye    = XMVectorSet(r * cp * sy, r * sp, -r * cp * cy, 1.0f);
    XMVECTOR target = XMVectorZero();
    XMVECTOR up_ref = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);

    XMVECTOR fwd   = XMVector3Normalize(XMVectorSubtract(target, eye));
    XMVECTOR right = XMVector3Normalize(XMVector3Cross(fwd, up_ref));
    XMVECTOR up    = XMVector3Normalize(XMVector3Cross(right, fwd));

    XMMATRIX view = XMMatrixLookAtRH(eye, target, up_ref);
    XMMATRIX proj = XMMatrixPerspectiveFovRH(fov_rad, aspect, 0.05f, 200.0f);
    XMMATRIX vp_t = XMMatrixTranspose(XMMatrixMultiply(view, proj));

    XMStoreFloat3(&cb.pos, eye);
    XMStoreFloat3(&cb.right, right);
    XMStoreFloat3(&cb.up, up);
    XMStoreFloat3(&cb.fwd, fwd);
    cb.dist         = r;
    cb.tan_half_fov = std::tan(fov_rad * 0.5f);
    XMStoreFloat4x4(&cb.view_proj_t, vp_t);
    return cb;
}

uint32_t sanitize_mpm_grid_res(uint32_t req) noexcept {
    return (req <= 160u && req > 0u) ? 128u : 256u;
}

}

uint64_t VolGpuEngine::vram_used_bytes() const {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    return m_vram_used_bytes;
}

int VolGpuEngine::active_particle_sims() const {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    return static_cast<int>(m_particle_sims.size() + m_mpm_sims.size());
}

bool VolGpuEngine::has_external_depth_provider() const noexcept {
    auto caps = aul2box_bus::probe_capabilities();
    return caps.has_3d_depth || caps.has_ai_depth;
}

bool VolGpuEngine::get_aov_meta(uint32_t channel_id, Aul2AovMeta* out_meta) const noexcept {
    if (!out_meta || out_meta->struct_size < sizeof(Aul2AovMeta)) return false;
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    if (!m_has_meta || channel_id != aul2box_bus::kAovChannelDepth) {
        // ParticleFX does not publish a depth/flow SRV itself; report valid render telemetry only on base channel 0 when queried with valid meta.
        if (!m_has_meta) return false;
    }
    Aul2AovMeta meta = m_last_meta;
    meta.struct_size = static_cast<uint32_t>(sizeof(Aul2AovMeta));
    meta.gpu_time_ms = m_last_gpu_ms.load(std::memory_order_relaxed);
    // Keep only kAovFlagValid (never advertise Depth/Flow SRV bits ParticleFX does not export)
    meta.flags       = aul2box_bus::kAovFlagValid;
    *out_meta = meta;
    return true;
}

void VolGpuEngine::release_sim(int64_t sim_id) {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    bool removed = false;
    auto it = m_particle_sims.find(sim_id);
    if (it != m_particle_sims.end()) {
        uint64_t b = it->second->vram_bytes + it->second->snap_bytes;
        m_vram_used_bytes = (m_vram_used_bytes >= b) ? (m_vram_used_bytes - b) : 0;
        m_particle_sims.erase(it);
        removed = true;
    }
    auto mit = m_mpm_sims.find(sim_id);
    if (mit != m_mpm_sims.end()) {
        uint64_t b = mit->second->vram_bytes + mit->second->snap_bytes;
        m_vram_used_bytes = (m_vram_used_bytes >= b) ? (m_vram_used_bytes - b) : 0;
        m_mpm_sims.erase(mit);
        removed = true;
    }
    if (removed) {
        m_pending_flush.store(true, std::memory_order_release);
    }
}

void VolGpuEngine::clear_cache() {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    clear_vram_pool_locked();
    m_pending_flush.store(true, std::memory_order_release);
}

uint64_t VolGpuEngine::evict_for_pressure(int pressure_level) {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    if (pressure_level <= aul2box_bus::kPressureOk) return 0ULL;

    uint64_t freed = 0ULL;
    // Always evict idle scratch textures first
    auto sit = m_scratch_pool.begin();
    while (sit != m_scratch_pool.end()) {
        if (!(*sit)->in_use) {
            freed += (*sit)->bytes;
            sit = m_scratch_pool.erase(sit);
        } else {
            ++sit;
        }
    }

    // Evict GPU snapshot rings on Warn or Crit
    for (auto& kv : m_particle_sims) {
        if (!kv.second->snapshots.empty()) {
            freed += kv.second->snap_bytes;
            kv.second->snapshots.clear();
            kv.second->snap_bytes = 0;
        }
    }
    for (auto& kv : m_mpm_sims) {
        if (!kv.second->snapshots.empty()) {
            freed += kv.second->snap_bytes;
            kv.second->snapshots.clear();
            kv.second->snap_bytes = 0;
        }
    }

    if (pressure_level >= aul2box_bus::kPressureCrit) {
        // Hard evict: drop all non-active sims + active-pixel collector buffers
        for (auto it = m_particle_sims.begin(); it != m_particle_sims.end(); ) {
            if (!it->second->in_use) {
                freed += it->second->vram_bytes + it->second->snap_bytes;
                it = m_particle_sims.erase(it);
            } else {
                ++it;
            }
        }
        for (auto it = m_mpm_sims.begin(); it != m_mpm_sims.end(); ) {
            if (!it->second->in_use) {
                freed += it->second->vram_bytes + it->second->snap_bytes;
                it = m_mpm_sims.erase(it);
            } else {
                ++it;
            }
        }
        if (m_emit_collector_bytes > 0ULL) {
            freed += m_emit_collector_bytes;
            m_emit_samples_uav.Reset();
            m_emit_samples_srv.Reset();
            m_emit_samples_buf.Reset();
            m_emit_counter_uav.Reset();
            m_emit_counter_srv.Reset();
            m_emit_counter_buf.Reset();
            m_emit_collector_bytes = 0ULL;
        }
    }

    m_vram_used_bytes = (m_vram_used_bytes >= freed) ? (m_vram_used_bytes - freed) : 0ULL;
    if (freed > 0ULL) {
        m_pending_flush.store(true, std::memory_order_release);
    }
    return freed;
}

void VolGpuEngine::shutdown() {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    release_device_resources_locked();
}

void VolGpuEngine::clear_vram_pool_locked() {
    m_scratch_pool.clear();
    m_particle_sims.clear();
    m_mpm_sims.clear();
    m_emit_samples_uav.Reset();
    m_emit_samples_srv.Reset();
    m_emit_samples_buf.Reset();
    m_emit_counter_uav.Reset();
    m_emit_counter_srv.Reset();
    m_emit_counter_buf.Reset();
    m_emit_collector_bytes = 0ULL;
    m_vram_used_bytes = 0ULL;
}

void VolGpuEngine::release_device_resources_locked() {
    clear_vram_pool_locked();
    m_gpu_timer.reset();

    m_dummy_stbn_srv.Reset();
    m_dummy_stbn_tex.Reset();
    m_dummy_depth_srv.Reset();
    m_dummy_depth_tex.Reset();
    m_dummy_rgba_srv.Reset();
    m_dummy_rgba_tex.Reset();

    m_cs_mpm_resolve.Reset();
    m_cs_mpm_splat.Reset();
    m_cs_mpm_g2p.Reset();
    m_cs_mpm_grid.Reset();
    m_cs_mpm_p2g.Reset();
    m_cs_mpm_init.Reset();
    m_cs_vol_fog_rays.Reset();
    m_cs_vol_fire_smoke.Reset();
    m_cs_vol_clouds_up.Reset();
    m_cs_vol_clouds_half.Reset();
    m_ps_pt_draw.Reset();
    m_vs_pt_draw.Reset();
    m_cs_radix_scatter.Reset();
    m_cs_radix_scan_spn.Reset();
    m_cs_radix_scan_blk.Reset();
    m_cs_radix_hist.Reset();
    m_cs_pt_snap_unpack.Reset();
    m_cs_pt_snap_pack.Reset();
    m_cs_pt_step.Reset();
    m_cs_pt_emit_layer_rgb.Reset();
    m_cs_pt_layer_collect.Reset();
    m_cs_pt_init.Reset();
    m_cs_field.Reset();
    m_cs_hash.Reset(); m_cs_contact.Reset(); m_cs_advance.Reset();
    m_buckets.Reset(); m_impulses.Reset(); m_collision_capacity=0;
    m_layer_depth.Reset(); m_layer_test.Reset(); m_layer_stamp={};
    m_vs_field.Reset();
    m_ps_field.Reset();
    m_cells_srv.Reset();
    m_cells_uav.Reset();

    m_bs_premul_alpha.Reset();
    m_bs_additive_hdr.Reset();
    m_ds_disabled.Reset();
    m_rs_cull_none.Reset();
    m_samp_linear_clamp.Reset();
    m_cb_dynamic.Reset();

    m_device.Reset();
    m_device_ready = false;
}

bool VolGpuEngine::ensure_device_locked(ID3D11Device* dev) {
    if (!dev) return false;

    if (m_device_ready && m_device.Get() == dev && m_cb_dynamic && m_cs_vol_fog_rays && m_ps_pt_draw) {
        if (FAILED(dev->GetDeviceRemovedReason())) {
            log_warn(L"ParticleFX detected D3D11 device removal; releasing GPU pool");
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

    {
        D3D11_BUFFER_DESC cbd{};
        cbd.ByteWidth      = kDynamicCbBytes;
        cbd.Usage          = D3D11_USAGE_DYNAMIC;
        cbd.BindFlags      = D3D11_BIND_CONSTANT_BUFFER;
        cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(dev->CreateBuffer(&cbd, nullptr, m_cb_dynamic.GetAddressOf()))) {
            release_device_resources_locked();
            return false;
        }
    }

    {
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
    }

    {
        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode        = D3D11_FILL_SOLID;
        rd.CullMode        = D3D11_CULL_NONE;
        rd.DepthClipEnable = TRUE;
        if (FAILED(dev->CreateRasterizerState(&rd, m_rs_cull_none.GetAddressOf()))) {
            release_device_resources_locked();
            return false;
        }
    }

    {
        D3D11_DEPTH_STENCIL_DESC dsd{};
        dsd.DepthEnable    = FALSE;
        dsd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
        dsd.DepthFunc      = D3D11_COMPARISON_ALWAYS;
        dsd.StencilEnable  = FALSE;
        if (FAILED(dev->CreateDepthStencilState(&dsd, m_ds_disabled.GetAddressOf()))) {
            release_device_resources_locked();
            return false;
        }
    }

    {
        D3D11_BLEND_DESC bd{};
        bd.RenderTarget[0].BlendEnable           = TRUE;
        bd.RenderTarget[0].SrcBlend              = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlend             = D3D11_BLEND_ONE;
        bd.RenderTarget[0].BlendOp               = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].SrcBlendAlpha         = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlendAlpha        = D3D11_BLEND_INV_SRC_ALPHA;
        bd.RenderTarget[0].BlendOpAlpha          = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        if (FAILED(dev->CreateBlendState(&bd, m_bs_additive_hdr.GetAddressOf()))) {
            release_device_resources_locked();
            return false;
        }

        bd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        if (FAILED(dev->CreateBlendState(&bd, m_bs_premul_alpha.GetAddressOf()))) {
            release_device_resources_locked();
            return false;
        }
    }

    {
        D3D11_TEXTURE2D_DESC td{};
        td.Width              = 1;
        td.Height             = 1;
        td.MipLevels          = 1;
        td.ArraySize          = 1;
        td.Format             = DXGI_FORMAT_R32G32B32A32_FLOAT;
        td.SampleDesc.Count   = 1;
        td.Usage              = D3D11_USAGE_IMMUTABLE;
        td.BindFlags          = D3D11_BIND_SHADER_RESOURCE;
        const float zero4[4]  = { 0.0f, 0.0f, 0.0f, 0.0f };
        D3D11_SUBRESOURCE_DATA init{ zero4, sizeof(zero4), 0 };
        if (FAILED(dev->CreateTexture2D(&td, &init, m_dummy_rgba_tex.GetAddressOf())) ||
            FAILED(dev->CreateShaderResourceView(m_dummy_rgba_tex.Get(), nullptr, m_dummy_rgba_srv.GetAddressOf()))) {
            release_device_resources_locked();
            return false;
        }

        td.Format = DXGI_FORMAT_R32_FLOAT;
        const float one1 = 1.0f;
        D3D11_SUBRESOURCE_DATA init_d{ &one1, sizeof(one1), 0 };
        if (FAILED(dev->CreateTexture2D(&td, &init_d, m_dummy_depth_tex.GetAddressOf())) ||
            FAILED(dev->CreateShaderResourceView(m_dummy_depth_tex.Get(), nullptr, m_dummy_depth_srv.GetAddressOf()))) {
            release_device_resources_locked();
            return false;
        }

        D3D11_TEXTURE3D_DESC td3{};
        td3.Width     = 1;
        td3.Height    = 1;
        td3.Depth     = 1;
        td3.MipLevels = 1;
        td3.Format    = DXGI_FORMAT_R8_UNORM;
        td3.Usage     = D3D11_USAGE_IMMUTABLE;
        td3.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        const uint8_t half_byte = 128u;
        D3D11_SUBRESOURCE_DATA init_s{ &half_byte, 1u, 1u };
        if (FAILED(dev->CreateTexture3D(&td3, &init_s, m_dummy_stbn_tex.GetAddressOf())) ||
            FAILED(dev->CreateShaderResourceView(m_dummy_stbn_tex.Get(), nullptr, m_dummy_stbn_srv.GetAddressOf()))) {
            release_device_resources_locked();
            return false;
        }
    }

    auto make_cs = [&](const unsigned char* bc, size_t sz, ComPtr<ID3D11ComputeShader>& out) -> bool {
        return SUCCEEDED(dev->CreateComputeShader(bc, sz, nullptr, out.GetAddressOf()));
    };

    bool ok =
        make_cs(g_pt_field_hash_dxbc, sizeof(g_pt_field_hash_dxbc), m_cs_hash) &&
        make_cs(g_pt_field_contact_dxbc, sizeof(g_pt_field_contact_dxbc), m_cs_contact) &&
        make_cs(g_pt_field_advance_dxbc, sizeof(g_pt_field_advance_dxbc), m_cs_advance) &&
        make_cs(g_pt_field_cs_dxbc, sizeof(g_pt_field_cs_dxbc), m_cs_field) &&
        SUCCEEDED(dev->CreateVertexShader(g_pt_field_vs_dxbc, sizeof(g_pt_field_vs_dxbc), nullptr, m_vs_field.GetAddressOf())) &&
        SUCCEEDED(dev->CreatePixelShader(g_pt_field_ps_dxbc, sizeof(g_pt_field_ps_dxbc), nullptr, m_ps_field.GetAddressOf())) &&
        make_cs(g_pt_init_cs_dxbc,           sizeof(g_pt_init_cs_dxbc),           m_cs_pt_init) &&
        make_cs(g_pt_layer_collect_cs_dxbc,  sizeof(g_pt_layer_collect_cs_dxbc),  m_cs_pt_layer_collect) &&
        make_cs(g_pt_emit_layer_rgb_cs_dxbc, sizeof(g_pt_emit_layer_rgb_cs_dxbc), m_cs_pt_emit_layer_rgb) &&
        make_cs(g_pt_step_cs_dxbc,           sizeof(g_pt_step_cs_dxbc),           m_cs_pt_step) &&
        make_cs(g_pt_snap_pack_cs_dxbc,      sizeof(g_pt_snap_pack_cs_dxbc),      m_cs_pt_snap_pack) &&
        make_cs(g_pt_snap_unpack_cs_dxbc,    sizeof(g_pt_snap_unpack_cs_dxbc),    m_cs_pt_snap_unpack) &&
        make_cs(g_pt_radix_hist_cs_dxbc,     sizeof(g_pt_radix_hist_cs_dxbc),     m_cs_radix_hist) &&
        make_cs(g_pt_radix_scan_blk_cs_dxbc, sizeof(g_pt_radix_scan_blk_cs_dxbc), m_cs_radix_scan_blk) &&
        make_cs(g_pt_radix_scan_spn_cs_dxbc, sizeof(g_pt_radix_scan_spn_cs_dxbc), m_cs_radix_scan_spn) &&
        make_cs(g_pt_radix_scatter_cs_dxbc,  sizeof(g_pt_radix_scatter_cs_dxbc),  m_cs_radix_scatter) &&
        SUCCEEDED(dev->CreateVertexShader(g_pt_draw_vs_dxbc, sizeof(g_pt_draw_vs_dxbc), nullptr, m_vs_pt_draw.GetAddressOf())) &&
        SUCCEEDED(dev->CreatePixelShader(g_pt_draw_ps_dxbc,  sizeof(g_pt_draw_ps_dxbc),  nullptr, m_ps_pt_draw.GetAddressOf())) &&
        make_cs(g_vol_clouds_half_cs_dxbc,   sizeof(g_vol_clouds_half_cs_dxbc),   m_cs_vol_clouds_half) &&
        make_cs(g_vol_clouds_up_cs_dxbc,     sizeof(g_vol_clouds_up_cs_dxbc),     m_cs_vol_clouds_up) &&
        make_cs(g_vol_fire_smoke_cs_dxbc,    sizeof(g_vol_fire_smoke_cs_dxbc),    m_cs_vol_fire_smoke) &&
        make_cs(g_vol_fog_rays_cs_dxbc,      sizeof(g_vol_fog_rays_cs_dxbc),      m_cs_vol_fog_rays) &&
        make_cs(g_mpm_2d_init_cs_dxbc,       sizeof(g_mpm_2d_init_cs_dxbc),       m_cs_mpm_init) &&
        make_cs(g_mpm_2d_p2g_cs_dxbc,        sizeof(g_mpm_2d_p2g_cs_dxbc),        m_cs_mpm_p2g) &&
        make_cs(g_mpm_2d_grid_cs_dxbc,       sizeof(g_mpm_2d_grid_cs_dxbc),       m_cs_mpm_grid) &&
        make_cs(g_mpm_2d_g2p_cs_dxbc,        sizeof(g_mpm_2d_g2p_cs_dxbc),        m_cs_mpm_g2p) &&
        make_cs(g_mpm_2d_splat_cs_dxbc,      sizeof(g_mpm_2d_splat_cs_dxbc),      m_cs_mpm_splat) &&
        make_cs(g_mpm_2d_resolve_cs_dxbc,    sizeof(g_mpm_2d_resolve_cs_dxbc),    m_cs_mpm_resolve);

    if (!ok) {
        log_error(L"ParticleFX failed to create one or more precompiled DXBC shaders");
        release_device_resources_locked();
        return false;
    }

    m_device_ready = true;
    return true;
}

bool VolGpuEngine::ensure_emit_collector_locked() {
    if (m_emit_samples_buf && m_emit_samples_srv && m_emit_samples_uav &&
        m_emit_counter_buf && m_emit_counter_srv && m_emit_counter_uav) {
        return true;
    }

    const uint64_t sample_bytes = static_cast<uint64_t>(kMaxEmitSamples) * kEmitSampleBytes;
    constexpr UINT words = 1 + 512; // total followed by one count per sample row
    constexpr uint64_t cnt_bytes = words * sizeof(uint32_t);
    const uint64_t total_b      = sample_bytes + cnt_bytes;
    evict_vram_to_budget_locked(total_b);

    {
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth           = static_cast<UINT>(sample_bytes);
        bd.Usage               = D3D11_USAGE_DEFAULT;
        bd.BindFlags           = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
        bd.MiscFlags           = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        bd.StructureByteStride = kEmitSampleBytes;

        D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
        srvd.Format              = DXGI_FORMAT_UNKNOWN;
        srvd.ViewDimension       = D3D11_SRV_DIMENSION_BUFFER;
        srvd.Buffer.FirstElement = 0;
        srvd.Buffer.NumElements  = kMaxEmitSamples;

        D3D11_UNORDERED_ACCESS_VIEW_DESC uavd{};
        uavd.Format              = DXGI_FORMAT_UNKNOWN;
        uavd.ViewDimension       = D3D11_UAV_DIMENSION_BUFFER;
        uavd.Buffer.FirstElement = 0;
        uavd.Buffer.NumElements  = kMaxEmitSamples;

        if (FAILED(m_device->CreateBuffer(&bd, nullptr, m_emit_samples_buf.GetAddressOf())) ||
            FAILED(m_device->CreateShaderResourceView(m_emit_samples_buf.Get(), &srvd, m_emit_samples_srv.GetAddressOf())) ||
            FAILED(m_device->CreateUnorderedAccessView(m_emit_samples_buf.Get(), &uavd, m_emit_samples_uav.GetAddressOf()))) {
            m_emit_samples_uav.Reset();
            m_emit_samples_srv.Reset();
            m_emit_samples_buf.Reset();
            return false;
        }
    }

    {
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = static_cast<UINT>(cnt_bytes);
        bd.Usage     = D3D11_USAGE_DEFAULT;
        bd.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
        bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;

        D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
        srvd.Format                = DXGI_FORMAT_R32_TYPELESS;
        srvd.ViewDimension         = D3D11_SRV_DIMENSION_BUFFEREX;
        srvd.BufferEx.FirstElement = 0;
        srvd.BufferEx.NumElements  = words;
        srvd.BufferEx.Flags        = D3D11_BUFFEREX_SRV_FLAG_RAW;

        D3D11_UNORDERED_ACCESS_VIEW_DESC uavd{};
        uavd.Format              = DXGI_FORMAT_R32_TYPELESS;
        uavd.ViewDimension       = D3D11_UAV_DIMENSION_BUFFER;
        uavd.Buffer.FirstElement = 0;
        uavd.Buffer.NumElements  = words;
        uavd.Buffer.Flags        = D3D11_BUFFER_UAV_FLAG_RAW;

        if (FAILED(m_device->CreateBuffer(&bd, nullptr, m_emit_counter_buf.GetAddressOf())) ||
            FAILED(m_device->CreateShaderResourceView(m_emit_counter_buf.Get(), &srvd, m_emit_counter_srv.GetAddressOf())) ||
            FAILED(m_device->CreateUnorderedAccessView(m_emit_counter_buf.Get(), &uavd, m_emit_counter_uav.GetAddressOf()))) {
            m_emit_samples_uav.Reset();
            m_emit_samples_srv.Reset();
            m_emit_samples_buf.Reset();
            m_emit_counter_uav.Reset();
            m_emit_counter_srv.Reset();
            m_emit_counter_buf.Reset();
            return false;
        }
    }

    m_emit_collector_bytes = total_b;
    m_vram_used_bytes     += total_b;
    return true;
}

bool VolGpuEngine::collect_layer_pixels_locked(
    ID3D11DeviceContext* ctx,
    D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv,
    uint32_t src_w, uint32_t src_h,
    uint32_t& out_gw, uint32_t& out_gh) {

    out_gw = (std::min)(src_w, 512u);
    out_gh = (std::min)(src_h, 512u);
    if (!ensure_emit_collector_locked() || !src_srv || out_gw == 0u || out_gh == 0u) return false;

    const UINT zeros[4] = { 0u, 0u, 0u, 0u };
    guard.unbind_compute_io();
    ctx->ClearUnorderedAccessViewUint(m_emit_counter_uav.Get(), zeros);

    CBParticleInit cb{};
    cb.src_w             = src_w;
    cb.src_h             = src_h;
    cb.cam_right_grid[3] = static_cast<float>(out_gw);
    cb.cam_up_grid[3]    = static_cast<float>(out_gh);
    if (!update_cb_locked(ctx, &cb, sizeof(cb))) return false;

    ID3D11Buffer* cb0 = m_cb_dynamic.Get();
    ID3D11SamplerState* samp0 = m_samp_linear_clamp.Get();
    ID3D11UnorderedAccessView* uavs[4] = {
        nullptr, nullptr, m_emit_samples_uav.Get(), m_emit_counter_uav.Get()
    };

    ctx->CSSetShader(m_cs_pt_layer_collect.Get(), nullptr, 0);
    ctx->CSSetConstantBuffers(0, 1, &cb0);
    ctx->CSSetSamplers(0, 1, &samp0);
    ctx->CSSetShaderResources(0, 1, &src_srv);
    ctx->CSSetUnorderedAccessViews(0, 4, uavs, nullptr);
    ctx->Dispatch(1, out_gh, 1); // Count live pixels by row.
    cb.particle_count = 1; // Select the stable scatter pass with the same inputs.
    if (!update_cb_locked(ctx, &cb, sizeof(cb))) {
        guard.unbind_compute_io();
        return false;
    }
    ctx->Dispatch(1, out_gh, 1);
    guard.unbind_compute_io();
    return true;

}

void VolGpuEngine::evict_vram_to_budget_locked(uint64_t incoming_bytes) {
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

        // Next evict oldest GPU snapshot from any sim
        bool evicted_snap = false;
        for (auto& kv : m_particle_sims) {
            if (!kv.second->snapshots.empty()) {
                uint64_t sb = kv.second->snapshots.front().bytes;
                kv.second->snap_bytes = (kv.second->snap_bytes >= sb) ? (kv.second->snap_bytes - sb) : 0;
                kv.second->snapshots.erase(kv.second->snapshots.begin());
                m_vram_used_bytes = (m_vram_used_bytes >= sb) ? (m_vram_used_bytes - sb) : 0;
                evicted_snap = true;
                break;
            }
        }
        if (evicted_snap) continue;

        if (!m_particle_sims.empty()) {
            auto oldest_it = m_particle_sims.end();
            for (auto it = m_particle_sims.begin(); it != m_particle_sims.end(); ++it) {
                if (it->second->in_use) continue;
                if (oldest_it == m_particle_sims.end() || it->second->last_tick < oldest_it->second->last_tick) {
                    oldest_it = it;
                }
            }
            if (oldest_it != m_particle_sims.end()) {
                uint64_t b = oldest_it->second->vram_bytes + oldest_it->second->snap_bytes;
                m_vram_used_bytes = (m_vram_used_bytes >= b) ? (m_vram_used_bytes - b) : 0;
                m_particle_sims.erase(oldest_it);
                continue;
            }
        }

        if (!m_mpm_sims.empty()) {
            auto oldest_m = m_mpm_sims.end();
            for (auto it = m_mpm_sims.begin(); it != m_mpm_sims.end(); ++it) {
                if (it->second->in_use) continue;
                if (oldest_m == m_mpm_sims.end() || it->second->last_tick < oldest_m->second->last_tick) {
                    oldest_m = it;
                }
            }
            if (oldest_m != m_mpm_sims.end()) {
                uint64_t b = oldest_m->second->vram_bytes + oldest_m->second->snap_bytes;
                m_vram_used_bytes = (m_vram_used_bytes >= b) ? (m_vram_used_bytes - b) : 0;
                m_mpm_sims.erase(oldest_m);
                continue;
            }
        }

        break;
    }
}

VolGpuEngine::ScopedTex VolGpuEngine::acquire_tex_locked(uint32_t w, uint32_t h, DXGI_FORMAT fmt) {
    ++m_tick;
    for (auto& pt : m_scratch_pool) {
        if (!pt->in_use && pt->width == w && pt->height == h && pt->format == fmt) {
            pt->in_use = true;
            pt->last_tick = m_tick;
            return ScopedTex(pt.get());
        }
    }

    uint64_t pixels = 0;
    uint64_t bytes = 0;
    if (!checked_mul_u64(w, h, pixels) || pixels > kMaxTexturePixels) return ScopedTex{};
    if (!checked_mul_u64(pixels, bytes_per_pixel(fmt), bytes)) return ScopedTex{};

    evict_vram_to_budget_locked(bytes);

    auto pt = std::make_unique<PoolTexture>();
    D3D11_TEXTURE2D_DESC td{};
    td.Width              = w;
    td.Height             = h;
    td.MipLevels          = 1;
    td.ArraySize          = 1;
    td.Format             = fmt;
    td.SampleDesc.Count   = 1;
    td.Usage              = D3D11_USAGE_DEFAULT;
    td.BindFlags          = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_RENDER_TARGET;

    if (FAILED(m_device->CreateTexture2D(&td, nullptr, pt->tex.GetAddressOf())) ||
        FAILED(m_device->CreateShaderResourceView(pt->tex.Get(), nullptr, pt->srv.GetAddressOf())) ||
        FAILED(m_device->CreateUnorderedAccessView(pt->tex.Get(), nullptr, pt->uav.GetAddressOf())) ||
        FAILED(m_device->CreateRenderTargetView(pt->tex.Get(), nullptr, pt->rtv.GetAddressOf()))) {
        return ScopedTex{};
    }

    pt->width     = w;
    pt->height    = h;
    pt->format    = fmt;
    pt->bytes     = bytes;
    pt->last_tick = m_tick;
    pt->in_use    = true;

    m_vram_used_bytes += bytes;
    PoolTexture* raw = pt.get();
    m_scratch_pool.push_back(std::move(pt));
    return ScopedTex(raw);
}

bool VolGpuEngine::update_cb_locked(ID3D11DeviceContext* ctx, const void* data, size_t bytes) {
    if (!ctx || !m_cb_dynamic || !data || bytes == 0 || bytes > kDynamicCbBytes) return false;
    D3D11_MAPPED_SUBRESOURCE map{};
    if (FAILED(ctx->Map(m_cb_dynamic.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) return false;
    std::memcpy(map.pData, data, bytes);
    ctx->Unmap(m_cb_dynamic.Get(), 0);
    return true;
}

VolGpuEngine::ParticleSimState* VolGpuEngine::get_or_create_sim_locked(int64_t sim_id, uint32_t count) {
    ++m_tick;
    auto it = m_particle_sims.find(sim_id);
    if (it != m_particle_sims.end()) {
        auto* s = it->second.get();
        if (s->particle_count == count && s->pt_buf && s->sort_buf[0]) {
            s->last_tick = m_tick;
            return s;
        }
        uint64_t old_b = s->vram_bytes + s->snap_bytes;
        m_vram_used_bytes = (m_vram_used_bytes >= old_b) ? (m_vram_used_bytes - old_b) : 0;
        m_particle_sims.erase(it);
    }

    while (m_particle_sims.size() >= kMaxParticleSims) {
        auto oldest_it = m_particle_sims.end();
        for (auto j = m_particle_sims.begin(); j != m_particle_sims.end(); ++j) {
            if (j->second->in_use) continue;
            if (oldest_it == m_particle_sims.end() || j->second->last_tick < oldest_it->second->last_tick) {
                oldest_it = j;
            }
        }
        if (oldest_it == m_particle_sims.end()) break;
        uint64_t b = oldest_it->second->vram_bytes + oldest_it->second->snap_bytes;
        m_vram_used_bytes = (m_vram_used_bytes >= b) ? (m_vram_used_bytes - b) : 0;
        m_particle_sims.erase(oldest_it);
    }

    const uint64_t pt_bytes   = static_cast<uint64_t>(count) * kGpuParticleBytes;
    const uint64_t sort_bytes = static_cast<uint64_t>(count) * kSortEntryBytes;
    const uint64_t total_b    = pt_bytes + sort_bytes;

    evict_vram_to_budget_locked(total_b);

    auto sim = std::make_unique<ParticleSimState>();
    sim->sim_id         = sim_id;
    sim->particle_count = count;
    sim->vram_bytes     = total_b;
    sim->last_tick      = m_tick;
    sim->last_frame     = -1;

    {
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth           = static_cast<UINT>(pt_bytes);
        bd.Usage               = D3D11_USAGE_DEFAULT;
        bd.BindFlags           = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
        bd.MiscFlags           = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        bd.StructureByteStride = kGpuParticleBytes;

        D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
        srvd.Format              = DXGI_FORMAT_UNKNOWN;
        srvd.ViewDimension       = D3D11_SRV_DIMENSION_BUFFER;
        srvd.Buffer.FirstElement = 0;
        srvd.Buffer.NumElements  = count;

        D3D11_UNORDERED_ACCESS_VIEW_DESC uavd{};
        uavd.Format              = DXGI_FORMAT_UNKNOWN;
        uavd.ViewDimension       = D3D11_UAV_DIMENSION_BUFFER;
        uavd.Buffer.FirstElement = 0;
        uavd.Buffer.NumElements  = count;

        if (FAILED(m_device->CreateBuffer(&bd, nullptr, sim->pt_buf.GetAddressOf())) ||
            FAILED(m_device->CreateShaderResourceView(sim->pt_buf.Get(), &srvd, sim->pt_srv.GetAddressOf())) ||
            FAILED(m_device->CreateUnorderedAccessView(sim->pt_buf.Get(), &uavd, sim->pt_uav.GetAddressOf()))) {
            return nullptr;
        }
    }

    {
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth           = static_cast<UINT>(sort_bytes);
        bd.Usage               = D3D11_USAGE_DEFAULT;
        bd.BindFlags           = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
        bd.MiscFlags           = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        bd.StructureByteStride = kSortEntryBytes;

        D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
        srvd.Format              = DXGI_FORMAT_UNKNOWN;
        srvd.ViewDimension       = D3D11_SRV_DIMENSION_BUFFER;
        srvd.Buffer.FirstElement = 0;
        srvd.Buffer.NumElements  = count;

        D3D11_UNORDERED_ACCESS_VIEW_DESC uavd{};
        uavd.Format              = DXGI_FORMAT_UNKNOWN;
        uavd.ViewDimension       = D3D11_UAV_DIMENSION_BUFFER;
        uavd.Buffer.FirstElement = 0;
        uavd.Buffer.NumElements  = count;

        if (FAILED(m_device->CreateBuffer(&bd, nullptr, sim->sort_buf[0].GetAddressOf())) ||
            FAILED(m_device->CreateShaderResourceView(sim->sort_buf[0].Get(), &srvd, sim->sort_srv[0].GetAddressOf())) ||
            FAILED(m_device->CreateUnorderedAccessView(sim->sort_buf[0].Get(), &uavd, sim->sort_uav[0].GetAddressOf()))) {
            return nullptr;
        }
    }

    m_vram_used_bytes += total_b;
    ParticleSimState* raw = sim.get();
    m_particle_sims.emplace(sim_id, std::move(sim));
    return raw;
}

bool VolGpuEngine::ensure_radix_buffers_locked(ParticleSimState& sim) {
    if (sim.radix_ready && sim.sort_buf[1] && sim.radix_hist_buf && sim.radix_blk_buf) {
        return true;
    }

    const uint32_t count           = sim.particle_count;
    const uint32_t num_groups      = div_ceil_u32(count, 256u);
    const uint32_t total_hist      = num_groups * 16u;
    const uint32_t num_scan_blocks = div_ceil_u32(total_hist, 256u);

    const uint64_t sort1_bytes = static_cast<uint64_t>(count) * kSortEntryBytes;
    const uint64_t hist_bytes  = static_cast<uint64_t>(total_hist) * 4ULL;
    const uint64_t blk_bytes   = static_cast<uint64_t>((std::max)(num_scan_blocks, 1u)) * 4ULL;
    const uint64_t add_bytes   = sort1_bytes + hist_bytes + blk_bytes;

    evict_vram_to_budget_locked(add_bytes);

    auto make_struct_buf = [&](uint32_t elems, uint32_t stride,
                               ComPtr<ID3D11Buffer>& buf,
                               ComPtr<ID3D11ShaderResourceView>& srv,
                               ComPtr<ID3D11UnorderedAccessView>& uav) -> bool {
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth           = elems * stride;
        bd.Usage               = D3D11_USAGE_DEFAULT;
        bd.BindFlags           = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
        bd.MiscFlags           = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        bd.StructureByteStride = stride;

        D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
        srvd.Format              = DXGI_FORMAT_UNKNOWN;
        srvd.ViewDimension       = D3D11_SRV_DIMENSION_BUFFER;
        srvd.Buffer.FirstElement = 0;
        srvd.Buffer.NumElements  = elems;

        D3D11_UNORDERED_ACCESS_VIEW_DESC uavd{};
        uavd.Format              = DXGI_FORMAT_UNKNOWN;
        uavd.ViewDimension       = D3D11_UAV_DIMENSION_BUFFER;
        uavd.Buffer.FirstElement = 0;
        uavd.Buffer.NumElements  = elems;

        return SUCCEEDED(m_device->CreateBuffer(&bd, nullptr, buf.GetAddressOf())) &&
               SUCCEEDED(m_device->CreateShaderResourceView(buf.Get(), &srvd, srv.GetAddressOf())) &&
               SUCCEEDED(m_device->CreateUnorderedAccessView(buf.Get(), &uavd, uav.GetAddressOf()));
    };

    if (!make_struct_buf(count, kSortEntryBytes, sim.sort_buf[1], sim.sort_srv[1], sim.sort_uav[1]) ||
        !make_struct_buf(total_hist, 4u, sim.radix_hist_buf, sim.radix_hist_srv, sim.radix_hist_uav) ||
        !make_struct_buf((std::max)(num_scan_blocks, 1u), 4u, sim.radix_blk_buf, sim.radix_blk_srv, sim.radix_blk_uav)) {
        sim.sort_uav[1].Reset(); sim.sort_srv[1].Reset(); sim.sort_buf[1].Reset();
        sim.radix_hist_uav.Reset(); sim.radix_hist_srv.Reset(); sim.radix_hist_buf.Reset();
        sim.radix_blk_uav.Reset(); sim.radix_blk_srv.Reset(); sim.radix_blk_buf.Reset();
        return false;
    }

    sim.radix_ready    = true;
    sim.vram_bytes    += add_bytes;
    m_vram_used_bytes += add_bytes;
    return true;
}

void VolGpuEngine::save_sim_snapshot_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ParticleSimState& sim, int frame,
    const void* step_cb, size_t step_cb_bytes) {
    if (frame <= 0 || sim.particle_count > ParticleSimState::kMaxSnapCount) return;

    const uint64_t snap_bytes = static_cast<uint64_t>(sim.particle_count) * kPackedSnapBytes;
    if (snap_bytes > ParticleSimState::kMaxSnapBudgetB) return;

    for (const auto& sn : sim.snapshots) {
        if (sn.frame == frame) return;
    }

    // Recycle oldest slot if ring is full or over VRAM snapshot budget
    GpuSnapshotSlot slot{};
    if (!sim.snapshots.empty() &&
        (sim.snapshots.size() >= ParticleSimState::kMaxSnapshots ||
         sim.snap_bytes + snap_bytes > ParticleSimState::kMaxSnapBudgetB)) {
        slot = std::move(sim.snapshots.front());
        sim.snapshots.erase(sim.snapshots.begin());
        if (slot.bytes != snap_bytes) {
            sim.snap_bytes    = (sim.snap_bytes >= slot.bytes) ? (sim.snap_bytes - slot.bytes) : 0;
            m_vram_used_bytes = (m_vram_used_bytes >= slot.bytes) ? (m_vram_used_bytes - slot.bytes) : 0;
            slot = GpuSnapshotSlot{};
        }
    }

    if (!slot.buf) {
        evict_vram_to_budget_locked(snap_bytes);

        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth           = static_cast<UINT>(snap_bytes);
        bd.Usage               = D3D11_USAGE_DEFAULT;
        bd.BindFlags           = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
        bd.MiscFlags           = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        bd.StructureByteStride = kPackedSnapBytes;

        D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
        srvd.Format              = DXGI_FORMAT_UNKNOWN;
        srvd.ViewDimension       = D3D11_SRV_DIMENSION_BUFFER;
        srvd.Buffer.FirstElement = 0;
        srvd.Buffer.NumElements  = sim.particle_count;

        D3D11_UNORDERED_ACCESS_VIEW_DESC uavd{};
        uavd.Format              = DXGI_FORMAT_UNKNOWN;
        uavd.ViewDimension       = D3D11_UAV_DIMENSION_BUFFER;
        uavd.Buffer.FirstElement = 0;
        uavd.Buffer.NumElements  = sim.particle_count;

        if (FAILED(m_device->CreateBuffer(&bd, nullptr, slot.buf.GetAddressOf())) ||
            FAILED(m_device->CreateShaderResourceView(slot.buf.Get(), &srvd, slot.srv.GetAddressOf())) ||
            FAILED(m_device->CreateUnorderedAccessView(slot.buf.Get(), &uavd, slot.uav.GetAddressOf()))) {
            return;
        }
        slot.bytes         = snap_bytes;
        sim.snap_bytes    += snap_bytes;
        m_vram_used_bytes += snap_bytes;
    }

    // Zero-stall GPU-to-GPU compressed FP16 attribute + FP32 kinematic snapshot packing!
    guard.unbind_compute_io();
    if (!update_cb_locked(ctx, step_cb, step_cb_bytes)) return;
    ID3D11Buffer* cb0 = m_cb_dynamic.Get();
    ID3D11UnorderedAccessView* uavs[3] = { sim.pt_uav.Get(), nullptr, slot.uav.Get() };
    ctx->CSSetShader(m_cs_pt_snap_pack.Get(), nullptr, 0);
    ctx->CSSetConstantBuffers(0, 1, &cb0);
    ctx->CSSetUnorderedAccessViews(0, 3, uavs, nullptr);
    ctx->Dispatch(div_ceil_u32(sim.particle_count, 256u), 1u, 1u);
    guard.unbind_compute_io();

    slot.frame = frame;
    sim.snapshots.push_back(std::move(slot));
}

bool VolGpuEngine::restore_nearest_snapshot_locked(
    ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ParticleSimState& sim, int target_frame,
    const void* step_cb, size_t step_cb_bytes) {
    const GpuSnapshotSlot* best = nullptr;
    for (const auto& sn : sim.snapshots) {
        if (sn.frame <= target_frame && (!best || sn.frame > best->frame)) {
            best = &sn;
        }
    }
    if (!best || !best->srv || best->bytes != static_cast<uint64_t>(sim.particle_count) * kPackedSnapBytes) {
        return false;
    }

    guard.unbind_compute_io();
    if (!update_cb_locked(ctx, step_cb, step_cb_bytes)) return false;
    ID3D11Buffer* cb0 = m_cb_dynamic.Get();
    ID3D11ShaderResourceView* srvs[5] = { nullptr, nullptr, nullptr, nullptr, best->srv.Get() };
    ID3D11UnorderedAccessView* uavs[2] = { sim.pt_uav.Get(), sim.sort_uav[0].Get() };
    ctx->CSSetShader(m_cs_pt_snap_unpack.Get(), nullptr, 0);
    ctx->CSSetConstantBuffers(0, 1, &cb0);
    ctx->CSSetShaderResources(0, 5, srvs);
    ctx->CSSetUnorderedAccessViews(0, 2, uavs, nullptr);
    ctx->Dispatch(div_ceil_u32(sim.particle_count, 256u), 1u, 1u);
    guard.unbind_compute_io();

    sim.last_frame = best->frame;
    return true;
}

bool VolGpuEngine::run_radix_sort_locked(
    ID3D11DeviceContext* ctx,
    D3D11StateGuard& guard,
    ParticleSimState& sim,
    int& out_draws) {
    if (sim.particle_count < 2u) return true;
    if (!ensure_radix_buffers_locked(sim)) return false;

    const uint32_t count           = sim.particle_count;
    const uint32_t num_groups      = div_ceil_u32(count, 256u);
    const uint32_t total_hist      = num_groups * 16u;
    const uint32_t num_scan_blocks = div_ceil_u32(total_hist, 256u);
    ID3D11Buffer*  cb0             = m_cb_dynamic.Get();

    // 4-Pass 4-Bit (16-Bit Key) GPU Histogram Radix Sort (16 dispatches total vs 210 Bitonic passes!)
    // Even number of passes -> final sorted result lands cleanly back in sim.sort_buf[0]!
    for (uint32_t pass = 0u; pass < 4u; ++pass) {
        const uint32_t in_idx  = pass & 1u;
        const uint32_t out_idx = 1u - in_idx;

        CBRadixSort cb{};
        cb.count           = count;
        cb.num_groups      = num_groups;
        cb.total_hist      = total_hist;
        cb.bit_shift       = pass * 4u;
        cb.num_scan_blocks = num_scan_blocks;

        if (!update_cb_locked(ctx, &cb, sizeof(cb))) return false;

        // 1. Histogram
        guard.unbind_compute_io();
        {
            ID3D11ShaderResourceView*  srvs[1] = { sim.sort_srv[in_idx].Get() };
            ID3D11UnorderedAccessView* uavs[2] = { nullptr, sim.radix_hist_uav.Get() };
            ctx->CSSetShader(m_cs_radix_hist.Get(), nullptr, 0);
            ctx->CSSetConstantBuffers(0, 1, &cb0);
            ctx->CSSetShaderResources(0, 1, srvs);
            ctx->CSSetUnorderedAccessViews(0, 2, uavs, nullptr);
            ctx->Dispatch(num_groups, 1u, 1u);
        }

        // 2. Block Exclusive Prefix Scan
        guard.unbind_compute_io();
        {
            ID3D11UnorderedAccessView* uavs[3] = { nullptr, sim.radix_hist_uav.Get(), sim.radix_blk_uav.Get() };
            ctx->CSSetShader(m_cs_radix_scan_blk.Get(), nullptr, 0);
            ctx->CSSetConstantBuffers(0, 1, &cb0);
            ctx->CSSetUnorderedAccessViews(0, 3, uavs, nullptr);
            ctx->Dispatch(num_scan_blocks, 1u, 1u);
        }

        // 3. Single-Group Spine Scan (<= 256 blocks covers full 1,048,576 particles!)
        guard.unbind_compute_io();
        {
            ID3D11UnorderedAccessView* uavs[3] = { nullptr, nullptr, sim.radix_blk_uav.Get() };
            ctx->CSSetShader(m_cs_radix_scan_spn.Get(), nullptr, 0);
            ctx->CSSetConstantBuffers(0, 1, &cb0);
            ctx->CSSetUnorderedAccessViews(0, 3, uavs, nullptr);
            ctx->Dispatch(1u, 1u, 1u);
        }

        // 4. Stable Local-Rank + Coalesced Global Scatter
        guard.unbind_compute_io();
        {
            ID3D11ShaderResourceView*  srvs[3] = {
                sim.sort_srv[in_idx].Get(),
                sim.radix_hist_srv.Get(),
                sim.radix_blk_srv.Get()
            };
            ID3D11UnorderedAccessView* uavs[1] = { sim.sort_uav[out_idx].Get() };
            ctx->CSSetShader(m_cs_radix_scatter.Get(), nullptr, 0);
            ctx->CSSetConstantBuffers(0, 1, &cb0);
            ctx->CSSetShaderResources(0, 3, srvs);
            ctx->CSSetUnorderedAccessViews(0, 1, uavs, nullptr);
            ctx->Dispatch(num_groups, 1u, 1u);
        }
        out_draws += 4;
    }

    guard.unbind_compute_io();
    return true;
}

VolGpuEngine::ExternalDepthRef VolGpuEngine::discover_external_depth_srv_locked(ID3D11Device* dev) const noexcept {
    ExternalDepthRef out{};
    if (!dev) return out;
    for (bool mesh : {true, false}) {
        Aul2DepthInfo info{};
        auto ref = aul2box_bus::acquire_render_depth(dev, mesh, info);
        if (!ref) continue;
        out.srv.Attach(ref.detach());
        out.source_type = info.encoding;
        if (info.meta.depth_near > 0 && info.meta.depth_far > info.meta.depth_near) {
            out.near_z = info.meta.depth_near;
            out.far_z = info.meta.depth_far;
        }
        break;
    }
    return out;
}

bool VolGpuEngine::prepare_field_buffers(ID3D11Device* dev, ID3D11DeviceContext* ctx, ParticleField& field) {
    if (field.collision_steps) {
        uint32_t n=4096;
        while (n<field.count) n*=2;
        field.hash_mask=n-1;
        if (n>m_collision_capacity) {
            auto create=[&](UINT stride,UINT count,ComPtr<ID3D11UnorderedAccessView>& view) {
                D3D11_BUFFER_DESC desc{};
                desc.ByteWidth=count*stride;
                desc.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
                desc.MiscFlags=D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
                desc.StructureByteStride=stride;
                ComPtr<ID3D11Buffer> buf;
                return SUCCEEDED(dev->CreateBuffer(&desc,nullptr,buf.GetAddressOf())) &&
                       SUCCEEDED(dev->CreateUnorderedAccessView(buf.Get(),nullptr,view.GetAddressOf()));
            };
            ComPtr<ID3D11UnorderedAccessView> grid,impulse;
            if (!create(4,n*4,grid) || !create(24,n,impulse)) return false;
            m_buckets=std::move(grid); m_impulses=std::move(impulse);
            m_collision_capacity=n;
        }
    }
    if (field.depth_mode<2) return true;
    if (!m_layer_test) {
        D3D11_DEPTH_STENCIL_DESC desc{};
        desc.DepthEnable=TRUE;
        desc.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;
        desc.DepthFunc=D3D11_COMPARISON_LESS_EQUAL;
        if (FAILED(dev->CreateDepthStencilState(&desc,m_layer_test.GetAddressOf()))) return false;
    }
    UINT w=static_cast<UINT>(field.width), h=static_cast<UINT>(field.height);
    if (!m_layer_depth || w!=m_layer_width || h!=m_layer_height) {
        D3D11_TEXTURE2D_DESC td{};
        td.Width=w; td.Height=h; td.MipLevels=td.ArraySize=td.SampleDesc.Count=1;
        td.Format=DXGI_FORMAT_D32_FLOAT; td.BindFlags=D3D11_BIND_DEPTH_STENCIL;
        ComPtr<ID3D11Texture2D> tex;
        if (FAILED(dev->CreateTexture2D(&td,nullptr,tex.GetAddressOf())) ||
            FAILED(dev->CreateDepthStencilView(tex.Get(),nullptr,m_layer_depth.ReleaseAndGetAddressOf()))) return false;
        m_layer_width=w; m_layer_height=h; m_layer_stamp={};
    }
    const auto current=aul2box_bus::current_render;
    auto wanted=current;
    wanted.object_id=wanted.effect_id=0;
    if (!current.valid || !aul2box_bus::same_render(m_layer_stamp,&wanted) ||
        (current.object_id==m_layer_stamp.object_id && current.effect_id==m_layer_stamp.effect_id))
        ctx->ClearDepthStencilView(m_layer_depth.Get(),D3D11_CLEAR_DEPTH,1.f,0);
    m_layer_stamp=current;
    return true;
}

bool VolGpuEngine::run_particles_locked(
    ID3D11Device* dev,
    ID3D11DeviceContext* ctx,
    D3D11StateGuard& guard,
    ID3D11Texture2D* obj_tex,
    const D3D11_TEXTURE2D_DESC& obj_desc,
    int frame,
    double ,
    const ParticleParams& p,
    int& out_draws) {

    const uint32_t count = std::clamp(p.particle_count, kMinParticles, kMaxParticles);
    const int target_frame = (std::max)(frame, 0);

    ParticleSimState* sim = get_or_create_sim_locked(p.sim_id, count);
    if (!sim) return false;

    struct ScopedSimPin {
        ParticleSimState* ptr = nullptr;
        explicit ScopedSimPin(ParticleSimState* s) noexcept : ptr(s) { if (ptr) ptr->in_use = true; }
        ~ScopedSimPin() noexcept { if (ptr) ptr->in_use = false; }
        ScopedSimPin(const ScopedSimPin&) = delete;
        ScopedSimPin& operator=(const ScopedSimPin&) = delete;
    } sim_pin(sim);

    const float fixed_dt = clamp_f(p.dt, 0.001f, 0.05f);
    const float target_sim_time = static_cast<float>(target_frame) * fixed_dt;
    const float aspect = static_cast<float>(obj_desc.Width) / static_cast<float>((std::max)(obj_desc.Height, 1u));

    CameraBasis cam = build_orbit_camera(
        obj_desc.Width, obj_desc.Height,
        p.cam_yaw_deg, p.cam_pitch_deg, p.cam_orbit_speed,
        p.cam_dist, p.cam_fov_deg, target_sim_time);

    ScopedTex src_copy;
    ID3D11ShaderResourceView* src_srv = m_dummy_rgba_srv.Get();
    uint32_t src_w = 0;
    uint32_t src_h = 0;
    uint32_t collect_gw = 1u;
    uint32_t collect_gh = 1u;
    ParticleField field = p.field;
    const bool use_field = field.count != 0;
    const bool need_layer_rgb = !use_field && p.emitter_shape == 4;
    const bool field_source = use_field && (field.source == 0 || field.sprite == 3 || field.reflection==2);
    if (field_source || need_layer_rgb || p.use_obstacle) {
        src_copy = acquire_tex_locked(obj_desc.Width, obj_desc.Height, obj_desc.Format);
        if (src_copy) {
            ctx->CopySubresourceRegion(src_copy->tex.Get(), 0, 0, 0, 0, obj_tex, 0, nullptr);
            src_srv = src_copy->srv.Get();
            src_w   = obj_desc.Width;
            src_h   = obj_desc.Height;
        }
    }

    if (field_source && !src_copy) return false;
    if (need_layer_rgb && src_w > 0u && src_h > 0u) {
        if (!collect_layer_pixels_locked(ctx, guard, src_srv, src_w, src_h, collect_gw, collect_gh)) return false;
        out_draws += 2;
    } else if (!use_field && ensure_emit_collector_locked()) {
        const UINT zeros[4] = { 0u, 0u, 0u, 0u };
        ctx->ClearUnorderedAccessViewUint(m_emit_counter_uav.Get(), zeros);
    }

    const bool read_depth = use_field ? (field.depth_mode==1 || field.depth_mode==2) : p.use_depth_collision;
    ExternalDepthRef ext_depth = read_depth ? discover_external_depth_srv_locked(dev) : ExternalDepthRef{};
    ComPtr<ID3D11ShaderResourceView> probe;
    if (use_field) {
        field.depth_source=ext_depth.source_type;
        field.basis[0][0]=field.basis[1][1]=field.basis[2][2]=1;
        field.focal_px=(std::max)(static_cast<float>(obj_desc.Width),static_cast<float>(obj_desc.Height));
        if (field.reflection==2) field.env_source=2;
        if (field.reflection==1 || field.depth_mode!=0) {
            auto acquire=aul2box_bus::resolve_symbol<Aul2AcquireIblFn>(aul2box_bus::kModMesh3D,"Mesh3D_AcquireIBL");
            auto stamp=aul2box_bus::current_render;
            stamp.object_id=stamp.effect_id=0;
            Aul2SceneLighting light{};
            light.struct_size=sizeof(light);
            if (acquire && stamp.valid) probe.Attach(acquire(dev,&stamp,&light));
            if (probe) {
                if (field.reflection==1) {
                    field.env_source=1;
                    std::memcpy(field.basis,light.camera_to_world,sizeof(field.basis));
                    field.yaw+=light.yaw_rad;
                    field.max_mip=light.max_mip;
                    field.light_gain=light.intensity;
                }
                if (field.depth_mode!=0) {
                    if (field.plane_depth<=0 && light.origin_depth>.001f) field.plane_depth=light.origin_depth;
                    if (light.focal_px>0) field.focal_px=light.focal_px;
                }
            }
        }
        if (field.plane_depth<=0) field.plane_depth=4;
        if (field.units_per_pixel<=0) field.units_per_pixel=field.plane_depth/field.focal_px;
    }

    auto fill_step_cb = [&](int step_f, float step_dt) -> CBParticleStep {
        CBParticleStep cb{};
        cb.particle_count    = count;
        cb.depth_source_type = ext_depth.srv ? ext_depth.source_type : 0u;
        cb.emitter_shape     = static_cast<uint32_t>(clamp_i(p.emitter_shape, 0, 4));
        cb.seed              = p.seed;
        cb.step_index        = static_cast<uint32_t>((std::max)(step_f, 0));
        cb.attractor_type    = static_cast<uint32_t>(clamp_i(p.attractor_type, 0, 4));
        cb.floor_enabled     = p.floor_enabled ? 1u : 0u;
        cb.use_obstacle      = (p.use_obstacle && src_w > 0 && src_h > 0) ? 1u : 0u;
        cb.dt                = step_dt;
        cb.sim_time          = static_cast<float>((std::max)(step_f, 0)) * fixed_dt;
        cb.emit_radius       = clamp_f(p.emit_radius, 0.05f, 30.0f);
        cb.init_speed        = clamp_f(p.init_speed, 0.0f, 30.0f);
        cb.life_sec          = clamp_f(p.life_sec, 0.2f, 120.0f);
        cb.curl_strength     = clamp_f(p.curl_strength, -50.0f, 50.0f);
        cb.curl_freq         = clamp_f(p.curl_freq, 0.01f, 20.0f);
        cb.attractor_force   = clamp_f(p.attractor_force, -20.0f, 20.0f);
        cb.gravity           = clamp_f(p.gravity, -50.0f, 50.0f);
        cb.vortex_strength   = clamp_f(p.vortex_strength, -50.0f, 50.0f);
        cb.drag              = clamp_f(p.drag, 0.0f, 10.0f);
        cb.floor_y           = clamp_f(p.floor_y, -50.0f, 50.0f);
        cb.restitution       = clamp_f(p.restitution, 0.0f, 1.0f);
        cb.aspect            = aspect;
        cb.src_w             = static_cast<float>((src_w > 0u) ? src_w : obj_desc.Width);
        cb.src_h             = static_cast<float>((src_h > 0u) ? src_h : obj_desc.Height);
        cb.cam_pos_dist[0]   = cam.pos.x;
        cb.cam_pos_dist[1]   = cam.pos.y;
        cb.cam_pos_dist[2]   = cam.pos.z;
        cb.cam_pos_dist[3]   = cam.dist;
        cb.cam_fwd_fov[0]    = cam.fwd.x;
        cb.cam_fwd_fov[1]    = cam.fwd.y;
        cb.cam_fwd_fov[2]    = cam.fwd.z;
        cb.cam_fwd_fov[3]    = cam.tan_half_fov;
        cb.cam_right_near[0] = cam.right.x;
        cb.cam_right_near[1] = cam.right.y;
        cb.cam_right_near[2] = cam.right.z;
        cb.cam_right_near[3] = ext_depth.near_z;
        cb.cam_up_far[0]     = cam.up.x;
        cb.cam_up_far[1]     = cam.up.y;
        cb.cam_up_far[2]     = cam.up.z;
        cb.cam_up_far[3]     = ext_depth.far_z;
        cb.depth_params[0]   = clamp_f(p.depth_thickness, 0.15f, 4.0f);
        cb.depth_params[1]   = static_cast<float>(collect_gw);
        cb.depth_params[2]   = static_cast<float>(collect_gh);
        cb.depth_params[3]   = (p.use_depth_collision && ext_depth.srv) ? 1.0f : 0.0f;
        cb.view_proj         = cam.view_proj_t;
        return cb;
    };

    const uint64_t cfg_hash = hash_particle_init_config(p);
    bool need_init = p.reset || (sim->last_frame < 0) || (sim->config_hash != cfg_hash);
    if (use_field) {
        // This stream is evaluated at absolute time. Never replay it as a stateful simulation.
        sim->last_frame = -1;
        need_init = false;
    } else if (need_init) {
        m_vram_used_bytes = (m_vram_used_bytes >= sim->snap_bytes) ? (m_vram_used_bytes - sim->snap_bytes) : 0;
        sim->snapshots.clear();
        sim->snap_bytes  = 0;
        sim->config_hash = cfg_hash;
    } else if (target_frame < sim->last_frame) {
        CBParticleStep restore_cb = fill_step_cb(target_frame, 0.0f);
        if (!restore_nearest_snapshot_locked(ctx, guard, *sim, target_frame, &restore_cb, sizeof(restore_cb))) {
            need_init = true;
        }
    }

    const uint32_t groups_pt = div_ceil_u32(count, 256u);
    ID3D11Buffer* cb0 = m_cb_dynamic.Get();
    ID3D11SamplerState* samp0 = m_samp_linear_clamp.Get();

    if (need_init) {
        guard.unbind_compute_io();
        CameraBasis init_cam = build_orbit_camera(
            obj_desc.Width, obj_desc.Height,
            p.cam_yaw_deg, p.cam_pitch_deg, p.cam_orbit_speed,
            p.cam_dist, p.cam_fov_deg, 0.0f);

        CBParticleInit cb{};
        cb.particle_count    = count;
        cb.pow2_count        = count;
        cb.emitter_shape     = static_cast<uint32_t>(clamp_i(p.emitter_shape, 0, 4));
        cb.seed              = p.seed;
        cb.emit_radius       = clamp_f(p.emit_radius, 0.05f, 30.0f);
        cb.init_speed        = clamp_f(p.init_speed, 0.0f, 30.0f);
        cb.life_sec          = clamp_f(p.life_sec, 0.2f, 120.0f);
        cb.base_size         = clamp_f(p.particle_size, 0.002f, 2.0f);
        cb.src_w             = src_w;
        cb.src_h             = src_h;
        cb.stagger_age       = clamp_f(p.stagger_age, 0.0f, 1.0f);
        cb.aspect            = aspect;
        cb.cam_pos_dist[0]   = init_cam.pos.x;
        cb.cam_pos_dist[1]   = init_cam.pos.y;
        cb.cam_pos_dist[2]   = init_cam.pos.z;
        cb.cam_pos_dist[3]   = init_cam.dist;
        cb.cam_fwd_fov[0]    = init_cam.fwd.x;
        cb.cam_fwd_fov[1]    = init_cam.fwd.y;
        cb.cam_fwd_fov[2]    = init_cam.fwd.z;
        cb.cam_fwd_fov[3]    = init_cam.tan_half_fov;
        cb.cam_right_grid[0] = init_cam.right.x;
        cb.cam_right_grid[1] = init_cam.right.y;
        cb.cam_right_grid[2] = init_cam.right.z;
        cb.cam_right_grid[3] = static_cast<float>(collect_gw);
        cb.cam_up_grid[0]    = init_cam.up.x;
        cb.cam_up_grid[1]    = init_cam.up.y;
        cb.cam_up_grid[2]    = init_cam.up.z;
        cb.cam_up_grid[3]    = static_cast<float>(collect_gh);

        if (!update_cb_locked(ctx, &cb, sizeof(cb))) return false;
        ctx->CSSetShader(need_layer_rgb ? m_cs_pt_emit_layer_rgb.Get() : m_cs_pt_init.Get(), nullptr, 0);
        ctx->CSSetConstantBuffers(0, 1, &cb0);
        ctx->CSSetSamplers(0, 1, &samp0);
        ID3D11ShaderResourceView* init_srvs[3] = {
            src_srv,
            m_emit_samples_srv ? m_emit_samples_srv.Get() : nullptr,
            m_emit_counter_srv ? m_emit_counter_srv.Get() : nullptr
        };
        ctx->CSSetShaderResources(0, 3, init_srvs);
        ID3D11UnorderedAccessView* uavs[2] = { sim->pt_uav.Get(), sim->sort_uav[0].Get() };
        ctx->CSSetUnorderedAccessViews(0, 2, uavs, nullptr);
        ctx->Dispatch(groups_pt, 1u, 1u);
        guard.unbind_compute_io();
        sim->last_frame = 0;
        ++out_draws;
    }

    // Do not label a partial simulation as the requested frame.
    const int64_t start_f = int64_t(sim->last_frame) + 1;

    ID3D11ShaderResourceView* step_srvs[4] = {
        src_srv,
        ext_depth.srv ? ext_depth.srv.Get() : m_dummy_depth_srv.Get(),
        m_emit_samples_srv ? m_emit_samples_srv.Get() : nullptr,
        m_emit_counter_srv ? m_emit_counter_srv.Get() : nullptr
    };

    const bool need_sort = (p.blend_mode == 1) && (!use_field || field.points);
    if (use_field) {
        guard.unbind_hazards();
        field.width = static_cast<float>(obj_desc.Width);
        field.height = static_cast<float>(obj_desc.Height);
        if (!field.grid_y) field.grid_y = std::clamp(static_cast<uint32_t>(field.grid_x / aspect + 0.5f), 2u, 128u);
        field.sorted = need_sort;
        if (!prepare_field_buffers(dev,ctx,field)) return false;
        if (field.graph && !m_cells_uav) {
            D3D11_BUFFER_DESC desc{};
            desc.ByteWidth = 128u * 128u * 4u;
            desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
            desc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
            desc.StructureByteStride = 4u;
            ComPtr<ID3D11Buffer> cells;
            if (FAILED(dev->CreateBuffer(&desc, nullptr, cells.GetAddressOf())) ||
                FAILED(dev->CreateShaderResourceView(cells.Get(), nullptr, m_cells_srv.ReleaseAndGetAddressOf())) ||
                FAILED(dev->CreateUnorderedAccessView(cells.Get(), nullptr, m_cells_uav.ReleaseAndGetAddressOf()))) return false;
        }
        if (field.graph) {
            const UINT empty[4] = {0xffffffffu,0xffffffffu,0xffffffffu,0xffffffffu};
            ctx->ClearUnorderedAccessViewUint(m_cells_uav.Get(), empty);
        }
        if (!update_cb_locked(ctx, &field, sizeof(field))) return false;
        ctx->CSSetShader(m_cs_field.Get(), nullptr, 0);
        ctx->CSSetConstantBuffers(0, 1, &cb0);
        ctx->CSSetSamplers(0, 1, &samp0);
        ctx->CSSetShaderResources(0, 1, &src_srv);
        ID3D11UnorderedAccessView* targets[] = {sim->pt_uav.Get(), sim->sort_uav[0].Get(), m_cells_uav.Get(),
            m_buckets.Get(),m_impulses.Get()};
        ctx->CSSetUnorderedAccessViews(0, field.collision_steps ? 5 : 3, targets, nullptr);
        ctx->Dispatch(groups_pt, 1, 1);
        ++out_draws;
        const UINT emptyBuckets[4]={0xffffffffu,0xffffffffu,0xffffffffu,0xffffffffu};
        for (uint32_t step=0;step<field.collision_steps;++step) {
            field.iteration=step;
            if (!update_cb_locked(ctx,&field,sizeof(field))) return false;
            ctx->ClearUnorderedAccessViewUint(m_buckets.Get(),emptyBuckets);
            for (auto* cs : {m_cs_hash.Get(),m_cs_contact.Get(),m_cs_advance.Get()}) {
                ctx->CSSetShader(cs,nullptr,0);
                ctx->Dispatch(groups_pt,1,1);
                ++out_draws;
            }
        }
        guard.unbind_compute_io();
    } else if (start_f <= target_frame) {
        guard.unbind_compute_io();
        ctx->CSSetShader(m_cs_pt_step.Get(), nullptr, 0);
        ctx->CSSetConstantBuffers(0, 1, &cb0);
        ctx->CSSetSamplers(0, 1, &samp0);
        ctx->CSSetShaderResources(0, 4, step_srvs);
        ID3D11UnorderedAccessView* uavs[2] = { sim->pt_uav.Get(), sim->sort_uav[0].Get() };
        ctx->CSSetUnorderedAccessViews(0, 2, uavs, nullptr);

        for (int64_t step = start_f; step <= target_frame; ++step) {
            const int f = static_cast<int>(step);
            CBParticleStep step_cb = fill_step_cb(f, fixed_dt);
            if (!update_cb_locked(ctx, &step_cb, sizeof(step_cb))) {
                guard.unbind_compute_io();
                return false;
            }
            ctx->Dispatch(groups_pt, 1u, 1u);
            ++out_draws;
            sim->last_frame = f;

            if (f > 0 && (f % ParticleSimState::kSnapInterval) == 0 && count <= ParticleSimState::kMaxSnapCount) {
                guard.unbind_compute_io();
                save_sim_snapshot_locked(ctx, guard, *sim, f, &step_cb, sizeof(step_cb));
                ++out_draws;
                if (f < target_frame) {
                    ctx->CSSetShader(m_cs_pt_step.Get(), nullptr, 0);
                    ctx->CSSetConstantBuffers(0, 1, &cb0);
                    ctx->CSSetSamplers(0, 1, &samp0);
                    ctx->CSSetShaderResources(0, 4, step_srvs);
                    ctx->CSSetUnorderedAccessViews(0, 2, uavs, nullptr);
                }
            }
        }
        guard.unbind_compute_io();
    } else if (need_sort) {
        guard.unbind_compute_io();
        CBParticleStep step_cb = fill_step_cb(target_frame, 0.0f);
        if (!update_cb_locked(ctx, &step_cb, sizeof(step_cb))) return false;
        ctx->CSSetShader(m_cs_pt_step.Get(), nullptr, 0);
        ctx->CSSetConstantBuffers(0, 1, &cb0);
        ctx->CSSetSamplers(0, 1, &samp0);
        ctx->CSSetShaderResources(0, 4, step_srvs);
        ID3D11UnorderedAccessView* uavs[2] = { sim->pt_uav.Get(), sim->sort_uav[0].Get() };
        ctx->CSSetUnorderedAccessViews(0, 2, uavs, nullptr);
        ctx->Dispatch(groups_pt, 1u, 1u);
        ++out_draws;
        guard.unbind_compute_io();
    }

    if (need_sort) {
        if (!run_radix_sort_locked(ctx, guard, *sim, out_draws)) {
            return false;
        }
    }

    guard.unbind_hazards();

    ComPtr<ID3D11RenderTargetView> direct_rtv;
    ScopedTex fallback_rt;
    ID3D11RenderTargetView* target_rtv = nullptr;
    if ((obj_desc.BindFlags & D3D11_BIND_RENDER_TARGET) != 0 && obj_desc.SampleDesc.Count == 1) {
        if (SUCCEEDED(dev->CreateRenderTargetView(obj_tex, nullptr, direct_rtv.GetAddressOf()))) {
            target_rtv = direct_rtv.Get();
        }
    }
    if (!target_rtv) {
        fallback_rt = acquire_tex_locked(obj_desc.Width, obj_desc.Height, obj_desc.Format);
        if (!fallback_rt) return false;
        if (!p.clear_bg) {
            ctx->CopySubresourceRegion(fallback_rt->tex.Get(), 0, 0, 0, 0, obj_tex, 0, nullptr);
        }
        target_rtv = fallback_rt->rtv.Get();
    }

    if (p.clear_bg) {
        const float clear_col[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        ctx->ClearRenderTargetView(target_rtv, clear_col);
    }

    CBParticleDraw cb_draw{};
    cb_draw.view_proj         = cam.view_proj_t;
    cb_draw.cam_right_size[0] = cam.right.x;
    cb_draw.cam_right_size[1] = cam.right.y;
    cb_draw.cam_right_size[2] = cam.right.z;
    cb_draw.cam_right_size[3] = 1.0f;
    cb_draw.cam_up_stretch[0] = cam.up.x;
    cb_draw.cam_up_stretch[1] = cam.up.y;
    cb_draw.cam_up_stretch[2] = cam.up.z;
    cb_draw.cam_up_stretch[3] = clamp_f(p.streak_stretch, 0.0f, 8.0f);
    cb_draw.cam_fwd_hdr[0]    = cam.fwd.x;
    cb_draw.cam_fwd_hdr[1]    = cam.fwd.y;
    cb_draw.cam_fwd_hdr[2]    = cam.fwd.z;
    cb_draw.cam_fwd_hdr[3]    = clamp_f(p.hdr_intensity, 0.0f, 32.0f);
    cb_draw.col_start_time[0] = clamp_f(p.col_a[0], 0.0f, 16.0f);
    cb_draw.col_start_time[1] = clamp_f(p.col_a[1], 0.0f, 16.0f);
    cb_draw.col_start_time[2] = clamp_f(p.col_a[2], 0.0f, 16.0f);
    cb_draw.col_start_time[3] = target_sim_time;
    cb_draw.col_end_alpha[0]  = clamp_f(p.col_b[0], 0.0f, 16.0f);
    cb_draw.col_end_alpha[1]  = clamp_f(p.col_b[1], 0.0f, 16.0f);
    cb_draw.col_end_alpha[2]  = clamp_f(p.col_b[2], 0.0f, 16.0f);
    cb_draw.col_end_alpha[3]  = clamp_f(p.base_alpha, 0.0f, 1.0f);
    cb_draw.particle_count    = count;
    cb_draw.use_sorted        = need_sort ? 1u : 0u;
    cb_draw.shape_mode        = static_cast<uint32_t>(clamp_i(p.shape_mode, 0, 3));
    cb_draw.blend_mode        = static_cast<uint32_t>(clamp_i(p.blend_mode, 0, 1));

    if (!use_field && !update_cb_locked(ctx, &cb_draw, sizeof(cb_draw))) return false;

    D3D11_VIEWPORT vp{};
    vp.TopLeftX = 0.0f;
    vp.TopLeftY = 0.0f;
    vp.Width    = static_cast<float>(obj_desc.Width);
    vp.Height   = static_cast<float>(obj_desc.Height);
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;

    const bool use_z=use_field && field.depth_mode>=2;
    ctx->OMSetRenderTargets(1, &target_rtv, use_z ? m_layer_depth.Get() : nullptr);
    const float blend_f[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    ctx->OMSetBlendState(p.blend_mode == 1 ? m_bs_premul_alpha.Get() : m_bs_additive_hdr.Get(), blend_f, 0xFFFFFFFFu);
    ctx->OMSetDepthStencilState(use_z ? m_layer_test.Get() : m_ds_disabled.Get(), 0);
    ctx->RSSetState(m_rs_cull_none.Get());
    ctx->RSSetViewports(1, &vp);

    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    ctx->VSSetShader(use_field ? m_vs_field.Get() : m_vs_pt_draw.Get(), nullptr, 0);
    ctx->VSSetConstantBuffers(0, 1, &cb0);
    ID3D11ShaderResourceView* vs_srvs[2] = { sim->pt_srv.Get(), sim->sort_srv[0].Get() };
    ctx->VSSetShaderResources(0, 2, vs_srvs);

    if (use_field) {
        ctx->VSSetShaderResources(2, 1, m_cells_srv.GetAddressOf());
        ctx->PSSetShader(m_ps_field.Get(), nullptr, 0);
        ctx->PSSetConstantBuffers(0, 1, &cb0);
        ID3D11ShaderResourceView* inputs[]={src_srv,ext_depth.srv.Get(),probe.Get()};
        ctx->PSSetShaderResources(0, 3, inputs);
        ctx->PSSetSamplers(0, 1, &samp0);
        auto draw = [&](uint32_t pass, uint32_t vertices, uint32_t instances) {
            field.draw_pass = pass;
            if (!update_cb_locked(ctx, &field, sizeof(field))) return false;
            ctx->DrawInstanced(vertices, instances, 0, 0);
            ++out_draws;
            return true;
        };
        const uint32_t cells = field.grid_x * field.grid_y;
        if (field.face_opacity > 0 && !draw(2, 3, cells * 2)) return false;
        if (field.edge_opacity > 0 && field.edge_width > 0 && !draw(1, 6, cells * 3)) return false;
        if (field.points && !draw(0, 6, count)) return false;
    } else {
        ctx->PSSetShader(m_ps_pt_draw.Get(), nullptr, 0);
        ctx->DrawInstanced(6u, count, 0u, 0u);
        ++out_draws;
    }

    guard.unbind_hazards();

    if (fallback_rt) {
        ctx->CopySubresourceRegion(obj_tex, 0, 0, 0, 0, fallback_rt->tex.Get(), 0, nullptr);
    }
    return true;
}

bool VolGpuEngine::run_vol_clouds_locked(
    ID3D11Device* dev,
    ID3D11DeviceContext* ctx,
    D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv,
    ID3D11UnorderedAccessView* dst_uav,
    uint32_t w,
    uint32_t h,
    int frame,
    double obj_time,
    const VolCloudsParams& p,
    int& out_draws) {

    aul2box_bus::ScopedSrvRef stbn_srv = aul2box_bus::acquire_stbn_srv(dev);

    const uint32_t half_w = (std::max)(div_ceil_u32(w, 2u), 1u);
    const uint32_t half_h = (std::max)(div_ceil_u32(h, 2u), 1u);
    ScopedTex half_cloud = acquire_tex_locked(half_w, half_h, DXGI_FORMAT_R16G16B16A16_FLOAT);
    ScopedTex half_depth = acquire_tex_locked(half_w, half_h, DXGI_FORMAT_R16_FLOAT);
    if (!half_cloud || !half_depth) return false;

    const float az = p.sun_azimuth_deg * kDegToRad;
    const float el = clamp_f(p.sun_elev_deg, -10.0f, 89.0f) * kDegToRad;
    const float ce = std::cos(el);
    const float sx = ce * std::sin(az);
    const float sy = std::sin(el);
    const float sz = ce * std::cos(az);

    ExternalDepthRef depth = p.use_ext_depth ? discover_external_depth_srv_locked(dev) : ExternalDepthRef{};
    CBVolClouds cb{};
    cb.source_mode = static_cast<uint32_t>(clamp_i(p.source_mode,0,3));
    cb.depth_kind = depth.srv ? depth.source_type : 0u;
    cb.width                = w;
    cb.height               = h;
    cb.march_steps          = static_cast<uint32_t>(clamp_i(p.march_steps, 16, 96));
    cb.tonemap_mode         = static_cast<uint32_t>(clamp_i(p.tonemap_mode, 0, 3));
    cb.coverage             = clamp_f(p.coverage, 0.0f, 1.0f);
    cb.density_scale        = clamp_f(p.density, 0.0f, 8.0f);
    cb.cloud_bottom         = clamp_f(p.cloud_bottom, 100.0f, 6000.0f);
    cb.cloud_top            = (std::max)(cb.cloud_bottom + 150.0f, clamp_f(p.cloud_top, 300.0f, 12000.0f));
    cb.silver_lining        = clamp_f(p.silver_lining, 0.0f, 2.0f);
    cb.wind_speed           = clamp_f(p.wind_speed, -20.0f, 20.0f);
    cb.sim_time             = safe_finite_f(obj_time, 0.0f) + safe_finite_f(p.sim_time, 0.0f);
    cb.exposure_ev          = clamp_f(p.exposure_ev, -8.0f, 8.0f);
    cb.sun_dir_intensity[0] = sx;
    cb.sun_dir_intensity[1] = sy;
    cb.sun_dir_intensity[2] = sz;
    cb.sun_dir_intensity[3] = clamp_f(p.sun_intensity, 0.0f, 32.0f);
    cb.sun_color_comp[0]    = clamp_f(p.sun_rgb[0], 0.0f, 16.0f);
    cb.sun_color_comp[1]    = clamp_f(p.sun_rgb[1], 0.0f, 16.0f);
    cb.sun_color_comp[2]    = clamp_f(p.sun_rgb[2], 0.0f, 16.0f);
    cb.sun_color_comp[3]    = p.composite_src ? 1.0f : 0.0f;
    cb.sky_color_frame[0]   = clamp_f(p.sky_rgb[0], 0.0f, 16.0f);
    cb.sky_color_frame[1]   = clamp_f(p.sky_rgb[1], 0.0f, 16.0f);
    cb.sky_color_frame[2]   = clamp_f(p.sky_rgb[2], 0.0f, 16.0f);
    cb.sky_color_frame[3]   = static_cast<float>((std::max)(frame, 0));
    cb.stbn_params[0]       = stbn_srv ? 1u : 0u;
    cb.stbn_params[1]       = static_cast<uint32_t>((std::max)(frame, 0));
    cb.stbn_params[2]       = half_w;
    cb.stbn_params[3]       = half_h;

    if (!update_cb_locked(ctx, &cb, sizeof(cb))) return false;

    ID3D11Buffer* cb0 = m_cb_dynamic.Get();

    // Pass 1: Half-Resolution Volumetric Cloud Raymarch + Optical Depth (~3.5x faster at 4K!)
    guard.unbind_compute_io();
    {
        ID3D11ShaderResourceView* srvs[2] = {
            src_srv ? src_srv : m_dummy_rgba_srv.Get(),
            stbn_srv ? stbn_srv.get() : m_dummy_stbn_srv.Get()
        };
        ID3D11UnorderedAccessView* uavs[2] = {
            half_cloud->uav.Get(),
            half_depth->uav.Get()
        };
        ID3D11ShaderResourceView* depth_view = depth.srv ? depth.srv.Get() : m_dummy_depth_srv.Get();
        ctx->CSSetShaderResources(4, 1, &depth_view);
        ID3D11SamplerState* linear = m_samp_linear_clamp.Get();
        ctx->CSSetSamplers(0, 1, &linear);
        ctx->CSSetShader(m_cs_vol_clouds_half.Get(), nullptr, 0);
        ctx->CSSetConstantBuffers(0, 1, &cb0);
        ctx->CSSetShaderResources(0, 2, srvs);
        ctx->CSSetUnorderedAccessViews(0, 2, uavs, nullptr);
        ctx->Dispatch(div_ceil_u32(half_w, 8u), div_ceil_u32(half_h, 8u), 1u);
    }

    // Pass 2: Full-Resolution Analytical Sky + Depth/Opacity Joint Bilateral Upsample
    guard.unbind_compute_io();
    {
        ID3D11ShaderResourceView* srvs[4] = {
            src_srv ? src_srv : m_dummy_rgba_srv.Get(),
            stbn_srv ? stbn_srv.get() : m_dummy_stbn_srv.Get(),
            half_cloud->srv.Get(),
            half_depth->srv.Get()
        };
        ID3D11UnorderedAccessView* uavs[1] = { dst_uav };
        ID3D11ShaderResourceView* depth_view = depth.srv ? depth.srv.Get() : m_dummy_depth_srv.Get();
        ctx->CSSetShaderResources(4, 1, &depth_view);
        ID3D11SamplerState* linear = m_samp_linear_clamp.Get();
        ctx->CSSetSamplers(0, 1, &linear);
        ctx->CSSetShader(m_cs_vol_clouds_up.Get(), nullptr, 0);
        ctx->CSSetConstantBuffers(0, 1, &cb0);
        ctx->CSSetShaderResources(0, 4, srvs);
        ctx->CSSetUnorderedAccessViews(0, 1, uavs, nullptr);
        ctx->Dispatch(div_ceil_u32(w, 8u), div_ceil_u32(h, 8u), 1u);
    }
    guard.unbind_compute_io();
    out_draws += 2;
    return true;
}

bool VolGpuEngine::run_vol_fire_smoke_locked(
    ID3D11Device* dev,
    ID3D11DeviceContext* ctx,
    D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv,
    ID3D11UnorderedAccessView* dst_uav,
    uint32_t w,
    uint32_t h,
    int frame,
    double obj_time,
    const VolFireSmokeParams& p,
    int& out_draws) {

    aul2box_bus::ScopedSrvRef stbn_srv = aul2box_bus::acquire_stbn_srv(dev);

    ExternalDepthRef depth = p.use_ext_depth ? discover_external_depth_srv_locked(dev) : ExternalDepthRef{};
    CBVolFireSmoke cb{};
    cb.source_mode = static_cast<uint32_t>(clamp_i(p.source_mode,0,3));
    cb.depth_kind = depth.srv ? depth.source_type : 0u;
    cb.width          = w;
    cb.height         = h;
    cb.sub_mode       = static_cast<uint32_t>(clamp_i(p.sub_mode, 0, 2));
    cb.march_steps    = static_cast<uint32_t>(clamp_i(p.march_steps, 16, 80));
    cb.temp_kelvin    = clamp_f(p.temp_kelvin, 1000.0f, 6500.0f);
    cb.curl_turb      = clamp_f(p.curl_turb, 0.0f, 6.0f);
    cb.density_scale  = clamp_f(p.density, 0.0f, 10.0f);
    cb.emission_boost = clamp_f(p.emission_boost, 0.0f, 32.0f);
    cb.rise_speed     = clamp_f(p.rise_speed, -10.0f, 20.0f);
    cb.plume_scale    = clamp_f(p.plume_scale, 0.2f, 4.0f);
    cb.smoke_extinct  = clamp_f(p.smoke_extinct, 0.0f, 8.0f);
    cb.sim_time       = safe_finite_f(obj_time, 0.0f) + safe_finite_f(p.sim_time, 0.0f);
    cb.tonemap_mode   = static_cast<uint32_t>(clamp_i(p.tonemap_mode, 0, 3));
    cb.composite_src  = p.composite_src ? 1u : 0u;
    cb.frame_index    = static_cast<float>((std::max)(frame, 0));
    cb.has_stbn       = stbn_srv ? 1u : 0u;

    if (!update_cb_locked(ctx, &cb, sizeof(cb))) return false;

    guard.unbind_compute_io();
    ID3D11Buffer* cb0 = m_cb_dynamic.Get();
    ID3D11ShaderResourceView* srvs[2] = {
        src_srv ? src_srv : m_dummy_rgba_srv.Get(),
        stbn_srv ? stbn_srv.get() : m_dummy_stbn_srv.Get()
    };
    ID3D11UnorderedAccessView* uavs[1] = { dst_uav };

    ID3D11ShaderResourceView* depth_view = depth.srv ? depth.srv.Get() : m_dummy_depth_srv.Get();
    ctx->CSSetShaderResources(4, 1, &depth_view);
    ID3D11SamplerState* linear = m_samp_linear_clamp.Get();
    ctx->CSSetSamplers(0, 1, &linear);
    ctx->CSSetShader(m_cs_vol_fire_smoke.Get(), nullptr, 0);
    ctx->CSSetConstantBuffers(0, 1, &cb0);
    ctx->CSSetShaderResources(0, 2, srvs);
    ctx->CSSetUnorderedAccessViews(0, 1, uavs, nullptr);
    ctx->Dispatch(div_ceil_u32(w, 8u), div_ceil_u32(h, 8u), 1u);
    guard.unbind_compute_io();
    ++out_draws;
    return true;
}

bool VolGpuEngine::run_vol_fog_rays_locked(
    ID3D11Device* dev,
    ID3D11DeviceContext* ctx,
    D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv,
    ID3D11UnorderedAccessView* dst_uav,
    uint32_t w,
    uint32_t h,
    int frame,
    double obj_time,
    const VolFogRaysParams& p,
    int& out_draws) {

    ExternalDepthRef ext_depth = p.use_ext_depth ? discover_external_depth_srv_locked(dev) : ExternalDepthRef{};
    aul2box_bus::ScopedSrvRef stbn_srv = aul2box_bus::acquire_stbn_srv(dev);

    CBVolFogRays cb{};
    cb.stbn_params[2] = static_cast<uint32_t>(clamp_i(p.source_mode,0,3));
    cb.width             = w;
    cb.height            = h;
    cb.march_steps       = static_cast<uint32_t>(clamp_i(p.march_steps, 16, 64));
    cb.depth_source_type = ext_depth.srv ? ext_depth.source_type : 0u;
    cb.fog_density       = clamp_f(p.fog_density, 0.0f, 5.0f);
    cb.height_falloff    = clamp_f(p.height_falloff, 0.05f, 8.0f);
    cb.godray_intensity  = clamp_f(p.godray_intensity, 0.0f, 16.0f);
    cb.cone_angle        = clamp_f(p.cone_angle_deg, 8.0f, 82.0f) * kDegToRad;
    cb.light_x           = clamp_f(p.light_x, -2.5f, 2.5f);
    cb.light_y           = clamp_f(p.light_y, -2.5f, 2.5f);
    cb.light_z           = clamp_f(p.light_z, 0.8f, 14.0f);
    cb.sim_time          = safe_finite_f(obj_time, 0.0f) + safe_finite_f(p.sim_time, 0.0f);
    cb.light_color_tm[0] = clamp_f(p.light_rgb[0], 0.0f, 16.0f);
    cb.light_color_tm[1] = clamp_f(p.light_rgb[1], 0.0f, 16.0f);
    cb.light_color_tm[2] = clamp_f(p.light_rgb[2], 0.0f, 16.0f);
    cb.light_color_tm[3] = static_cast<float>(clamp_i(p.tonemap_mode, 0, 3));
    cb.misc_params[0]    = clamp_f(p.turbulence, 0.0f, 2.0f);
    cb.misc_params[1]    = static_cast<float>((std::max)(frame, 0));
    cb.misc_params[2]    = clamp_f(p.anisotropy_g, -0.5f, 0.92f);
    cb.misc_params[3]    = p.composite_src ? 1.0f : 0.0f;
    cb.stbn_params[0]    = stbn_srv ? 1u : 0u;
    cb.stbn_params[1]    = static_cast<uint32_t>((std::max)(frame, 0));

    if (!update_cb_locked(ctx, &cb, sizeof(cb))) return false;

    guard.unbind_compute_io();
    ID3D11Buffer* cb0 = m_cb_dynamic.Get();
    ID3D11SamplerState* samp0 = m_samp_linear_clamp.Get();
    ID3D11ShaderResourceView* srvs[3] = {
        src_srv ? src_srv : m_dummy_rgba_srv.Get(),
        ext_depth.srv ? ext_depth.srv.Get() : m_dummy_depth_srv.Get(),
        stbn_srv ? stbn_srv.get() : m_dummy_stbn_srv.Get()
    };
    ID3D11UnorderedAccessView* uavs[1] = { dst_uav };

    ctx->CSSetShader(m_cs_vol_fog_rays.Get(), nullptr, 0);
    ctx->CSSetConstantBuffers(0, 1, &cb0);
    ctx->CSSetSamplers(0, 1, &samp0);
    ctx->CSSetShaderResources(0, 3, srvs);
    ctx->CSSetUnorderedAccessViews(0, 1, uavs, nullptr);
    ctx->Dispatch(div_ceil_u32(w, 8u), div_ceil_u32(h, 8u), 1u);
    guard.unbind_compute_io();
    ++out_draws;
    return true;
}

VolGpuEngine::MpmSimState* VolGpuEngine::get_or_create_mpm_sim_locked(int64_t sim_id, uint32_t count, uint32_t grid_res) {
    ++m_tick;
    const uint32_t g_res = sanitize_mpm_grid_res(grid_res);
    const uint32_t s_res = g_res * 2u;

    auto it = m_mpm_sims.find(sim_id);
    if (it != m_mpm_sims.end()) {
        auto* s = it->second.get();
        if (s->particle_count == count && s->grid_res == g_res && s->pt_buf && s->grid_buf && s->gvel_buf && s->splat_buf) {
            s->last_tick = m_tick;
            return s;
        }
        uint64_t old_b = s->vram_bytes + s->snap_bytes;
        m_vram_used_bytes = (m_vram_used_bytes >= old_b) ? (m_vram_used_bytes - old_b) : 0;
        m_mpm_sims.erase(it);
    }

    while (m_mpm_sims.size() >= kMaxParticleSims) {
        auto oldest_it = m_mpm_sims.end();
        for (auto j = m_mpm_sims.begin(); j != m_mpm_sims.end(); ++j) {
            if (j->second->in_use) continue;
            if (oldest_it == m_mpm_sims.end() || j->second->last_tick < oldest_it->second->last_tick) {
                oldest_it = j;
            }
        }
        if (oldest_it == m_mpm_sims.end()) break;
        uint64_t b = oldest_it->second->vram_bytes + oldest_it->second->snap_bytes;
        m_vram_used_bytes = (m_vram_used_bytes >= b) ? (m_vram_used_bytes - b) : 0;
        m_mpm_sims.erase(oldest_it);
    }

    const uint64_t pt_bytes    = static_cast<uint64_t>(count) * kMpmParticleBytes;
    const uint64_t grid_nodes  = static_cast<uint64_t>(g_res) * g_res;
    const uint64_t grid_bytes  = grid_nodes * 12ULL;
    const uint64_t gvel_bytes  = grid_nodes * 8ULL;
    const uint64_t splat_bytes = static_cast<uint64_t>(s_res) * s_res * 16ULL;
    const uint64_t total_b     = pt_bytes + grid_bytes + gvel_bytes + splat_bytes;

    evict_vram_to_budget_locked(total_b);

    auto sim = std::make_unique<MpmSimState>();
    sim->sim_id         = sim_id;
    sim->particle_count = count;
    sim->grid_res       = g_res;
    sim->splat_res      = s_res;
    sim->vram_bytes     = total_b;
    sim->last_tick      = m_tick;
    sim->last_frame     = -1;

    // 1. MPM Particle StructuredBuffer (80 B/particle incl. float4 color)
    {
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth           = static_cast<UINT>(pt_bytes);
        bd.Usage               = D3D11_USAGE_DEFAULT;
        bd.BindFlags           = D3D11_BIND_UNORDERED_ACCESS;
        bd.MiscFlags           = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        bd.StructureByteStride = kMpmParticleBytes;

        D3D11_UNORDERED_ACCESS_VIEW_DESC uavd{};
        uavd.Format              = DXGI_FORMAT_UNKNOWN;
        uavd.ViewDimension       = D3D11_UAV_DIMENSION_BUFFER;
        uavd.Buffer.FirstElement = 0;
        uavd.Buffer.NumElements  = count;

        if (FAILED(m_device->CreateBuffer(&bd, nullptr, sim->pt_buf.GetAddressOf())) ||
            FAILED(m_device->CreateUnorderedAccessView(sim->pt_buf.Get(), &uavd, sim->pt_uav.GetAddressOf()))) {
            return nullptr;
        }
    }

    // 2. Dynamic Grid Fixed-Point Atomic P2G Buffer (128^2 or 256^2, 12 B/node)
    {
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = static_cast<UINT>(grid_bytes);
        bd.Usage     = D3D11_USAGE_DEFAULT;
        bd.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
        bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;

        D3D11_UNORDERED_ACCESS_VIEW_DESC uavd{};
        uavd.Format              = DXGI_FORMAT_R32_TYPELESS;
        uavd.ViewDimension       = D3D11_UAV_DIMENSION_BUFFER;
        uavd.Buffer.FirstElement = 0;
        uavd.Buffer.NumElements  = static_cast<UINT>(grid_bytes / 4ULL);
        uavd.Buffer.Flags        = D3D11_BUFFER_UAV_FLAG_RAW;

        if (FAILED(m_device->CreateBuffer(&bd, nullptr, sim->grid_buf.GetAddressOf())) ||
            FAILED(m_device->CreateUnorderedAccessView(sim->grid_buf.Get(), &uavd, sim->grid_uav.GetAddressOf()))) {
            return nullptr;
        }
    }

    // 3. Dynamic Grid Velocity Buffer (float2)
    {
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth           = static_cast<UINT>(gvel_bytes);
        bd.Usage               = D3D11_USAGE_DEFAULT;
        bd.BindFlags           = D3D11_BIND_UNORDERED_ACCESS;
        bd.MiscFlags           = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        bd.StructureByteStride = 8u;

        D3D11_UNORDERED_ACCESS_VIEW_DESC uavd{};
        uavd.Format              = DXGI_FORMAT_UNKNOWN;
        uavd.ViewDimension       = D3D11_UAV_DIMENSION_BUFFER;
        uavd.Buffer.FirstElement = 0;
        uavd.Buffer.NumElements  = static_cast<UINT>(grid_nodes);

        if (FAILED(m_device->CreateBuffer(&bd, nullptr, sim->gvel_buf.GetAddressOf())) ||
            FAILED(m_device->CreateUnorderedAccessView(sim->gvel_buf.Get(), &uavd, sim->gvel_uav.GetAddressOf()))) {
            return nullptr;
        }
    }

    // 4. Dynamic Continuum Splat Field (256^2 or 512^2, Raw SRV + Raw UAV)
    {
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = static_cast<UINT>(splat_bytes);
        bd.Usage     = D3D11_USAGE_DEFAULT;
        bd.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
        bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;

        D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
        srvd.Format                = DXGI_FORMAT_R32_TYPELESS;
        srvd.ViewDimension         = D3D11_SRV_DIMENSION_BUFFEREX;
        srvd.BufferEx.FirstElement = 0;
        srvd.BufferEx.NumElements  = static_cast<UINT>(splat_bytes / 4ULL);
        srvd.BufferEx.Flags        = D3D11_BUFFEREX_SRV_FLAG_RAW;

        D3D11_UNORDERED_ACCESS_VIEW_DESC uavd{};
        uavd.Format              = DXGI_FORMAT_R32_TYPELESS;
        uavd.ViewDimension       = D3D11_UAV_DIMENSION_BUFFER;
        uavd.Buffer.FirstElement = 0;
        uavd.Buffer.NumElements  = static_cast<UINT>(splat_bytes / 4ULL);
        uavd.Buffer.Flags        = D3D11_BUFFER_UAV_FLAG_RAW;

        if (FAILED(m_device->CreateBuffer(&bd, nullptr, sim->splat_buf.GetAddressOf())) ||
            FAILED(m_device->CreateShaderResourceView(sim->splat_buf.Get(), &srvd, sim->splat_srv.GetAddressOf())) ||
            FAILED(m_device->CreateUnorderedAccessView(sim->splat_buf.Get(), &uavd, sim->splat_uav.GetAddressOf()))) {
            return nullptr;
        }
    }

    m_vram_used_bytes += total_b;
    MpmSimState* raw = sim.get();
    m_mpm_sims.emplace(sim_id, std::move(sim));
    return raw;
}

void VolGpuEngine::save_mpm_snapshot_locked(ID3D11DeviceContext* ctx, MpmSimState& sim, int frame) {
    if (frame <= 0 || sim.particle_count > MpmSimState::kMaxSnapCount) return;

    const uint64_t blob_bytes = static_cast<uint64_t>(sim.particle_count) * kMpmParticleBytes;
    if (blob_bytes > MpmSimState::kMaxSnapBudgetB) return;

    for (const auto& sn : sim.snapshots) {
        if (sn.frame == frame) return;
    }

    // Zero-stall GPU-to-GPU MPM snapshot ring!
    GpuSnapshotSlot slot{};
    if (!sim.snapshots.empty() &&
        (sim.snapshots.size() >= MpmSimState::kMaxSnapshots ||
         sim.snap_bytes + blob_bytes > MpmSimState::kMaxSnapBudgetB)) {
        slot = std::move(sim.snapshots.front());
        sim.snapshots.erase(sim.snapshots.begin());
        if (slot.bytes != blob_bytes) {
            sim.snap_bytes    = (sim.snap_bytes >= slot.bytes) ? (sim.snap_bytes - slot.bytes) : 0;
            m_vram_used_bytes = (m_vram_used_bytes >= slot.bytes) ? (m_vram_used_bytes - slot.bytes) : 0;
            slot = GpuSnapshotSlot{};
        }
    }

    if (!slot.buf) {
        evict_vram_to_budget_locked(blob_bytes);
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth           = static_cast<UINT>(blob_bytes);
        bd.Usage               = D3D11_USAGE_DEFAULT;
        bd.BindFlags           = D3D11_BIND_SHADER_RESOURCE;
        bd.MiscFlags           = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        bd.StructureByteStride = kMpmParticleBytes;
        if (FAILED(m_device->CreateBuffer(&bd, nullptr, slot.buf.GetAddressOf()))) {
            return;
        }
        slot.bytes         = blob_bytes;
        sim.snap_bytes    += blob_bytes;
        m_vram_used_bytes += blob_bytes;
    }

    ctx->CopyResource(slot.buf.Get(), sim.pt_buf.Get());
    slot.frame = frame;
    sim.snapshots.push_back(std::move(slot));
}

bool VolGpuEngine::restore_nearest_mpm_snapshot_locked(ID3D11DeviceContext* ctx, MpmSimState& sim, int target_frame) {
    const GpuSnapshotSlot* best = nullptr;
    for (const auto& sn : sim.snapshots) {
        if (sn.frame <= target_frame && (!best || sn.frame > best->frame)) {
            best = &sn;
        }
    }
    if (!best || !best->buf || best->bytes != static_cast<uint64_t>(sim.particle_count) * kMpmParticleBytes) {
        return false;
    }

    ctx->CopyResource(sim.pt_buf.Get(), best->buf.Get());
    sim.last_frame = best->frame;
    return true;
}

bool VolGpuEngine::run_mpm_2d_locked(
    ID3D11Device* ,
    ID3D11DeviceContext* ctx,
    D3D11StateGuard& guard,
    ID3D11ShaderResourceView* src_srv,
    ID3D11UnorderedAccessView* dst_uav,
    uint32_t w,
    uint32_t h,
    int frame,
    double obj_time,
    const Mpm2DParams& p,
    int& out_draws) {

    const uint32_t count    = std::clamp(p.particle_count, kMinMpmParticles, kMaxMpmParticles);
    const uint32_t grid_res = sanitize_mpm_grid_res(p.grid_res);
    const uint32_t splat_res = grid_res * 2u;
    const int target_frame  = (std::max)(frame, 0);
    const uint32_t mat_id   = static_cast<uint32_t>(clamp_i(p.material_id, 0, 3));

    MpmSimState* sim = get_or_create_mpm_sim_locked(p.sim_id, count, grid_res);
    if (!sim) return false;

    struct ScopedMpmPin {
        MpmSimState* ptr = nullptr;
        explicit ScopedMpmPin(MpmSimState* s) noexcept : ptr(s) { if (ptr) ptr->in_use = true; }
        ~ScopedMpmPin() noexcept { if (ptr) ptr->in_use = false; }
        ScopedMpmPin(const ScopedMpmPin&) = delete;
        ScopedMpmPin& operator=(const ScopedMpmPin&) = delete;
    } mpm_pin(sim);

    const float fixed_dt = clamp_f(p.dt, 0.004f, 0.05f);
    static constexpr float kBaseE[4]  = { 10.0f, 16.0f, 20.0f, 24.0f };
    static constexpr float kBaseNu[4] = { 0.20f, 0.25f, 0.20f, 0.25f };
    const float young_e = kBaseE[mat_id] * clamp_f(p.stiffness, 0.1f, 4.0f);
    const float nu      = kBaseNu[mat_id];
    const float mu0     = young_e / (2.0f * (1.0f + nu));
    const float lam0    = (young_e * nu) / ((1.0f + nu) * (1.0f - 2.0f * nu));
    const float c_wave  = std::sqrt((std::max)(lam0 + 2.0f * mu0, 1.0f));
    const float dx      = 1.0f / static_cast<float>(grid_res);
    const float dt_cfl  = 0.32f * dx / (std::max)(c_wave, 0.5f);
    const int   min_ss  = (grid_res >= 256u) ? 12 : 8;
    const int   max_ss  = (grid_res >= 256u) ? 36 : 24;
    const int   auto_ss = clamp_i(static_cast<int>(std::ceil(fixed_dt / dt_cfl)), min_ss, max_ss);
    const int   substeps = (p.substeps > 0) ? clamp_i(p.substeps, 4, 48) : auto_ss;
    const float dt_sub   = fixed_dt / static_cast<float>(substeps);

    const uint64_t cfg_hash = hash_mpm_init_config(p, grid_res);
    bool need_init = p.reset || (sim->last_frame < 0) || (sim->config_hash != cfg_hash);
    if (need_init) {
        m_vram_used_bytes = (m_vram_used_bytes >= sim->snap_bytes) ? (m_vram_used_bytes - sim->snap_bytes) : 0;
        sim->snapshots.clear();
        sim->snap_bytes  = 0;
        sim->config_hash = cfg_hash;
    } else if (target_frame < sim->last_frame) {
        if (!restore_nearest_mpm_snapshot_locked(ctx, *sim, target_frame)) {
            need_init = true;
        }
    }

    ID3D11ShaderResourceView* effective_src = src_srv ? src_srv : m_dummy_rgba_srv.Get();
    const bool has_real_src = (src_srv != nullptr && src_srv != m_dummy_rgba_srv.Get());
    uint32_t collect_gw = 1u;
    uint32_t collect_gh = 1u;
    if (((need_init && p.emitter_shape == 3) || p.source_follow > 0.f) && has_real_src) {
        if (!collect_layer_pixels_locked(ctx, guard, effective_src, w, h, collect_gw, collect_gh)) return false;
        out_draws += 2;
    } else if (need_init && ensure_emit_collector_locked()) {
        const UINT zeros[4] = { 0u, 0u, 0u, 0u };
        ctx->ClearUnorderedAccessViewUint(m_emit_counter_uav.Get(), zeros);
    }

    CBMpm2D cb{};
    cb.particle_count  = count;
    cb.material_id     = mat_id;
    cb.emitter_shape   = static_cast<uint32_t>(clamp_i(p.emitter_shape, 0, 3));
    cb.seed            = p.seed;
    cb.step_index      = static_cast<uint32_t>(target_frame);
    cb.width           = w;
    cb.height          = h;
    cb.tonemap_mode    = static_cast<uint32_t>(clamp_i(p.tonemap_mode, 0, 3));
    cb.dt_sub          = dt_sub;
    cb.gravity_x       = clamp_f(p.gravity_x, -25.0f, 25.0f);
    cb.gravity_y       = clamp_f(p.gravity_y, -25.0f, 25.0f);
    cb.young_e         = young_e;
    cb.poisson_nu      = nu;
    cb.viscosity       = clamp_f(p.viscosity, 0.0f, 2.0f);
    cb.friction_sin    = std::sin(clamp_f(p.friction_deg, 10.0f, 60.0f) * kDegToRad);
    cb.hardening       = 8.0f;
    cb.theta_c         = 0.025f;
    cb.theta_s         = 0.0075f;
    cb.particle_radius = clamp_f(p.particle_radius, 0.35f, 3.0f);
    cb.hdr_intensity   = clamp_f(p.hdr_intensity, 0.05f, 16.0f);
    cb.col_a_comp[0]   = clamp_f(p.col_a[0], 0.0f, 16.0f);
    cb.col_a_comp[1]   = clamp_f(p.col_a[1], 0.0f, 16.0f);
    cb.col_a_comp[2]   = clamp_f(p.col_a[2], 0.0f, 16.0f);
    cb.col_a_comp[3]   = p.composite_src ? 1.0f : 0.0f;
    cb.col_b_obs[0]    = clamp_f(p.col_b[0], 0.0f, 16.0f);
    cb.col_b_obs[1]    = clamp_f(p.col_b[1], 0.0f, 16.0f);
    cb.col_b_obs[2]    = clamp_f(p.col_b[2], 0.0f, 16.0f);
    cb.col_b_obs[3]    = p.use_obstacle ? 1.0f : 0.0f;
    cb.misc_params[0]  = clamp_f(p.vortex_strength, -12.0f, 12.0f);
    cb.misc_params[1]  = safe_finite_f(obj_time, 0.0f);
    cb.misc_params[2]  = clamp_f(p.wall_friction, 0.0f, 1.0f);
    cb.misc_params[3]  = has_real_src ? 1.0f : 0.0f;
    cb.grid_res        = grid_res;
    cb.splat_res       = splat_res;
    cb.collect_gw      = collect_gw;
    cb.collect_gh      = collect_gh;
    cb.follow = has_real_src ? clamp_f(p.source_follow,0.f,1.f) : 0.f;
    ID3D11ShaderResourceView* inputs[3] = {effective_src,m_emit_samples_srv.Get(),m_emit_counter_srv.Get()};

    ID3D11Buffer* cb0 = m_cb_dynamic.Get();
    ID3D11SamplerState* samp0 = m_samp_linear_clamp.Get();
    const uint32_t pt_groups   = div_ceil_u32(count, 64u);
    const uint32_t grid_groups = (grid_res * grid_res) / 64u;
    const UINT zeros[4] = { 0u, 0u, 0u, 0u };

    if (need_init) {
        guard.unbind_compute_io();
        cb.step_index = 0u;
        if (!update_cb_locked(ctx, &cb, sizeof(cb))) return false;
        ctx->CSSetShader(m_cs_mpm_init.Get(), nullptr, 0);
        ctx->CSSetConstantBuffers(0, 1, &cb0);
        ctx->CSSetSamplers(0, 1, &samp0);
        ID3D11ShaderResourceView* init_srvs[3] = {
            effective_src,
            m_emit_samples_srv ? m_emit_samples_srv.Get() : nullptr,
            m_emit_counter_srv ? m_emit_counter_srv.Get() : nullptr
        };
        ctx->CSSetShaderResources(0, 3, init_srvs);
        ID3D11UnorderedAccessView* u0[1] = { sim->pt_uav.Get() };
        ctx->CSSetUnorderedAccessViews(0, 1, u0, nullptr);
        ctx->Dispatch(pt_groups, 1u, 1u);
        guard.unbind_compute_io();
        sim->last_frame = 0;
        ++out_draws;
    }

    // Do not label a partial simulation as the requested frame.
    const int64_t start_f = int64_t(sim->last_frame) + 1;

    if (start_f <= target_frame) {
        guard.unbind_compute_io();
        ctx->CSSetConstantBuffers(0, 1, &cb0);
        ctx->CSSetSamplers(0, 1, &samp0);
        ctx->CSSetShaderResources(0, 3, inputs);
        ID3D11UnorderedAccessView* sim_uavs[3] = {
            sim->pt_uav.Get(), sim->grid_uav.Get(), sim->gvel_uav.Get()
        };
        ctx->CSSetUnorderedAccessViews(0, 3, sim_uavs, nullptr);

        for (int64_t step = start_f; step <= target_frame; ++step) {
            const int f = static_cast<int>(step);
            cb.step_index = static_cast<uint32_t>(f);
            if (!update_cb_locked(ctx, &cb, sizeof(cb))) {
                guard.unbind_compute_io();
                return false;
            }
            for (int ss = 0; ss < substeps; ++ss) {
                ctx->ClearUnorderedAccessViewUint(sim->grid_uav.Get(), zeros);
                ctx->CSSetShader(m_cs_mpm_p2g.Get(), nullptr, 0);
                ctx->Dispatch(pt_groups, 1u, 1u);
                ctx->CSSetShader(m_cs_mpm_grid.Get(), nullptr, 0);
                ctx->Dispatch(grid_groups, 1u, 1u);
                ctx->CSSetShader(m_cs_mpm_g2p.Get(), nullptr, 0);
                ctx->Dispatch(pt_groups, 1u, 1u);
                out_draws += 3;
            }
            sim->last_frame = f;

            if (f > 0 && (f % MpmSimState::kSnapInterval) == 0 && count <= MpmSimState::kMaxSnapCount) {
                guard.unbind_compute_io();
                save_mpm_snapshot_locked(ctx, *sim, f);
                if (f < target_frame) {
                    ctx->CSSetConstantBuffers(0, 1, &cb0);
                    ctx->CSSetSamplers(0, 1, &samp0);
                    ctx->CSSetShaderResources(0, 3, inputs);
                    ctx->CSSetUnorderedAccessViews(0, 3, sim_uavs, nullptr);
                }
            }
        }
        guard.unbind_compute_io();
    }

    // Splat particles to dynamic 256^2..512^2 density+RGB field -> resolve shaded HDR surface onto dst_uav
    cb.step_index = static_cast<uint32_t>(target_frame);
    if (!update_cb_locked(ctx, &cb, sizeof(cb))) return false;

    guard.unbind_compute_io();
    ctx->ClearUnorderedAccessViewUint(sim->splat_uav.Get(), zeros);
    ID3D11UnorderedAccessView* splat_uavs[4] = {
        sim->pt_uav.Get(), nullptr, nullptr, sim->splat_uav.Get()
    };
    ctx->CSSetShaderResources(0, 3, inputs);
    ctx->CSSetShader(m_cs_mpm_splat.Get(), nullptr, 0);
    ctx->CSSetConstantBuffers(0, 1, &cb0);
    ctx->CSSetUnorderedAccessViews(0, 4, splat_uavs, nullptr);
    ctx->Dispatch(pt_groups, 1u, 1u);
    guard.unbind_compute_io();

    ID3D11ShaderResourceView* res_srvs[4] = {
        effective_src, nullptr, nullptr, sim->splat_srv.Get()
    };
    ctx->CSSetShader(m_cs_mpm_resolve.Get(), nullptr, 0);
    ctx->CSSetConstantBuffers(0, 1, &cb0);
    ctx->CSSetShaderResources(0, 4, res_srvs);
    ctx->CSSetUnorderedAccessViews(4, 1, &dst_uav, nullptr);
    ctx->Dispatch(div_ceil_u32(w, 8u), div_ceil_u32(h, 8u), 1u);
    guard.unbind_compute_io();
    out_draws += 2;
    return true;
}

bool VolGpuEngine::execute_command(ID3D11Texture2D* obj_tex, int frame, double obj_time, const VolCommand& cmd) {
    if (!obj_tex || cmd.op == VolOp::None) return false;

    ensure_bus_registered();
    const double cpu_t0_us = qpc_now_us();

    D3D11_TEXTURE2D_DESC desc{};
    obj_tex->GetDesc(&desc);
    if (desc.Width == 0 || desc.Height == 0 || desc.Width > kMaxTextureDim || desc.Height > kMaxTextureDim) {
        return false;
    }
    if (desc.SampleDesc.Count != 1 || desc.ArraySize != 1) {
        log_warn(L"ParticleFX: MSAA or texture array input skipped safely");
        return false;
    }
    if (!is_supported_color_format(desc.Format)) {
        log_warn(L"ParticleFX: unsupported texture DXGI_FORMAT skipped safely");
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

    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    if (!ensure_device_locked(dev.Get())) {
        return false;
    }

    D3D11StateGuard state_guard(ctx.Get());

    if (m_pending_flush.exchange(false, std::memory_order_acq_rel)) {
        state_guard.flush_vram_reclaim();
    }

    const bool timer_started = m_gpu_timer.begin(dev.Get(), ctx.Get());
    int draws = 0;
    bool ok = false;

    if (cmd.op == VolOp::Particles) {
        ok = run_particles_locked(dev.Get(), ctx.Get(), state_guard, obj_tex, desc, frame, obj_time, cmd.particles, draws);
    } else {
        ScopedTex src_copy;
        ID3D11ShaderResourceView* src_srv = m_dummy_rgba_srv.Get();
        const bool needs_src =
            (cmd.op == VolOp::VolClouds    && (cmd.clouds.composite_src || cmd.clouds.source_mode)) ||
            (cmd.op == VolOp::VolFireSmoke && (cmd.fire_smoke.composite_src || cmd.fire_smoke.source_mode)) ||
            (cmd.op == VolOp::VolFogRays) ||
            (cmd.op == VolOp::MlsMpm2D     && (cmd.mpm_2d.composite_src || cmd.mpm_2d.use_obstacle || cmd.mpm_2d.emitter_shape == 3 || cmd.mpm_2d.source_follow > 0.f));

        if (needs_src) {
            src_copy = acquire_tex_locked(desc.Width, desc.Height, desc.Format);
            if (!src_copy) {
                if (timer_started) m_gpu_timer.end(ctx.Get());
                return false;
            }
            ctx->CopySubresourceRegion(src_copy->tex.Get(), 0, 0, 0, 0, obj_tex, 0, nullptr);
            src_srv = src_copy->srv.Get();
        }

        ComPtr<ID3D11UnorderedAccessView> direct_uav;
        ScopedTex fallback_dst;
        ID3D11UnorderedAccessView* dst_uav = nullptr;

        if ((desc.BindFlags & D3D11_BIND_UNORDERED_ACCESS) != 0 && desc.SampleDesc.Count == 1) {
            if (SUCCEEDED(dev->CreateUnorderedAccessView(obj_tex, nullptr, direct_uav.GetAddressOf()))) {
                dst_uav = direct_uav.Get();
            }
        }
        if (!dst_uav) {
            fallback_dst = acquire_tex_locked(desc.Width, desc.Height, desc.Format);
            if (!fallback_dst) {
                if (timer_started) m_gpu_timer.end(ctx.Get());
                return false;
            }
            dst_uav = fallback_dst->uav.Get();
        }

        switch (cmd.op) {
            case VolOp::VolClouds:
                ok = run_vol_clouds_locked(dev.Get(), ctx.Get(), state_guard, src_srv, dst_uav,
                                           desc.Width, desc.Height, frame, obj_time, cmd.clouds, draws);
                break;
            case VolOp::VolFireSmoke:
                ok = run_vol_fire_smoke_locked(dev.Get(), ctx.Get(), state_guard, src_srv, dst_uav,
                                               desc.Width, desc.Height, frame, obj_time, cmd.fire_smoke, draws);
                break;
            case VolOp::VolFogRays:
                ok = run_vol_fog_rays_locked(dev.Get(), ctx.Get(), state_guard, src_srv, dst_uav,
                                             desc.Width, desc.Height, frame, obj_time, cmd.fog_rays, draws);
                break;
            case VolOp::MlsMpm2D:
                ok = run_mpm_2d_locked(dev.Get(), ctx.Get(), state_guard, src_srv, dst_uav,
                                       desc.Width, desc.Height, frame, obj_time, cmd.mpm_2d, draws);
                break;
            default:
                ok = true;
                break;
        }

        if (ok && fallback_dst) {
            state_guard.unbind_compute_io();
            ctx->CopySubresourceRegion(obj_tex, 0, 0, 0, 0, fallback_dst->tex.Get(), 0, nullptr);
        }
    }

    const double gpu_ms = timer_started ? m_gpu_timer.end(ctx.Get()) : m_gpu_timer.poll(ctx.Get());
    m_last_gpu_ms.store(gpu_ms, std::memory_order_relaxed);

    if (ok) {
        m_last_meta.struct_size = static_cast<uint32_t>(sizeof(Aul2AovMeta));
        m_last_meta.frame_id    = static_cast<uint64_t>((std::max)(frame, 0));
        m_last_meta.width       = desc.Width;
        m_last_meta.height      = desc.Height;
        m_last_meta.flags       = aul2box_bus::kAovFlagValid;
        m_last_meta.gpu_time_ms = gpu_ms;
        m_has_meta              = true;
    }

    if (m_pending_flush.exchange(false, std::memory_order_acq_rel)) {
        state_guard.flush_vram_reclaim();
    }

    const double cpu_us = (std::max)(qpc_now_us() - cpu_t0_us, 0.0);
    aul2box_bus::report_gpu_metrics(
        "ParticleFX", cpu_us, gpu_ms,
        static_cast<double>(m_vram_used_bytes) / 1024.0,
        draws, 0);

    return ok;
}

}
