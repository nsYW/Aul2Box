#include "gpu_engine.hpp"
#include "d3d11_state_guard.hpp"
#include "../../PublicSDK/aul2box_bus.hpp"

#include "../shaders/generated/pt_init_dxbc.hpp"
#include "../shaders/generated/pt_step_dxbc.hpp"
#include "../shaders/generated/pt_sort_dxbc.hpp"
#include "../shaders/generated/pt_draw_vs_dxbc.hpp"
#include "../shaders/generated/pt_draw_ps_dxbc.hpp"
#include "../shaders/generated/vol_clouds_dxbc.hpp"
#include "../shaders/generated/vol_fire_smoke_dxbc.hpp"
#include "../shaders/generated/vol_fog_rays_dxbc.hpp"
#include "../shaders/generated/mpm_2d_dxbc.hpp"

namespace volfx {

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

    float    cam_pos_pad[4];
    float    cam_fwd_pad[4];
};
static_assert(sizeof(CBParticleInit) == 80 && sizeof(CBParticleInit) % 16 == 0);

struct alignas(16) CBParticleStep {
    uint32_t   particle_count;
    uint32_t   pow2_count;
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

    float      cam_pos_pad[4];
    float      cam_fwd_pad[4];
    XMFLOAT4X4 view_proj;
};
static_assert(sizeof(CBParticleStep) == 192 && sizeof(CBParticleStep) % 16 == 0);

struct alignas(16) CBBitonicSort {
    uint32_t count_pow2;
    uint32_t stage_k;
    uint32_t step_j;
    uint32_t pass_mode;
};
static_assert(sizeof(CBBitonicSort) == 16 && sizeof(CBBitonicSort) % 16 == 0);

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
    uint32_t stbn_params[4];
};
static_assert(sizeof(CBVolClouds) == 112 && sizeof(CBVolClouds) % 16 == 0);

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
};
static_assert(sizeof(CBVolFireSmoke) == 64 && sizeof(CBVolFireSmoke) % 16 == 0);

struct alignas(16) CBVolFogRays {
    uint32_t width;
    uint32_t height;
    uint32_t march_steps;
    uint32_t depth_source_type; // 0 = none, 1 = Mesh3D linear meters, 2 = SmartFX normalized near=1..far=0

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
};
static_assert(sizeof(CBMpm2D) == 128 && sizeof(CBMpm2D) % 16 == 0);

uint64_t hash_mpm_init_config(const Mpm2DParams& p) noexcept {
    uint64_t h = 14695981039346656037ULL;
    auto mix_u32 = [&](uint32_t v) {
        h ^= static_cast<uint64_t>(v);
        h *= 1099511628211ULL;
    };
    mix_u32(p.particle_count);
    mix_u32(static_cast<uint32_t>(p.material_id));
    mix_u32(static_cast<uint32_t>(p.emitter_shape));
    mix_u32(p.seed);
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
    XMFLOAT4X4 view_proj_t{};
};

CameraBasis build_orbit_camera(
    uint32_t w, uint32_t h,
    float yaw_deg, float pitch_deg, float orbit_speed_deg,
    float dist, float fov_deg, float sim_time) noexcept {

    CameraBasis cb{};
    const float aspect = static_cast<float>(w) / static_cast<float>((std::max)(h, 1u));
    const float yaw   = (yaw_deg + orbit_speed_deg * sim_time) * kDegToRad;
    const float pitch = clamp_f(pitch_deg, -85.0f, 85.0f) * kDegToRad;
    const float r     = clamp_f(dist, 0.5f, 80.0f);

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
    XMMATRIX proj = XMMatrixPerspectiveFovRH(clamp_f(fov_deg, 12.0f, 125.0f) * kDegToRad, aspect, 0.05f, 200.0f);
    XMMATRIX vp_t = XMMatrixTranspose(XMMatrixMultiply(view, proj));

    XMStoreFloat3(&cb.pos, eye);
    XMStoreFloat3(&cb.right, right);
    XMStoreFloat3(&cb.up, up);
    XMStoreFloat3(&cb.fwd, fwd);
    XMStoreFloat4x4(&cb.view_proj_t, vp_t);
    return cb;
}

using FnGetLastDepthSRV = ID3D11ShaderResourceView* (*)();

ComPtr<ID3D11ShaderResourceView> acquire_module_depth_srv(
    const wchar_t* mod_name, const char* fn_name, ID3D11Device* expected_dev) noexcept {
    if (!expected_dev) return {};
    HMODULE hmod = GetModuleHandleW(mod_name);
    if (!hmod) return {};
    auto fn = reinterpret_cast<FnGetLastDepthSRV>(GetProcAddress(hmod, fn_name));
    if (!fn) return {};
    ComPtr<ID3D11ShaderResourceView> owned;
    // Bus ABI v1.1+: producer calls AddRef() under its internal mutex; Attach adopts without double-AddRef.
    owned.Attach(fn());
    if (!owned) return {};
    ComPtr<ID3D11Device> srv_dev;
    owned->GetDevice(srv_dev.GetAddressOf());
    if (srv_dev.Get() != expected_dev) {
        return {};
    }
    return owned;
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
    if (GetModuleHandleW(L"SmartFX.aux2") && GetProcAddress(GetModuleHandleW(L"SmartFX.aux2"), "SmartFX_GetLastDepthSRV")) {
        return true;
    }
    if (GetModuleHandleW(L"Mesh3D.aux2") && GetProcAddress(GetModuleHandleW(L"Mesh3D.aux2"), "Mesh3D_GetLastDepthSRV")) {
        return true;
    }
    return false;
}

void VolGpuEngine::release_sim(int64_t sim_id) {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    bool removed = false;
    auto it = m_particle_sims.find(sim_id);
    if (it != m_particle_sims.end()) {
        uint64_t b = it->second->vram_bytes;
        m_vram_used_bytes = (m_vram_used_bytes >= b) ? (m_vram_used_bytes - b) : 0;
        m_particle_sims.erase(it);
        removed = true;
    }
    auto mit = m_mpm_sims.find(sim_id);
    if (mit != m_mpm_sims.end()) {
        uint64_t b = mit->second->vram_bytes;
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

void VolGpuEngine::shutdown() {
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    release_device_resources_locked();
}

void VolGpuEngine::clear_vram_pool_locked() {
    m_scratch_pool.clear();
    m_particle_sims.clear();
    m_mpm_sims.clear();
    m_vram_used_bytes = 0;
}

void VolGpuEngine::release_device_resources_locked() {
    clear_vram_pool_locked();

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
    m_cs_vol_clouds.Reset();
    m_ps_pt_draw.Reset();
    m_vs_pt_draw.Reset();
    m_cs_pt_sort.Reset();
    m_cs_pt_step.Reset();
    m_cs_pt_init.Reset();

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
        make_cs(g_pt_init_cs_dxbc,        sizeof(g_pt_init_cs_dxbc),        m_cs_pt_init) &&
        make_cs(g_pt_step_cs_dxbc,        sizeof(g_pt_step_cs_dxbc),        m_cs_pt_step) &&
        make_cs(g_pt_sort_cs_dxbc,        sizeof(g_pt_sort_cs_dxbc),        m_cs_pt_sort) &&
        SUCCEEDED(dev->CreateVertexShader(g_pt_draw_vs_dxbc, sizeof(g_pt_draw_vs_dxbc), nullptr, m_vs_pt_draw.GetAddressOf())) &&
        SUCCEEDED(dev->CreatePixelShader(g_pt_draw_ps_dxbc,  sizeof(g_pt_draw_ps_dxbc),  nullptr, m_ps_pt_draw.GetAddressOf())) &&
        make_cs(g_vol_clouds_cs_dxbc,     sizeof(g_vol_clouds_cs_dxbc),     m_cs_vol_clouds) &&
        make_cs(g_vol_fire_smoke_cs_dxbc, sizeof(g_vol_fire_smoke_cs_dxbc), m_cs_vol_fire_smoke) &&
        make_cs(g_vol_fog_rays_cs_dxbc,   sizeof(g_vol_fog_rays_cs_dxbc),   m_cs_vol_fog_rays) &&
        make_cs(g_mpm_2d_init_cs_dxbc,    sizeof(g_mpm_2d_init_cs_dxbc),    m_cs_mpm_init) &&
        make_cs(g_mpm_2d_p2g_cs_dxbc,     sizeof(g_mpm_2d_p2g_cs_dxbc),     m_cs_mpm_p2g) &&
        make_cs(g_mpm_2d_grid_cs_dxbc,    sizeof(g_mpm_2d_grid_cs_dxbc),    m_cs_mpm_grid) &&
        make_cs(g_mpm_2d_g2p_cs_dxbc,     sizeof(g_mpm_2d_g2p_cs_dxbc),     m_cs_mpm_g2p) &&
        make_cs(g_mpm_2d_splat_cs_dxbc,   sizeof(g_mpm_2d_splat_cs_dxbc),   m_cs_mpm_splat) &&
        make_cs(g_mpm_2d_resolve_cs_dxbc, sizeof(g_mpm_2d_resolve_cs_dxbc), m_cs_mpm_resolve);

    if (!ok) {
        log_error(L"ParticleFX failed to create one or more precompiled DXBC shaders");
        release_device_resources_locked();
        return false;
    }

    m_device_ready = true;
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

        if (!m_particle_sims.empty()) {
            auto oldest_it = m_particle_sims.end();
            for (auto it = m_particle_sims.begin(); it != m_particle_sims.end(); ++it) {
                if (it->second->in_use) continue;
                if (oldest_it == m_particle_sims.end() || it->second->last_tick < oldest_it->second->last_tick) {
                    oldest_it = it;
                }
            }
            if (oldest_it != m_particle_sims.end()) {
                uint64_t b = oldest_it->second->vram_bytes;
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
                uint64_t b = oldest_m->second->vram_bytes;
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

VolGpuEngine::ParticleSimState* VolGpuEngine::get_or_create_sim_locked(
    int64_t sim_id, uint32_t count, uint32_t pow2_count) {
    ++m_tick;
    auto it = m_particle_sims.find(sim_id);
    if (it != m_particle_sims.end()) {
        auto* s = it->second.get();
        if (s->particle_count == count && s->pow2_count == pow2_count && s->pt_buf && s->sort_buf) {
            s->last_tick = m_tick;
            return s;
        }
        uint64_t old_b = s->vram_bytes;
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
        uint64_t b = oldest_it->second->vram_bytes;
        m_vram_used_bytes = (m_vram_used_bytes >= b) ? (m_vram_used_bytes - b) : 0;
        m_particle_sims.erase(oldest_it);
    }

    const uint64_t pt_bytes   = static_cast<uint64_t>(count) * kGpuParticleBytes;
    const uint64_t sort_bytes = static_cast<uint64_t>(pow2_count) * kSortEntryBytes;
    const uint64_t total_b    = pt_bytes + sort_bytes;

    evict_vram_to_budget_locked(total_b);

    auto sim = std::make_unique<ParticleSimState>();
    sim->sim_id         = sim_id;
    sim->particle_count = count;
    sim->pow2_count     = pow2_count;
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
        srvd.Buffer.NumElements  = pow2_count;

        D3D11_UNORDERED_ACCESS_VIEW_DESC uavd{};
        uavd.Format              = DXGI_FORMAT_UNKNOWN;
        uavd.ViewDimension       = D3D11_UAV_DIMENSION_BUFFER;
        uavd.Buffer.FirstElement = 0;
        uavd.Buffer.NumElements  = pow2_count;

        if (FAILED(m_device->CreateBuffer(&bd, nullptr, sim->sort_buf.GetAddressOf())) ||
            FAILED(m_device->CreateShaderResourceView(sim->sort_buf.Get(), &srvd, sim->sort_srv.GetAddressOf())) ||
            FAILED(m_device->CreateUnorderedAccessView(sim->sort_buf.Get(), &uavd, sim->sort_uav.GetAddressOf()))) {
            return nullptr;
        }
    }

    m_vram_used_bytes += total_b;
    ParticleSimState* raw = sim.get();
    m_particle_sims.emplace(sim_id, std::move(sim));
    return raw;
}

void VolGpuEngine::save_sim_snapshot_locked(ID3D11DeviceContext* ctx, ParticleSimState& sim, int frame) {
    if (frame <= 0 || sim.particle_count > ParticleSimState::kMaxSnapCount) return;

    const uint64_t blob_bytes = static_cast<uint64_t>(sim.particle_count) * kGpuParticleBytes;
    if (blob_bytes > ParticleSimState::kMaxSnapBudgetB) return;

    for (const auto& sn : sim.snapshots) {
        if (sn.frame == frame) return;
    }

    if (!sim.staging_read) {
        D3D11_BUFFER_DESC sbd{};
        sbd.ByteWidth      = static_cast<UINT>(blob_bytes);
        sbd.Usage          = D3D11_USAGE_STAGING;
        sbd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(m_device->CreateBuffer(&sbd, nullptr, sim.staging_read.GetAddressOf()))) {
            return;
        }
    }

    ctx->CopyResource(sim.staging_read.Get(), sim.pt_buf.Get());
    D3D11_MAPPED_SUBRESOURCE map{};
    if (FAILED(ctx->Map(sim.staging_read.Get(), 0, D3D11_MAP_READ, 0, &map))) {
        return;
    }

    ParticleCpuSnapshot snap{};
    snap.frame = frame;
    snap.bytes = blob_bytes;
    snap.pt_blob.resize(static_cast<size_t>(blob_bytes));
    std::memcpy(snap.pt_blob.data(), map.pData, static_cast<size_t>(blob_bytes));
    ctx->Unmap(sim.staging_read.Get(), 0);

    while (!sim.snapshots.empty() &&
           (sim.snapshots.size() >= ParticleSimState::kMaxSnapshots ||
            sim.snap_bytes + blob_bytes > ParticleSimState::kMaxSnapBudgetB)) {
        sim.snap_bytes = (sim.snap_bytes >= sim.snapshots.front().bytes)
            ? (sim.snap_bytes - sim.snapshots.front().bytes) : 0;
        sim.snapshots.erase(sim.snapshots.begin());
    }

    sim.snap_bytes += blob_bytes;
    sim.snapshots.push_back(std::move(snap));
}

bool VolGpuEngine::restore_nearest_snapshot_locked(ID3D11DeviceContext* ctx, ParticleSimState& sim, int target_frame) {
    const ParticleCpuSnapshot* best = nullptr;
    for (const auto& sn : sim.snapshots) {
        if (sn.frame <= target_frame && (!best || sn.frame > best->frame)) {
            best = &sn;
        }
    }
    if (!best || best->pt_blob.size() != static_cast<size_t>(sim.particle_count) * kGpuParticleBytes) {
        return false;
    }

    ctx->UpdateSubresource(sim.pt_buf.Get(), 0, nullptr, best->pt_blob.data(), 0, 0);
    sim.last_frame = best->frame;
    return true;
}

bool VolGpuEngine::run_bitonic_sort_locked(
    ID3D11DeviceContext* ctx,
    D3D11StateGuard& guard,
    ID3D11UnorderedAccessView* sort_uav,
    uint32_t pow2_count) {
    if (pow2_count < 512u || !sort_uav) return false;

    guard.unbind_compute_io();
    ctx->CSSetShader(m_cs_pt_sort.Get(), nullptr, 0);
    ID3D11Buffer* cb0 = m_cb_dynamic.Get();
    ctx->CSSetConstantBuffers(0, 1, &cb0);
    ID3D11UnorderedAccessView* uavs[1] = { sort_uav };
    ctx->CSSetUnorderedAccessViews(0, 1, uavs, nullptr);

    const uint32_t groups_512 = div_ceil_u32(pow2_count, 512u);
    const uint32_t groups_256 = div_ceil_u32(pow2_count, 256u);

    {
        CBBitonicSort cb{ pow2_count, 512u, 256u, 0u };
        if (!update_cb_locked(ctx, &cb, sizeof(cb))) return false;
        ctx->Dispatch(groups_512, 1u, 1u);
    }

    for (uint32_t k = 1024u; k <= pow2_count; k <<= 1u) {
        for (uint32_t j = k >> 1u; j >= 512u; j >>= 1u) {
            CBBitonicSort cb{ pow2_count, k, j, 1u };
            if (!update_cb_locked(ctx, &cb, sizeof(cb))) return false;
            ctx->Dispatch(groups_256, 1u, 1u);
        }
        CBBitonicSort cb{ pow2_count, k, 256u, 2u };
        if (!update_cb_locked(ctx, &cb, sizeof(cb))) return false;
        ctx->Dispatch(groups_512, 1u, 1u);
    }

    guard.unbind_compute_io();
    return true;
}

VolGpuEngine::ExternalDepthRef VolGpuEngine::discover_external_depth_srv_locked(ID3D11Device* dev) const noexcept {
    ExternalDepthRef out{};
    if (!dev) return out;
    if (auto s = acquire_module_depth_srv(L"Mesh3D.aux2", "Mesh3D_GetLastDepthSRV", dev)) {
        out.srv         = std::move(s);
        out.source_type = 1u; // Mesh3D linear meters
        return out;
    }
    if (auto s = acquire_module_depth_srv(L"SmartFX.aux2", "SmartFX_GetLastDepthSRV", dev)) {
        out.srv         = std::move(s);
        out.source_type = 2u; // SmartFX normalized (near=1..far=0)
        return out;
    }
    return out;
}

bool VolGpuEngine::run_particles_locked(
    ID3D11Device* dev,
    ID3D11DeviceContext* ctx,
    D3D11StateGuard& guard,
    ID3D11Texture2D* obj_tex,
    const D3D11_TEXTURE2D_DESC& obj_desc,
    int frame,
    double ,
    const ParticleParams& p) {

    const uint32_t count = std::clamp(p.particle_count, kMinParticles, kMaxParticles);
    const uint32_t pow2_count = next_pow2_u32(count);
    const int target_frame = (std::max)(frame, 0);

    ParticleSimState* sim = get_or_create_sim_locked(p.sim_id, count, pow2_count);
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
    if (p.emitter_shape == 4 || p.use_obstacle) {
        src_copy = acquire_tex_locked(obj_desc.Width, obj_desc.Height, obj_desc.Format);
        if (src_copy) {
            ctx->CopySubresourceRegion(src_copy->tex.Get(), 0, 0, 0, 0, obj_tex, 0, nullptr);
            src_srv = src_copy->srv.Get();
            src_w   = obj_desc.Width;
            src_h   = obj_desc.Height;
        }
    }

    const uint64_t cfg_hash = hash_particle_init_config(p);
    bool need_init = p.reset || (sim->last_frame < 0) || (sim->config_hash != cfg_hash);
    if (need_init) {
        sim->snapshots.clear();
        sim->snap_bytes = 0;
        sim->config_hash = cfg_hash;
    } else if (target_frame < sim->last_frame) {
        if (!restore_nearest_snapshot_locked(ctx, *sim, target_frame)) {
            need_init = true;
        }
    }

    const uint32_t groups_pow2 = div_ceil_u32(pow2_count, 256u);
    ID3D11Buffer* cb0 = m_cb_dynamic.Get();
    ID3D11SamplerState* samp0 = m_samp_linear_clamp.Get();

    if (need_init) {
        guard.unbind_compute_io();
        CBParticleInit cb{};
        cb.particle_count = count;
        cb.pow2_count     = pow2_count;
        cb.emitter_shape  = static_cast<uint32_t>(clamp_i(p.emitter_shape, 0, 4));
        cb.seed           = p.seed;
        cb.emit_radius    = clamp_f(p.emit_radius, 0.05f, 30.0f);
        cb.init_speed     = clamp_f(p.init_speed, 0.0f, 30.0f);
        cb.life_sec       = clamp_f(p.life_sec, 0.2f, 120.0f);
        cb.base_size      = clamp_f(p.particle_size, 0.002f, 2.0f);
        cb.src_w          = src_w;
        cb.src_h          = src_h;
        cb.stagger_age    = clamp_f(p.stagger_age, 0.0f, 1.0f);
        cb.aspect         = aspect;
        cb.cam_pos_pad[0] = cam.pos.x;
        cb.cam_pos_pad[1] = cam.pos.y;
        cb.cam_pos_pad[2] = cam.pos.z;
        cb.cam_fwd_pad[0] = cam.fwd.x;
        cb.cam_fwd_pad[1] = cam.fwd.y;
        cb.cam_fwd_pad[2] = cam.fwd.z;

        if (!update_cb_locked(ctx, &cb, sizeof(cb))) return false;
        ctx->CSSetShader(m_cs_pt_init.Get(), nullptr, 0);
        ctx->CSSetConstantBuffers(0, 1, &cb0);
        ctx->CSSetShaderResources(0, 1, &src_srv);
        ID3D11UnorderedAccessView* uavs[2] = { sim->pt_uav.Get(), sim->sort_uav.Get() };
        ctx->CSSetUnorderedAccessViews(0, 2, uavs, nullptr);
        ctx->Dispatch(groups_pow2, 1u, 1u);
        guard.unbind_compute_io();
        sim->last_frame = 0;
    }

    // 2. Deterministic Forward Verlet Stepping from sim->last_frame + 1 .. target_frame
    const int kMaxCatchupSteps = 120;
    int start_f = sim->last_frame + 1;
    if (target_frame - start_f + 1 > kMaxCatchupSteps) {
        start_f = target_frame - kMaxCatchupSteps + 1;
    }

    auto dispatch_step = [&](int step_f, float step_dt) -> bool {
        CBParticleStep cb{};
        cb.particle_count  = count;
        cb.pow2_count      = pow2_count;
        cb.emitter_shape   = static_cast<uint32_t>(clamp_i(p.emitter_shape, 0, 4));
        cb.seed            = p.seed;
        cb.step_index      = static_cast<uint32_t>((std::max)(step_f, 0));
        cb.attractor_type  = static_cast<uint32_t>(clamp_i(p.attractor_type, 0, 4));
        cb.floor_enabled   = p.floor_enabled ? 1u : 0u;
        cb.use_obstacle    = (p.use_obstacle && src_w > 0 && src_h > 0) ? 1u : 0u;
        cb.dt              = step_dt;
        cb.sim_time        = static_cast<float>((std::max)(step_f, 0)) * fixed_dt;
        cb.emit_radius     = clamp_f(p.emit_radius, 0.05f, 30.0f);
        cb.init_speed      = clamp_f(p.init_speed, 0.0f, 30.0f);
        cb.life_sec        = clamp_f(p.life_sec, 0.2f, 120.0f);
        cb.curl_strength   = clamp_f(p.curl_strength, -50.0f, 50.0f);
        cb.curl_freq       = clamp_f(p.curl_freq, 0.01f, 20.0f);
        cb.attractor_force = clamp_f(p.attractor_force, -20.0f, 20.0f);
        cb.gravity         = clamp_f(p.gravity, -50.0f, 50.0f);
        cb.vortex_strength = clamp_f(p.vortex_strength, -50.0f, 50.0f);
        cb.drag            = clamp_f(p.drag, 0.0f, 10.0f);
        cb.floor_y         = clamp_f(p.floor_y, -50.0f, 50.0f);
        cb.restitution     = clamp_f(p.restitution, 0.0f, 1.0f);
        cb.aspect          = aspect;
        cb.src_w           = static_cast<float>(src_w);
        cb.src_h           = static_cast<float>(src_h);
        cb.cam_pos_pad[0]  = cam.pos.x;
        cb.cam_pos_pad[1]  = cam.pos.y;
        cb.cam_pos_pad[2]  = cam.pos.z;
        cb.cam_fwd_pad[0]  = cam.fwd.x;
        cb.cam_fwd_pad[1]  = cam.fwd.y;
        cb.cam_fwd_pad[2]  = cam.fwd.z;
        cb.view_proj       = cam.view_proj_t;

        if (!update_cb_locked(ctx, &cb, sizeof(cb))) return false;
        ctx->Dispatch(groups_pow2, 1u, 1u);
        return true;
    };

    const bool need_sort = (p.blend_mode == 1);
    if (start_f <= target_frame) {
        guard.unbind_compute_io();
        ctx->CSSetShader(m_cs_pt_step.Get(), nullptr, 0);
        ctx->CSSetConstantBuffers(0, 1, &cb0);
        ctx->CSSetSamplers(0, 1, &samp0);
        ctx->CSSetShaderResources(0, 1, &src_srv);
        ID3D11UnorderedAccessView* uavs[2] = { sim->pt_uav.Get(), sim->sort_uav.Get() };
        ctx->CSSetUnorderedAccessViews(0, 2, uavs, nullptr);

        for (int f = start_f; f <= target_frame; ++f) {
            if (!dispatch_step(f, fixed_dt)) {
                guard.unbind_compute_io();
                return false;
            }
            sim->last_frame = f;
            if (f > 0 && (f % ParticleSimState::kSnapInterval) == 0 && count <= ParticleSimState::kMaxSnapCount) {
                guard.unbind_compute_io();
                save_sim_snapshot_locked(ctx, *sim, f);
                if (f < target_frame) {
                    ctx->CSSetShader(m_cs_pt_step.Get(), nullptr, 0);
                    ctx->CSSetConstantBuffers(0, 1, &cb0);
                    ctx->CSSetSamplers(0, 1, &samp0);
                    ctx->CSSetShaderResources(0, 1, &src_srv);
                    ctx->CSSetUnorderedAccessViews(0, 2, uavs, nullptr);
                }
            }
        }
        guard.unbind_compute_io();
    } else if (need_sort) {
        guard.unbind_compute_io();
        ctx->CSSetShader(m_cs_pt_step.Get(), nullptr, 0);
        ctx->CSSetConstantBuffers(0, 1, &cb0);
        ctx->CSSetSamplers(0, 1, &samp0);
        ctx->CSSetShaderResources(0, 1, &src_srv);
        ID3D11UnorderedAccessView* uavs[2] = { sim->pt_uav.Get(), sim->sort_uav.Get() };
        ctx->CSSetUnorderedAccessViews(0, 2, uavs, nullptr);
        if (!dispatch_step(target_frame, 0.0f)) {
            guard.unbind_compute_io();
            return false;
        }
        guard.unbind_compute_io();
    }

    if (need_sort) {
        if (!run_bitonic_sort_locked(ctx, guard, sim->sort_uav.Get(), pow2_count)) {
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

    if (!update_cb_locked(ctx, &cb_draw, sizeof(cb_draw))) return false;

    D3D11_VIEWPORT vp{};
    vp.TopLeftX = 0.0f;
    vp.TopLeftY = 0.0f;
    vp.Width    = static_cast<float>(obj_desc.Width);
    vp.Height   = static_cast<float>(obj_desc.Height);
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;

    ctx->OMSetRenderTargets(1, &target_rtv, nullptr);
    const float blend_f[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    ctx->OMSetBlendState(need_sort ? m_bs_premul_alpha.Get() : m_bs_additive_hdr.Get(), blend_f, 0xFFFFFFFFu);
    ctx->OMSetDepthStencilState(m_ds_disabled.Get(), 0);
    ctx->RSSetState(m_rs_cull_none.Get());
    ctx->RSSetViewports(1, &vp);

    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    ctx->VSSetShader(m_vs_pt_draw.Get(), nullptr, 0);
    ctx->VSSetConstantBuffers(0, 1, &cb0);
    ID3D11ShaderResourceView* vs_srvs[2] = { sim->pt_srv.Get(), sim->sort_srv.Get() };
    ctx->VSSetShaderResources(0, 2, vs_srvs);

    ctx->PSSetShader(m_ps_pt_draw.Get(), nullptr, 0);

    ctx->DrawInstanced(6u, count, 0u, 0u);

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
    const VolCloudsParams& p) {

    aul2box_bus::ScopedSrvRef stbn_srv = aul2box_bus::acquire_stbn_srv(dev);

    const float az = p.sun_azimuth_deg * kDegToRad;
    const float el = clamp_f(p.sun_elev_deg, -10.0f, 89.0f) * kDegToRad;
    const float ce = std::cos(el);
    const float sx = ce * std::sin(az);
    const float sy = std::sin(el);
    const float sz = ce * std::cos(az);

    CBVolClouds cb{};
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

    if (!update_cb_locked(ctx, &cb, sizeof(cb))) return false;

    guard.unbind_compute_io();
    ID3D11Buffer* cb0 = m_cb_dynamic.Get();
    ID3D11ShaderResourceView* srvs[2] = {
        src_srv ? src_srv : m_dummy_rgba_srv.Get(),
        stbn_srv ? stbn_srv.get() : m_dummy_stbn_srv.Get()
    };
    ID3D11UnorderedAccessView* uavs[1] = { dst_uav };

    ctx->CSSetShader(m_cs_vol_clouds.Get(), nullptr, 0);
    ctx->CSSetConstantBuffers(0, 1, &cb0);
    ctx->CSSetShaderResources(0, 2, srvs);
    ctx->CSSetUnorderedAccessViews(0, 1, uavs, nullptr);
    ctx->Dispatch(div_ceil_u32(w, 8u), div_ceil_u32(h, 8u), 1u);
    guard.unbind_compute_io();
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
    const VolFireSmokeParams& p) {

    aul2box_bus::ScopedSrvRef stbn_srv = aul2box_bus::acquire_stbn_srv(dev);

    CBVolFireSmoke cb{};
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

    ctx->CSSetShader(m_cs_vol_fire_smoke.Get(), nullptr, 0);
    ctx->CSSetConstantBuffers(0, 1, &cb0);
    ctx->CSSetShaderResources(0, 2, srvs);
    ctx->CSSetUnorderedAccessViews(0, 1, uavs, nullptr);
    ctx->Dispatch(div_ceil_u32(w, 8u), div_ceil_u32(h, 8u), 1u);
    guard.unbind_compute_io();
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
    const VolFogRaysParams& p) {

    ExternalDepthRef ext_depth = p.use_ext_depth ? discover_external_depth_srv_locked(dev) : ExternalDepthRef{};
    aul2box_bus::ScopedSrvRef stbn_srv = aul2box_bus::acquire_stbn_srv(dev);

    CBVolFogRays cb{};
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
    return true;
}

VolGpuEngine::MpmSimState* VolGpuEngine::get_or_create_mpm_sim_locked(int64_t sim_id, uint32_t count) {
    ++m_tick;
    auto it = m_mpm_sims.find(sim_id);
    if (it != m_mpm_sims.end()) {
        auto* s = it->second.get();
        if (s->particle_count == count && s->pt_buf && s->grid_buf && s->gvel_buf && s->splat_buf) {
            s->last_tick = m_tick;
            return s;
        }
        uint64_t old_b = s->vram_bytes;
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
        uint64_t b = oldest_it->second->vram_bytes;
        m_vram_used_bytes = (m_vram_used_bytes >= b) ? (m_vram_used_bytes - b) : 0;
        m_mpm_sims.erase(oldest_it);
    }

    const uint64_t pt_bytes    = static_cast<uint64_t>(count) * kMpmParticleBytes;
    const uint64_t grid_nodes  = static_cast<uint64_t>(kMpmGridRes) * kMpmGridRes;
    const uint64_t grid_bytes  = grid_nodes * 12ULL;
    const uint64_t gvel_bytes  = grid_nodes * 8ULL;
    const uint64_t splat_bytes = static_cast<uint64_t>(kMpmSplatRes) * kMpmSplatRes * 16ULL;
    const uint64_t total_b     = pt_bytes + grid_bytes + gvel_bytes + splat_bytes;

    evict_vram_to_budget_locked(total_b);

    auto sim = std::make_unique<MpmSimState>();
    sim->sim_id         = sim_id;
    sim->particle_count = count;
    sim->vram_bytes     = total_b;
    sim->last_tick      = m_tick;
    sim->last_frame     = -1;

    // 1. MPM Particle StructuredBuffer (64 B/particle)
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

    // 2. 128x128 Fixed-Point Atomic P2G Grid (RWByteAddressBuffer, 12 B/node)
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

    // 3. 128x128 Float2 Grid Velocity Buffer (RWStructuredBuffer<float2>)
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

    // 4. 256x256 Fixed-Point Atomic Continuum Splat Field (Raw SRV + Raw UAV)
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

    if (!sim.staging_read) {
        D3D11_BUFFER_DESC sbd{};
        sbd.ByteWidth      = static_cast<UINT>(blob_bytes);
        sbd.Usage          = D3D11_USAGE_STAGING;
        sbd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(m_device->CreateBuffer(&sbd, nullptr, sim.staging_read.GetAddressOf()))) {
            return;
        }
    }

    ctx->CopyResource(sim.staging_read.Get(), sim.pt_buf.Get());
    D3D11_MAPPED_SUBRESOURCE map{};
    if (FAILED(ctx->Map(sim.staging_read.Get(), 0, D3D11_MAP_READ, 0, &map))) {
        return;
    }

    ParticleCpuSnapshot snap{};
    snap.frame = frame;
    snap.bytes = blob_bytes;
    snap.pt_blob.resize(static_cast<size_t>(blob_bytes));
    std::memcpy(snap.pt_blob.data(), map.pData, static_cast<size_t>(blob_bytes));
    ctx->Unmap(sim.staging_read.Get(), 0);

    while (!sim.snapshots.empty() &&
           (sim.snapshots.size() >= MpmSimState::kMaxSnapshots ||
            sim.snap_bytes + blob_bytes > MpmSimState::kMaxSnapBudgetB)) {
        sim.snap_bytes = (sim.snap_bytes >= sim.snapshots.front().bytes)
            ? (sim.snap_bytes - sim.snapshots.front().bytes) : 0;
        sim.snapshots.erase(sim.snapshots.begin());
    }

    sim.snap_bytes += blob_bytes;
    sim.snapshots.push_back(std::move(snap));
}

bool VolGpuEngine::restore_nearest_mpm_snapshot_locked(ID3D11DeviceContext* ctx, MpmSimState& sim, int target_frame) {
    const ParticleCpuSnapshot* best = nullptr;
    for (const auto& sn : sim.snapshots) {
        if (sn.frame <= target_frame && (!best || sn.frame > best->frame)) {
            best = &sn;
        }
    }
    if (!best || best->pt_blob.size() != static_cast<size_t>(sim.particle_count) * kMpmParticleBytes) {
        return false;
    }

    ctx->UpdateSubresource(sim.pt_buf.Get(), 0, nullptr, best->pt_blob.data(), 0, 0);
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
    const Mpm2DParams& p) {

    const uint32_t count = std::clamp(p.particle_count, kMinMpmParticles, kMaxMpmParticles);
    const int target_frame = (std::max)(frame, 0);
    const uint32_t mat_id = static_cast<uint32_t>(clamp_i(p.material_id, 0, 3));

    MpmSimState* sim = get_or_create_mpm_sim_locked(p.sim_id, count);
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
    const float dx      = 1.0f / static_cast<float>(kMpmGridRes);
    const float dt_cfl  = 0.32f * dx / (std::max)(c_wave, 0.5f);
    const int   auto_ss = clamp_i(static_cast<int>(std::ceil(fixed_dt / dt_cfl)), 8, 24);
    const int   substeps = (p.substeps > 0) ? clamp_i(p.substeps, 4, 32) : auto_ss;
    const float dt_sub   = fixed_dt / static_cast<float>(substeps);

    const uint64_t cfg_hash = hash_mpm_init_config(p);
    bool need_init = p.reset || (sim->last_frame < 0) || (sim->config_hash != cfg_hash);
    if (need_init) {
        sim->snapshots.clear();
        sim->snap_bytes  = 0;
        sim->config_hash = cfg_hash;
    } else if (target_frame < sim->last_frame) {
        if (!restore_nearest_mpm_snapshot_locked(ctx, *sim, target_frame)) {
            need_init = true;
        }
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
    cb.misc_params[3]  = (src_srv != nullptr && src_srv != m_dummy_rgba_srv.Get()) ? 1.0f : 0.0f;

    ID3D11Buffer* cb0 = m_cb_dynamic.Get();
    ID3D11SamplerState* samp0 = m_samp_linear_clamp.Get();
    ID3D11ShaderResourceView* effective_src = src_srv ? src_srv : m_dummy_rgba_srv.Get();
    const uint32_t pt_groups   = div_ceil_u32(count, 64u);
    const uint32_t grid_groups = (kMpmGridRes * kMpmGridRes) / 64u;
    const UINT zeros[4] = { 0u, 0u, 0u, 0u };

    if (need_init) {
        guard.unbind_compute_io();
        cb.step_index = 0u;
        if (!update_cb_locked(ctx, &cb, sizeof(cb))) return false;
        ctx->CSSetShader(m_cs_mpm_init.Get(), nullptr, 0);
        ctx->CSSetConstantBuffers(0, 1, &cb0);
        ctx->CSSetSamplers(0, 1, &samp0);
        ctx->CSSetShaderResources(0, 1, &effective_src);
        ID3D11UnorderedAccessView* u0[1] = { sim->pt_uav.Get() };
        ctx->CSSetUnorderedAccessViews(0, 1, u0, nullptr);
        ctx->Dispatch(pt_groups, 1u, 1u);
        guard.unbind_compute_io();
        sim->last_frame = 0;
    }

    const int kMaxCatchup = 90;
    int start_f = sim->last_frame + 1;
    if (target_frame - start_f + 1 > kMaxCatchup) {
        start_f = target_frame - kMaxCatchup + 1;
    }

    if (start_f <= target_frame) {
        guard.unbind_compute_io();
        ctx->CSSetConstantBuffers(0, 1, &cb0);
        ctx->CSSetSamplers(0, 1, &samp0);
        ctx->CSSetShaderResources(0, 1, &effective_src);
        ID3D11UnorderedAccessView* sim_uavs[3] = {
            sim->pt_uav.Get(), sim->grid_uav.Get(), sim->gvel_uav.Get()
        };
        ctx->CSSetUnorderedAccessViews(0, 3, sim_uavs, nullptr);

        for (int f = start_f; f <= target_frame; ++f) {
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
            }
            sim->last_frame = f;

            if (f > 0 && (f % MpmSimState::kSnapInterval) == 0 && count <= MpmSimState::kMaxSnapCount) {
                guard.unbind_compute_io();
                save_mpm_snapshot_locked(ctx, *sim, f);
                if (f < target_frame) {
                    ctx->CSSetConstantBuffers(0, 1, &cb0);
                    ctx->CSSetSamplers(0, 1, &samp0);
                    ctx->CSSetShaderResources(0, 1, &effective_src);
                    ctx->CSSetUnorderedAccessViews(0, 3, sim_uavs, nullptr);
                }
            }
        }
        guard.unbind_compute_io();
    }

    // Splat particles to 256x256 density/color buffer -> resolve shaded HDR surface onto dst_uav
    cb.step_index = static_cast<uint32_t>(target_frame);
    if (!update_cb_locked(ctx, &cb, sizeof(cb))) return false;

    guard.unbind_compute_io();
    ctx->ClearUnorderedAccessViewUint(sim->splat_uav.Get(), zeros);
    ID3D11UnorderedAccessView* splat_uavs[4] = {
        sim->pt_uav.Get(), nullptr, nullptr, sim->splat_uav.Get()
    };
    ctx->CSSetShader(m_cs_mpm_splat.Get(), nullptr, 0);
    ctx->CSSetConstantBuffers(0, 1, &cb0);
    ctx->CSSetUnorderedAccessViews(0, 4, splat_uavs, nullptr);
    ctx->Dispatch(pt_groups, 1u, 1u);
    guard.unbind_compute_io();

    ID3D11ShaderResourceView* res_srvs[2] = { effective_src, sim->splat_srv.Get() };
    ctx->CSSetShader(m_cs_mpm_resolve.Get(), nullptr, 0);
    ctx->CSSetConstantBuffers(0, 1, &cb0);
    ctx->CSSetShaderResources(0, 2, res_srvs);
    ctx->CSSetUnorderedAccessViews(4, 1, &dst_uav, nullptr);
    ctx->Dispatch(div_ceil_u32(w, 8u), div_ceil_u32(h, 8u), 1u);
    guard.unbind_compute_io();
    return true;
}

bool VolGpuEngine::execute_command(ID3D11Texture2D* obj_tex, int frame, double obj_time, const VolCommand& cmd) {
    if (!obj_tex || cmd.op == VolOp::None) return false;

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

    // Unbind hazards + Flush() on pool clear for VRAM reclamation without ClearState()!
    if (m_pending_flush.exchange(false, std::memory_order_acq_rel)) {
        state_guard.flush_vram_reclaim();
    }

    bool ok = false;
    if (cmd.op == VolOp::Particles) {
        ok = run_particles_locked(dev.Get(), ctx.Get(), state_guard, obj_tex, desc, frame, obj_time, cmd.particles);
    } else {
        // Volumetric Compute Passes: snapshot source texture if needed so SRV never aliases UAV
        ScopedTex src_copy;
        ID3D11ShaderResourceView* src_srv = m_dummy_rgba_srv.Get();
        const bool needs_src =
            (cmd.op == VolOp::VolClouds    && cmd.clouds.composite_src) ||
            (cmd.op == VolOp::VolFireSmoke && cmd.fire_smoke.composite_src) ||
            (cmd.op == VolOp::VolFogRays) ||
            (cmd.op == VolOp::MlsMpm2D     && (cmd.mpm_2d.composite_src || cmd.mpm_2d.use_obstacle || cmd.mpm_2d.emitter_shape == 3));

        if (needs_src) {
            src_copy = acquire_tex_locked(desc.Width, desc.Height, desc.Format);
            if (!src_copy) return false;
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
            if (!fallback_dst) return false;
            dst_uav = fallback_dst->uav.Get();
        }

        switch (cmd.op) {
            case VolOp::VolClouds:
                ok = run_vol_clouds_locked(dev.Get(), ctx.Get(), state_guard, src_srv, dst_uav,
                                           desc.Width, desc.Height, frame, obj_time, cmd.clouds);
                break;
            case VolOp::VolFireSmoke:
                ok = run_vol_fire_smoke_locked(dev.Get(), ctx.Get(), state_guard, src_srv, dst_uav,
                                               desc.Width, desc.Height, frame, obj_time, cmd.fire_smoke);
                break;
            case VolOp::VolFogRays:
                ok = run_vol_fog_rays_locked(dev.Get(), ctx.Get(), state_guard, src_srv, dst_uav,
                                             desc.Width, desc.Height, frame, obj_time, cmd.fog_rays);
                break;
            case VolOp::MlsMpm2D:
                ok = run_mpm_2d_locked(dev.Get(), ctx.Get(), state_guard, src_srv, dst_uav,
                                       desc.Width, desc.Height, frame, obj_time, cmd.mpm_2d);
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

    if (m_pending_flush.exchange(false, std::memory_order_acq_rel)) {
        state_guard.flush_vram_reclaim();
    }

    return ok;
}

}
