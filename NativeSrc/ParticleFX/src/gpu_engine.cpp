#include "gpu_engine.hpp"
#include "../../PublicSDK/d3d11_state_guard.hpp"
#include "../../PublicSDK/host_texture_views.hpp"
#include "../../PublicSDK/aul2box_bus.hpp"

#include "pt_init_dxbc.hpp"
#include "pt_field_cs_dxbc.hpp"
#include "pt_field_hash_dxbc.hpp"
#include "pt_field_ranges_dxbc.hpp"
#include "pt_field_spread_dxbc.hpp"
#include "pt_field_continue_dxbc.hpp"
#include "pt_field_schedule_dxbc.hpp"
#include "pt_field_tail_dxbc.hpp"
#include "pt_field_contact_dxbc.hpp"
#include "pt_field_advance_dxbc.hpp"
#include "pt_field_vs_dxbc.hpp"
#include "pt_field_ps_dxbc.hpp"
#include "pt_grid_vs_dxbc.hpp"
#include "pt_grid_ps_dxbc.hpp"
#include "pt_field_overlay_dxbc.hpp"
#include "pt_field_scene_vs_dxbc.hpp"
#include "pt_field_scene_ps_dxbc.hpp"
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
    uint32_t source_mode, depth_kind;
    float    depth_near, depth_far;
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
    uint32_t source_mode, depth_kind;
    float    depth_near, depth_far;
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
    float    depth_range[4];
};
static_assert(sizeof(CBVolFogRays) == 112 && sizeof(CBVolFogRays) % 16 == 0);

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

uint64_t hash_mpm_state_config(
    const Mpm2DParams& p, uint32_t grid_res, float fixed_dt, int substeps,
    bool has_real_src, uint32_t w, uint32_t h) noexcept {
    uint64_t h_val = 14695981039346656037ULL;
    auto mix_u32 = [&](uint32_t v) {
        h_val ^= static_cast<uint64_t>(v);
        h_val *= 1099511628211ULL;
    };
    auto mix_f = [&](float f) {
        if (f == 0.0f) f = 0.0f;
        uint32_t u = 0;
        std::memcpy(&u, &f, sizeof(u));
        mix_u32(u);
    };
    mix_u32(p.particle_count);
    mix_u32(static_cast<uint32_t>(p.material_id));
    mix_u32(static_cast<uint32_t>(p.emitter_shape));
    mix_u32(p.seed);
    mix_u32(grid_res);
    mix_u32(static_cast<uint32_t>(substeps));
    mix_f(fixed_dt);
    mix_f(clamp_f(p.source_follow, 0.0f, 1.0f));
    mix_f(clamp_f(p.gravity_x, -25.0f, 25.0f));
    mix_f(clamp_f(p.gravity_y, -25.0f, 25.0f));
    mix_f(clamp_f(p.stiffness, 0.1f, 4.0f));
    mix_f(clamp_f(p.viscosity, 0.0f, 2.0f));
    mix_f(clamp_f(p.friction_deg, 10.0f, 60.0f));
    mix_f(clamp_f(p.vortex_strength, -12.0f, 12.0f));
    mix_f(clamp_f(p.wall_friction, 0.0f, 1.0f));
    mix_u32(p.use_obstacle ? 1u : 0u);
    mix_u32(has_real_src ? 1u : 0u);
    if (p.emitter_shape == 3 || p.use_obstacle || p.source_follow > 0.0f) {
        mix_u32(w);
        mix_u32(h);
    }
    return h_val;
}

uint64_t hash_particle_state_config(
    const ParticleParams& p, float fixed_dt, int sim_substeps,
    uint32_t out_w, uint32_t out_h, uint32_t src_w, uint32_t src_h,
    uint32_t depth_source_type, float depth_near, float depth_far) noexcept {
    uint64_t h = 14695981039346656037ULL;
    auto mix_u32 = [&](uint32_t v) {
        h ^= static_cast<uint64_t>(v);
        h *= 1099511628211ULL;
    };
    auto mix_f = [&](float f) {
        if (f == 0.0f) f = 0.0f;
        uint32_t u = 0;
        std::memcpy(&u, &f, sizeof(u));
        mix_u32(u);
    };
    mix_u32(p.particle_count);
    mix_u32(static_cast<uint32_t>(p.emitter_shape));
    mix_u32(p.seed);
    mix_f(clamp_f(p.emit_radius, 0.05f, 30.0f));
    mix_f(clamp_f(p.init_speed, 0.0f, 30.0f));
    mix_f(clamp_f(p.life_sec, 0.2f, 120.0f));
    mix_f(clamp_f(p.stagger_age, 0.0f, 1.0f));
    mix_f(clamp_f(p.particle_size, 0.002f, 2.0f));
    mix_f(fixed_dt);
    mix_u32(static_cast<uint32_t>(sim_substeps));
    mix_u32(static_cast<uint32_t>(clamp_i(p.attractor_type, 0, 4)));
    mix_f(clamp_f(p.attractor_force, -20.0f, 20.0f));
    mix_f(clamp_f(p.curl_strength, -50.0f, 50.0f));
    mix_f(clamp_f(p.curl_freq, 0.01f, 20.0f));
    mix_f(clamp_f(p.gravity, -50.0f, 50.0f));
    mix_f(clamp_f(p.vortex_strength, -50.0f, 50.0f));
    mix_f(clamp_f(p.drag, 0.0f, 10.0f));
    mix_u32(p.floor_enabled ? 1u : 0u);
    if (p.floor_enabled) {
        mix_f(clamp_f(p.floor_y, -50.0f, 50.0f));
    }
    mix_f(clamp_f(p.restitution, 0.0f, 1.0f));
    mix_u32(p.use_obstacle ? 1u : 0u);
    mix_u32(p.use_depth_collision ? 1u : 0u);
    mix_u32(depth_source_type);
    if (p.use_depth_collision && depth_source_type != 0u) {
        mix_f(clamp_f(p.depth_thickness, 0.15f, 4.0f));
        mix_f(depth_near);
        mix_f(depth_far);
    }
    if (p.emitter_shape == 4 || p.use_obstacle || (p.use_depth_collision && depth_source_type != 0u)) {
        mix_f(p.cam_yaw_deg);
        mix_f(clamp_f(p.cam_pitch_deg, -85.0f, 85.0f));
        mix_f(p.cam_orbit_speed);
        mix_f(clamp_f(p.cam_dist, 0.5f, 80.0f));
        mix_f(clamp_f(p.cam_fov_deg, 12.0f, 125.0f));
        mix_u32(out_w);
        mix_u32(out_h);
        mix_u32(src_w);
        mix_u32(src_h);
    }
    return h;
}

inline bool has_field_z_motion(const ParticleField& f) noexcept {
    return f.influence != 0u || f.depth > 0.0f ||
           (f.source == 3u && f.radius > 0.0f) ||
           (f.source == 0u && f.luma_z != 0.0f) ||
           f.child_motion == 6u || f.child_motion == 12u || f.extra_motion == 4u;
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
    if (!m_has_meta || !m_device_ready || m_meta_device_gen == 0 || m_meta_device_gen != m_device_gen) {
        return false;
    }
    if (channel_id != aul2box_bus::kAovChannelDepth) {
        return false;
    }
    Aul2AovMeta meta = m_last_meta;
    meta.struct_size = static_cast<uint32_t>(sizeof(Aul2AovMeta));
    meta.gpu_time_ms = m_last_gpu_ms.load(std::memory_order_relaxed);
    // Keep only kAovFlagValid (never advertise Depth/Flow SRV bits ParticleFX does not export)
    meta.flags       = aul2box_bus::kAovFlagValid;
    *out_meta = meta;
    return true;
}

void VolGpuEngine::release_sim(int64_t sim_id, SimKind kind) {
    if (kind == SimKind::None) return;
    std::lock_guard<std::mutex> lk(m_gpu_mtx);
    bool removed = false;
    if (kind == SimKind::Particles || kind == SimKind::Both) {
        auto it = m_particle_sims.find(sim_id);
        if (it != m_particle_sims.end()) {
            uint64_t b = it->second->vram_bytes + it->second->snap_bytes;
            m_vram_used_bytes = (m_vram_used_bytes >= b) ? (m_vram_used_bytes - b) : 0;
            m_particle_sims.erase(it);
            removed = true;
        }
    }
    if (kind == SimKind::Mpm2D || kind == SimKind::Both) {
        auto mit = m_mpm_sims.find(sim_id);
        if (mit != m_mpm_sims.end()) {
            uint64_t b = mit->second->vram_bytes + mit->second->snap_bytes;
            m_vram_used_bytes = (m_vram_used_bytes >= b) ? (m_vram_used_bytes - b) : 0;
            m_mpm_sims.erase(mit);
            removed = true;
        }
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
    freed += release_contact_scratch_locked();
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
        freed += release_layer_targets_locked();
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
    release_contact_scratch_locked();
    release_layer_targets_locked();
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
    m_has_meta = false;
    m_last_meta = {};
    m_meta_device_gen = 0ULL;
}

void VolGpuEngine::release_device_resources_locked() {
    clear_vram_pool_locked();
    ++m_device_gen;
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
    m_cs_ranges.Reset(); m_cs_spread.Reset(); m_cs_continue.Reset();
    m_cs_schedule.Reset(); m_cs_tail.Reset();
    m_layer_test.Reset();
    m_vs_field.Reset();
    m_ps_field.Reset();
    m_vs_grid.Reset();
    m_ps_grid.Reset();
    m_ps_field_overlay.Reset();
    m_vs_field_scene.Reset();
    m_ps_field_scene.Reset();
    m_field_view.Reset();
    m_cells_srv.Reset();
    m_cells_uav.Reset();

    m_bs_premul_alpha.Reset();
    m_bs_additive_hdr.Reset();
    m_ds_disabled.Reset();
    m_rs_cull_none.Reset();
    m_samp_linear_clamp.Reset();
    m_samp_panorama.Reset();
    m_cb_life_lut.Reset();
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
    ++m_device_gen;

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
        sd.AddressU = D3D11_TEXTURE_ADDRESS_WRAP;
        if (FAILED(dev->CreateSamplerState(&sd, m_samp_panorama.GetAddressOf())))
            m_samp_panorama = m_samp_linear_clamp;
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
        make_cs(g_pt_field_ranges_dxbc, sizeof(g_pt_field_ranges_dxbc), m_cs_ranges) &&
        make_cs(g_pt_field_spread_dxbc, sizeof(g_pt_field_spread_dxbc), m_cs_spread) &&
        make_cs(g_pt_field_continue_dxbc, sizeof(g_pt_field_continue_dxbc), m_cs_continue) &&
        make_cs(g_pt_field_schedule_dxbc, sizeof(g_pt_field_schedule_dxbc), m_cs_schedule) &&
        make_cs(g_pt_field_tail_dxbc, sizeof(g_pt_field_tail_dxbc), m_cs_tail) &&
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
            // Contact stepping can request radix scratch while its active
            // states are pinned in the snapshot ring.
            if (kv.second->contact_slots_pinned) continue;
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

VolGpuEngine::ScopedTex VolGpuEngine::acquire_tex_locked(uint32_t w, uint32_t h, DXGI_FORMAT fmt, bool panorama, bool render) {
    ++m_tick;
    if (!panorama && w<=kMaxTextureDim && h<=kMaxTextureDim && uint64_t(w)*h<=kMaxTexturePixels) {
        aul2box::SurfaceLease lease;
        if (lease.acquire(m_device.Get(),w,h,fmt,render)) return ScopedTex(std::move(lease));
    }
    for (auto& pt : m_scratch_pool) {
        if (!pt->in_use && pt->width == w && pt->height == h && pt->format == fmt &&
            (pt->mip_levels > 1) == panorama) {
            pt->in_use = true;
            pt->last_tick = m_tick;
            return ScopedTex(pt.get());
        }
    }

    uint64_t pixels = 0;
    uint64_t bytes = 0;
    if (!checked_mul_u64(w, h, pixels) || pixels > kMaxTexturePixels) return ScopedTex{};
    UINT levels = 1;
    if (panorama) {
        UINT support = 0;
        if (pixels <= 1 || FAILED(m_device->CheckFormatSupport(fmt, &support)) ||
            !(support & D3D11_FORMAT_SUPPORT_MIP_AUTOGEN)) return ScopedTex{};
        for (UINT x = w, y = h; x > 1 || y > 1; ++levels) {
            x = (std::max)(1u, x >> 1);
            y = (std::max)(1u, y >> 1);
            pixels += static_cast<uint64_t>(x) * y;
        }
    }
    if (!checked_mul_u64(pixels, bytes_per_pixel(fmt), bytes)) return ScopedTex{};

    evict_vram_to_budget_locked(bytes);
    if (panorama && m_vram_used_bytes + bytes > kDefaultMaxVramBytes) return ScopedTex{};

    auto pt = std::make_unique<PoolTexture>();
    D3D11_TEXTURE2D_DESC td{};
    td.Width              = w;
    td.Height             = h;
    td.MipLevels          = levels;
    td.ArraySize          = 1;
    td.Format             = fmt;
    td.SampleDesc.Count   = 1;
    td.Usage              = D3D11_USAGE_DEFAULT;
    td.BindFlags          = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    if (panorama) td.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
    else td.BindFlags |= D3D11_BIND_UNORDERED_ACCESS;

    if (FAILED(m_device->CreateTexture2D(&td, nullptr, pt->tex.GetAddressOf())) ||
        FAILED(m_device->CreateShaderResourceView(pt->tex.Get(), nullptr, pt->srv.GetAddressOf())) ||
        (!panorama && FAILED(m_device->CreateUnorderedAccessView(pt->tex.Get(), nullptr, pt->uav.GetAddressOf()))) ||
        FAILED(m_device->CreateRenderTargetView(pt->tex.Get(), nullptr, pt->rtv.GetAddressOf()))) {
        return ScopedTex{};
    }

    pt->width     = w;
    pt->height    = h;
    pt->mip_levels = levels;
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

namespace {
bool make_particle_buffer(ID3D11Device* dev, uint32_t elems, uint32_t stride,
                          ComPtr<ID3D11Buffer>& buf, ComPtr<ID3D11ShaderResourceView>& srv,
                          ComPtr<ID3D11UnorderedAccessView>& uav) {
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = elems * stride;
    bd.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
    bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    bd.StructureByteStride = stride;
    ComPtr<ID3D11Buffer> next;
    ComPtr<ID3D11ShaderResourceView> read;
    ComPtr<ID3D11UnorderedAccessView> write;
    if (FAILED(dev->CreateBuffer(&bd, nullptr, &next)) ||
        FAILED(dev->CreateShaderResourceView(next.Get(), nullptr, &read)) ||
        FAILED(dev->CreateUnorderedAccessView(next.Get(), nullptr, &write))) return false;
    buf = std::move(next);
    srv = std::move(read);
    uav = std::move(write);
    return true;
}
} // namespace

VolGpuEngine::ParticleSimState* VolGpuEngine::get_or_create_sim_locked(int64_t sim_id, uint32_t count) {
    ++m_tick;
    auto it = m_particle_sims.find(sim_id);
    if (it != m_particle_sims.end()) {
        auto* s = it->second.get();
        if (s->particle_count == count && s->pt_buf) {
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

    const uint64_t total_b = uint64_t(count) * kGpuParticleBytes;
    evict_vram_to_budget_locked(total_b);
    auto sim = std::make_unique<ParticleSimState>();
    sim->sim_id         = sim_id;
    sim->particle_count = count;
    sim->vram_bytes     = total_b;
    sim->last_tick      = m_tick;
    sim->last_frame     = -1;
    if (!make_particle_buffer(m_device.Get(), count, kGpuParticleBytes,
                              sim->pt_buf, sim->pt_srv, sim->pt_uav)) return nullptr;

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
    const uint64_t add_bytes   = sort1_bytes + hist_bytes + blk_bytes + 8u*sizeof(CBRadixSort);

    evict_vram_to_budget_locked(add_bytes);

    // The simulation's count never changes. Reuse its immutable radix
    // constants even for the GPU-conditional full coordinate sorts.
    ComPtr<ID3D11Buffer> constants[8];
    D3D11_BUFFER_DESC desc{};
    desc.ByteWidth = sizeof(CBRadixSort);
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    for (uint32_t pass=0; pass<8u; ++pass) {
        const CBRadixSort cb{count,num_groups,total_hist,pass*4u,num_scan_blocks,0,0,0};
        const D3D11_SUBRESOURCE_DATA data{&cb,0,0};
        if (FAILED(m_device->CreateBuffer(&desc,&data,constants[pass].GetAddressOf()))) return false;
    }

    if (!make_particle_buffer(m_device.Get(), count, kSortEntryBytes, sim.sort_buf[1], sim.sort_srv[1], sim.sort_uav[1]) ||
        !make_particle_buffer(m_device.Get(), total_hist, 4u, sim.radix_hist_buf, sim.radix_hist_srv, sim.radix_hist_uav) ||
        !make_particle_buffer(m_device.Get(), (std::max)(num_scan_blocks, 1u), 4u, sim.radix_blk_buf, sim.radix_blk_srv, sim.radix_blk_uav)) {
        sim.sort_uav[1].Reset(); sim.sort_srv[1].Reset(); sim.sort_buf[1].Reset();
        sim.radix_hist_uav.Reset(); sim.radix_hist_srv.Reset(); sim.radix_hist_buf.Reset();
        sim.radix_blk_uav.Reset(); sim.radix_blk_srv.Reset(); sim.radix_blk_buf.Reset();
        return false;
    }

    for (uint32_t pass=0; pass<8u; ++pass) sim.radix_cb[pass]=std::move(constants[pass]);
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

    // Transactional snapshot packing: never mutate slot queue or VRAM accounting
    // until allocation and constant-buffer upload both succeed.
    bool recycle_front = false;
    GpuSnapshotSlot new_slot{};
    ID3D11UnorderedAccessView* target_uav = nullptr;

    if (!sim.snapshots.empty() &&
        (sim.snapshots.size() >= ParticleSimState::kMaxSnapshots ||
         sim.snap_bytes + snap_bytes > ParticleSimState::kMaxSnapBudgetB)) {
        if (sim.snapshots.front().buf && sim.snapshots.front().uav &&
            sim.snapshots.front().bytes == snap_bytes) {
            recycle_front = true;
            target_uav    = sim.snapshots.front().uav.Get();
        }
    }

    if (!recycle_front) {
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

        if (FAILED(m_device->CreateBuffer(&bd, nullptr, new_slot.buf.GetAddressOf())) ||
            FAILED(m_device->CreateShaderResourceView(new_slot.buf.Get(), &srvd, new_slot.srv.GetAddressOf())) ||
            FAILED(m_device->CreateUnorderedAccessView(new_slot.buf.Get(), &uavd, new_slot.uav.GetAddressOf()))) {
            return;
        }
        new_slot.bytes = snap_bytes;
        target_uav     = new_slot.uav.Get();
    }

    // Zero-stall GPU-to-GPU compressed FP16 attribute + FP32 kinematic snapshot packing!
    guard.unbind_compute_io();
    if (!update_cb_locked(ctx, step_cb, step_cb_bytes)) return;
    ID3D11Buffer* cb0 = m_cb_dynamic.Get();
    ID3D11UnorderedAccessView* uavs[3] = { sim.pt_uav.Get(), nullptr, target_uav };
    ctx->CSSetShader(m_cs_pt_snap_pack.Get(), nullptr, 0);
    ctx->CSSetConstantBuffers(0, 1, &cb0);
    ctx->CSSetUnorderedAccessViews(0, 3, uavs, nullptr);
    ctx->Dispatch(div_ceil_u32(sim.particle_count, 256u), 1u, 1u);
    guard.unbind_compute_io();

    if (recycle_front) {
        GpuSnapshotSlot recycled = std::move(sim.snapshots.front());
        sim.snapshots.erase(sim.snapshots.begin());
        recycled.frame = frame;
        sim.snapshots.push_back(std::move(recycled));
    } else {
        while (!sim.snapshots.empty() &&
               (sim.snapshots.size() >= ParticleSimState::kMaxSnapshots ||
                sim.snap_bytes + snap_bytes > ParticleSimState::kMaxSnapBudgetB)) {
            uint64_t old_b = sim.snapshots.front().bytes;
            sim.snap_bytes    = (sim.snap_bytes >= old_b) ? (sim.snap_bytes - old_b) : 0;
            m_vram_used_bytes = (m_vram_used_bytes >= old_b) ? (m_vram_used_bytes - old_b) : 0;
            sim.snapshots.erase(sim.snapshots.begin());
        }
        new_slot.frame     = frame;
        sim.snap_bytes    += snap_bytes;
        m_vram_used_bytes += snap_bytes;
        sim.snapshots.push_back(std::move(new_slot));
    }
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
    int& out_draws,
    uint32_t passes,
    ID3D11Buffer* indirect,
    uint32_t offset) {
    if (sim.particle_count < 2u) return true;
    if (!ensure_radix_buffers_locked(sim)) return false;

    const uint32_t count           = sim.particle_count;
    const uint32_t num_groups      = div_ceil_u32(count, 256u);
    const uint32_t total_hist      = num_groups * 16u;
    const uint32_t num_scan_blocks = div_ceil_u32(total_hist, 256u);
    auto launch = [&](uint32_t n, uint32_t index) {
        if (indirect) ctx->DispatchIndirect(indirect,offset+12u*index);
        else ctx->Dispatch(n,1u,1u);
    };

    // Even pass counts leave sorted keys in sort_buf[0], including skipped sorts.
    if (passes>8u || (passes&1u)) return false;
    // Keep input, output, histogram and block totals in UAV slots throughout
    // each pass. Ordered dispatches provide the write/read dependencies.
    guard.unbind_compute_io();
    for (uint32_t pass=0; pass<passes; ++pass) {
        const uint32_t in=pass&1u;
        ID3D11UnorderedAccessView* views[]={
            sim.sort_uav[1u-in].Get(),sim.radix_hist_uav.Get(),
            sim.radix_blk_uav.Get(),sim.sort_uav[in].Get()
        };
        ctx->CSSetConstantBuffers(0,1,sim.radix_cb[pass].GetAddressOf());
        ctx->CSSetUnorderedAccessViews(0,4,views,nullptr);
        ctx->CSSetShader(m_cs_radix_hist.Get(),nullptr,0);
        launch(num_groups,0u);
        ctx->CSSetShader(m_cs_radix_scan_blk.Get(),nullptr,0);
        launch(num_scan_blocks,1u);
        if (num_scan_blocks>1u) {
            ctx->CSSetShader(m_cs_radix_scan_spn.Get(),nullptr,0);
            launch(1u,2u);
            ++out_draws;
        }
        ctx->CSSetShader(m_cs_radix_scatter.Get(),nullptr,0);
        launch(num_groups,0u);
        out_draws+=3;
    }

    guard.unbind_compute_io();
    ctx->CSSetConstantBuffers(0,1,m_cb_dynamic.GetAddressOf());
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

uint64_t VolGpuEngine::release_layer_targets_locked() noexcept {
    const uint64_t bytes = uint64_t(m_layer_width) * m_layer_height * (m_layer_color ? 12u : 4u);
    m_layer_color.Reset();
    m_layer_color_srv.Reset();
    m_layer_depth.Reset();
    m_layer_depth_srv.Reset();
    m_layer_stamp = {};
    m_foreground = {};
    m_layer_index = -1;
    m_layer_shared = false;
    m_layer_width = m_layer_height = 0;
    return bytes;
}

bool VolGpuEngine::acquire_foreground(ID3D11Device* dev, const Aul2RenderStamp* wanted,
                                      int32_t layer, Aul2ParticleForeground* out) const {
    if (!wanted || !wanted->valid || !out || out->struct_size < sizeof(*out)) return false;
    // Mesh3D can simultaneously be queried by the particle shader for its
    // camera and depth. Never wait on the engine lock in the opposite order.
    std::unique_lock<std::mutex> lock(m_gpu_mtx, std::try_to_lock);
    if (!lock || dev != m_device.Get() || !m_layer_shared || m_layer_index < 0 || layer <= m_layer_index ||
        !m_layer_color_srv || !m_layer_depth_srv || !aul2box_bus::same_render(m_layer_stamp, wanted)) return false;
    *out = m_foreground;
    out->depth = m_layer_depth_srv.Get();
    out->color = m_layer_color_srv.Get();
    out->depth->AddRef();
    out->color->AddRef();
    return true;
}

namespace {
constexpr uint32_t kContactStride = 6 * sizeof(float);
constexpr uint32_t kProposalStride = kContactStride + sizeof(uint32_t);
constexpr uint32_t kDenseLimit = 256u;
constexpr uint32_t kPileLimit = 1024u;
constexpr uint32_t kTailPages = 13u;
constexpr uint32_t kTailOffset = 3u * 12u;
constexpr uint32_t kContactArgBytes = kTailOffset + kTailPages * 12u;
constexpr uint32_t tail_page_count(uint32_t count) {
    uint32_t covered=kDenseLimit, pages=0;
    while (covered<count) {
        const uint32_t shift=pages==0 ? 0u : (std::min)(pages-1u,5u);
        covered+=4096u<<shift;
        ++pages;
    }
    return pages;
}
static_assert(tail_page_count(kMaxParticles)<=kTailPages);

uint32_t contact_grid_words(uint32_t n) {
    return 4u + 5u * n + 2u * div_ceil_u32(n, 256u) + 2u * kTailPages
           + 8u * div_ceil_u32(n, 64u);
}

uint64_t contact_scratch_bytes(uint32_t n) {
    return n ? uint64_t(n) * kProposalStride + uint64_t(contact_grid_words(n)) * sizeof(uint32_t)
               + kContactArgBytes : 0;
}

bool field_storage(ID3D11Device* dev, UINT stride, UINT count, ComPtr<ID3D11UnorderedAccessView>& out) {
    D3D11_BUFFER_DESC desc{};
    desc.ByteWidth = count * stride;
    desc.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
    desc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    desc.StructureByteStride = stride;
    ComPtr<ID3D11Buffer> buffer;
    return SUCCEEDED(dev->CreateBuffer(&desc, nullptr, buffer.GetAddressOf())) &&
           SUCCEEDED(dev->CreateUnorderedAccessView(buffer.Get(), nullptr, out.GetAddressOf()));
}

// High grid flag is private to contact passes (volumeContacts in pt_field.hlsl).
constexpr uint32_t kContactVolume = 0x80000000u;

uint64_t contact_config(const ParticleField& f, const FieldLifeLut* life_lut) {
    uint64_t h = 14695981039346656037ULL;
    auto add = [&](auto value) {
        if constexpr (std::is_floating_point_v<decltype(value)>) {
            if (value == 0) value = 0;
        }
        uint32_t bits;
        static_assert(sizeof(value) == sizeof(bits));
        std::memcpy(&bits, &value, sizeof(bits));
        h = (h ^ bits) * 1099511628211ULL;
    };
    add(f.seed); add(f.source); add(f.count); add(f.width); add(f.height);
    add(f.lifetime); add(f.jitter_life); add(f.rate); add(f.stagger); add(f.batch);
    add(f.sampling); add(f.sample_columns); add(f.step_sec); add(f.collision_steps);
    add(f.radius); add(f.depth); add(f.focal_px); add(f.release);
    add(f.origin_x); add(f.origin_y); add(f.target_x); add(f.target_y);
    add(f.speed); add(f.accel); add(f.direction); add(f.spread);
    add(f.jitter_speed); add(f.jitter_gravity); add(f.jitter_wind);
    add(f.wind); add(f.gravity); add(f.drag); add(f.vortex);
    add(f.turbulence); add(f.frequency); add(f.attraction);
    add(f.influence);
    if (f.influence) {
        for (const float* v : {f.field_a, f.field_b, f.field_extent, f.field_shift,
                               f.field_response, f.field_wave, f.field_noise, f.field_world})
            for (int i=0; i<4; ++i) add(v[i]);
    }
    add(f.child_motion); add(f.extra_motion);
    if (f.child_motion) { add(f.child_amplitude); add(f.child_frequency); }
    add(f.radius_px); add(f.restitution); add(f.friction);
    add(f.pair_mode);
    if (f.pair_mode >= 2) {
        add(f.pair_range); add(f.pair_pull); add(f.pair_push);
    }
    add(f.fade_in); add(f.fade_out); add(f.jitter_alpha);
    add(f.opacity>0.f ? 1u : 0u); // Only zero opacity removes a contact.
    add(f.use_life_lut);
    if (f.use_life_lut != 0u && life_lut) {
        for (int i = 0; i < 65; ++i) {
            add(life_lut->alpha_speed[i][0]); // alpha_mul (contact participation)
            add(life_lut->alpha_speed[i][1]); // speed_mul (instantaneous velocity)
            add(life_lut->alpha_speed[i][2]); // cum_speed_integral (trajectory position)
        }
    }
    if (f.source==0) {
        add(f.scale_x); add(f.scale_y); add(f.threshold); add(f.binary_alpha); add(f.luma_z);
    }
    return h;
}
} // namespace

uint64_t VolGpuEngine::release_contact_scratch_locked() {
    const uint64_t bytes = contact_scratch_bytes(m_collision_capacity);
    m_buckets.Reset();
    m_impulses.Reset();
    m_contact_args_uav.Reset();
    m_contact_args.Reset();
    m_collision_capacity = 0;
    return bytes;
}

bool VolGpuEngine::run_contact_step_locked(ID3D11DeviceContext* ctx, D3D11StateGuard& guard,
    ParticleSimState& sim, const ParticleField& field, ID3D11ShaderResourceView* src,
    ID3D11UnorderedAccessView* const* outputs, int& draws) {
    const uint32_t groups = div_ceil_u32(field.count, 256u);
    auto dispatch = [&](ID3D11ComputeShader* shader, uint32_t n) {
        ctx->CSSetShader(shader, nullptr, 0);
        ctx->Dispatch(n, 1, 1);
        ++draws;
    };
    ParticleField f = field;
    auto phase = [&](uint32_t pass) {
        f.draw_pass = pass;
        return update_cb_locked(ctx, &f, sizeof(f));
    };
    auto sort_keys = [&](uint32_t passes, ID3D11Buffer* args=nullptr, uint32_t offset=0u) {
        if (!run_radix_sort_locked(ctx, guard, sim, draws, passes, args, offset)) return false;
        ctx->CSSetShaderResources(0, 1, &src);
        ctx->CSSetUnorderedAccessViews(0, 6, outputs, nullptr);
        return true;
    };
    // Solve hard contacts in their original grid first. Soft forces can
    // reach far beyond that grid; reuse the same scratch buffers at a
    // coarser scale without ever spreading a merely nearby group apart.
    const uint32_t passes=f.hash_mask<4096u ? 4u : 6u;
    const UINT zeros[4]{};
    auto advance = [&] {
        if (field.pair_mode >= 2) {
            if (field.count >= kDenseLimit) {
                f.radius_px = .5f * field.radius_px * field.pair_range;
                if (!phase(1)) return false;
                dispatch(m_cs_hash.Get(),groups);
                if (!sort_keys(passes)) return false;
                ctx->ClearUnorderedAccessViewUint(m_buckets.Get(),zeros);
                dispatch(m_cs_ranges.Get(),groups);
                f.radius_px = field.radius_px;
            }
            if (!phase(6)) return false;
            dispatch(m_cs_contact.Get(),groups);
        }
        dispatch(m_cs_advance.Get(), groups);
        return true;
    };
    if (field.pair_mode >= 2 && field.pair_mode <= 4) return advance();
    if (field.count < kDenseLimit) {
        if (!phase(0)) return false;
        dispatch(m_cs_contact.Get(), groups);
        if (!phase(2)) return false;
        dispatch(m_cs_contact.Get(), groups);
        return advance();
    }
    ID3D11Buffer* const args=m_contact_args.Get();
    auto schedule = [&] {
        ctx->CSSetUnorderedAccessViews(6,1,m_contact_args_uav.GetAddressOf(),nullptr);
        dispatch(m_cs_schedule.Get(),1);
        ID3D11UnorderedAccessView* none=nullptr;
        ctx->CSSetUnorderedAccessViews(6,1,&none,nullptr);
    };
    auto conditional = [&](ID3D11ComputeShader* shader, uint32_t offset) {
        ctx->CSSetShader(shader,nullptr,0);
        ctx->DispatchIndirect(args,offset);
        ++draws;
    };
    if (!phase(0)) return false;
    dispatch(m_cs_hash.Get(),groups);
    if (!sort_keys(passes)) return false;
    ctx->ClearUnorderedAccessViewUint(m_buckets.Get(),zeros);

    if (field.count>kPileLimit) {
        dispatch(m_cs_ranges.Get(),groups);
        schedule();
        // GPU flags gate the position snapshot, full-coordinate sort for
        // hash aliases, collective separation and final grid rebuild.
        conditional(m_cs_contact.Get(),kTailOffset);
        const bool volume=(f.grid_flags & kContactVolume)!=0;
        for (uint32_t axis=0; axis<(volume ? 3u : 2u); ++axis) {
            if (!phase(3u+axis)) return false;
            conditional(m_cs_hash.Get(),0);
            if (!sort_keys(8u,args)) return false;
        }
        // The scan-block argument covers the sparse 256-entry pivots.
        conditional(m_cs_ranges.Get(),kTailOffset+12u);
        conditional(m_cs_spread.Get(),kTailOffset);
        if (!phase(1)) return false;
        conditional(m_cs_hash.Get(),kTailOffset);
        if (!sort_keys(passes,args,kTailOffset)) return false;
    } else if (!phase(1)) return false;

    dispatch(m_cs_ranges.Get(),groups);
    dispatch(m_cs_contact.Get(),groups);
    schedule();
    // Distinct neighbor hashes bound the total candidates by count. GPU
    // arguments skip all unnecessary pages, including the entire tail.
    const uint32_t tails=tail_page_count(field.count);
    auto finish_pages = [&] {
        ctx->CSSetShader(m_cs_continue.Get(),nullptr,0);
        for (uint32_t offset=0; offset<kTailOffset; offset+=12u)
            ctx->DispatchIndirect(args,offset);
        if (tails) {
            ctx->CSSetShader(m_cs_tail.Get(),nullptr,0);
            for (uint32_t page=0; page<tails; ++page)
                ctx->DispatchIndirect(args,kTailOffset+12u*page);
        }
        draws+=static_cast<int>(3u+tails);
    };
    finish_pages();
    // The geometry is immutable in both phases, so the solve reuses the
    // queue, page bounds, and indirect arguments from degree collection.
    if (!phase(2)) return false;
    dispatch(m_cs_contact.Get(),groups);
    finish_pages();
    return advance();
}

bool VolGpuEngine::run_field_locked(ID3D11DeviceContext* ctx, D3D11StateGuard& guard, ParticleSimState& sim,
    const ParticleField& target, ID3D11ShaderResourceView* src, const FieldHistory* history,
    const FieldLifeLut* life_lut, bool reset, int& draws) {
    const bool collide = target.collision_steps != 0;
    const uint32_t groups = div_ceil_u32(target.count, 256u);
    const uint64_t bytes = uint64_t(target.count) * kContactStride;
    // The legacy solver uses packed particle snapshots, not contact residuals.
    if (!sim.snapshots.empty() && (!collide || sim.snapshots.front().contact_anchor < 0)) {
        m_vram_used_bytes -= sim.snap_bytes;
        sim.snap_bytes = 0;
        sim.snapshots.clear();
    }
    ctx->CSSetConstantBuffers(0, 1, m_cb_dynamic.GetAddressOf());
    ctx->CSSetSamplers(0, 1, m_samp_linear_clamp.GetAddressOf());
    ctx->CSSetShaderResources(0, 1, &src);
    ID3D11UnorderedAccessView* outputs[] = {
        sim.pt_uav.Get(), sim.sort_uav[0].Get(), target.graph ? m_cells_uav.Get() : nullptr,
        m_buckets.Get(), m_impulses.Get(), nullptr
    };
    ctx->CSSetUnorderedAccessViews(0, collide ? 6 : 3, outputs, nullptr);
    auto emit = [&](const ParticleField& f) {
        if (!update_cb_locked(ctx, &f, sizeof(f))) return false;
        ctx->CSSetShader(m_cs_field.Get(), nullptr, 0);
        ctx->Dispatch(groups, 1, 1);
        ++draws;
        return true;
    };
    if (!collide) return emit(target);

    const double dt = double(target.step_sec) * target.collision_steps;
    if (!(dt>0.0) || !std::isfinite(dt) || !(target.time>=0.f)) return false;
    const double exact = double(target.time) / dt;
    if (exact>double((std::numeric_limits<int>::max)())) return false;
    const double nearest = std::round(exact);
    const double tolerance = (std::min)(0.125, (std::max)(1e-5, exact * 1.5e-7));
    const bool aligned = std::abs(exact - nearest) <= tolerance;
    const int64_t tick = static_cast<int64_t>(aligned ? nearest : std::floor(exact));
    // Each segment has an absolute start, regardless of whether we arrived by
    // playback, seek, rewind or cache eviction. Animated tracks need the
    // same window as field_history in Lua. Fixed controls can retain more
    // simulation without additional history reads or extra snapshot slots.
    const uint32_t work = target.count * target.collision_steps;
    if (work==0) return false;
    const bool sampled = target.source == 0;
    const bool animated = history && !history->animated.empty();
    const bool fixed = !sampled && !animated;
    const int64_t overlap = std::clamp((12u << 20) / work, fixed ? 4u : 2u, 48u);
    const int64_t span = fixed ? std::clamp((72u << 20) / work, 8u, 384u) : overlap * 4;
    const int64_t exposure = std::clamp((4u << 20) / work, 2u, 12u);
    const int64_t anchor = sampled ? (std::max)(int64_t{0}, tick + 1 - exposure) : tick - tick % span;
    const bool blend = !sampled && anchor > 0 && tick - anchor < overlap;
    if (sampled && sim.snapshots.size() > 1) {
        m_vram_used_bytes -= sim.snap_bytes - bytes;
        sim.snap_bytes = bytes;
        sim.snapshots.resize(1);
    }
    if (sampled || reset)
        for (auto& s : sim.snapshots) s.frame = -1;

    // Validate the entire impulse history, even if the user edited a key
    // between two checkpoints without changing the current track value.
    const int64_t origin = blend ? anchor - span : anchor;
    std::array<uint64_t, 240> prefix; // span + overlap <= 5 * 48
    std::array<uint64_t, 48> entering;
    auto parameters_at = [&](int64_t t) {
        ParticleField f = target;
        if (history) history->apply(f, size_t(tick - t));
        return f;
    };
    const uint64_t fixed_config = fixed ? contact_config(target, life_lut) : 0;
    if (!sampled && animated) {
        uint64_t hash = 0, next = 0;
        for (int64_t t = origin; t <= tick; ++t) {
            const auto config = contact_config(parameters_at(t), life_lut);
            hash = (hash ^ config) * 1099511628211ULL;
            prefix[size_t(t - origin)] = hash;
            if (blend && t >= anchor) {
                next = (next ^ config) * 1099511628211ULL;
                entering[size_t(t - anchor)] = next;
            }
        }
    }
    auto prefix_at = [&](int64_t start, int64_t t) -> uint64_t {
        if (sampled) return 0;
        if (fixed) return fixed_config;
        return blend && start == anchor ? entering[size_t(t-anchor)] : prefix[size_t(t-origin)];
    };

    // The two running states and the immutable checkpoints share the existing
    // snapshot budget and eviction policy. Never evict while holding slot pointers.
    constexpr size_t max_slots = ParticleSimState::kMaxSnapshots + 2;
    sim.snapshots.reserve(max_slots);
    struct PinSlots {
        bool& pinned;
        explicit PinSlots(bool& active) : pinned(active) { pinned = true; }
        ~PinSlots() { pinned = false; }
    } pin(sim.contact_slots_pinned);
    const size_t required = blend ? 2u : 1u;
    if (sim.snapshots.size() < required) {
        const uint64_t missing = (required - sim.snapshots.size()) * bytes;
        evict_vram_to_budget_locked(missing);
        if (m_vram_used_bytes+missing>kDefaultMaxVramBytes) return false;
    }
    auto nearest_slot = [&](int64_t start) {
        GpuSnapshotSlot* best = nullptr;
        for (auto& s : sim.snapshots)
            if (s.contact_anchor == start && s.frame >= start && s.frame <= tick &&
                s.contact_prefix == prefix_at(start, s.frame) &&
                (!best || s.frame > best->frame)) best = &s;
        return best;
    };
    auto acquire = [&](GpuSnapshotSlot* running, GpuSnapshotSlot* retiring) -> GpuSnapshotSlot* {
        GpuSnapshotSlot* victim = nullptr;
        for (auto& s : sim.snapshots) {
            if (&s == running || &s == retiring) continue;
            if (s.frame < 0) return &s;
            if (!victim || std::abs(tick - s.frame) > std::abs(tick - victim->frame)) victim = &s;
        }
        if (sim.snapshots.size() < max_slots &&
            sim.snap_bytes + bytes <= ParticleSimState::kMaxSnapBudgetB &&
            m_vram_used_bytes + bytes <= kDefaultMaxVramBytes) {
            GpuSnapshotSlot slot{};
            if (make_particle_buffer(m_device.Get(), target.count, kContactStride, slot.buf, slot.srv, slot.uav)) {
                slot.bytes = bytes;
                sim.snapshots.push_back(std::move(slot));
                sim.snap_bytes += bytes;
                m_vram_used_bytes += bytes;
                return &sim.snapshots.back();
            }
        }
        return victim;
    };
    auto* live = nearest_slot(anchor);
    auto* prior = blend ? nearest_slot(anchor - span) : nullptr;
    auto start_state = [&](GpuSnapshotSlot*& s, int64_t origin) {
        if (s) return true;
        s = acquire(live, prior);
        if (!s) return false;
        s->contact_anchor = origin;
        s->contact_volume = false;
        s->frame = -1;
        return true;
    };
    if (!start_state(live, anchor) || (blend && !start_state(prior, anchor - span))) return false;
    const float damping = target.release * (target.drag + target.attraction);
    const int64_t checkpoint_stride = fixed ? (span+3)/4 : overlap;
    for (auto* state : {prior, live}) {
        if (!state) continue;
        outputs[5] = state->uav.Get();
        ctx->CSSetUnorderedAccessViews(5, 1, outputs + 5, nullptr);
        const int64_t first = state->frame < 0 ? state->contact_anchor : int64_t(state->frame) + 1;
        for (int64_t t = first; t <= tick; ++t) {
            ID3D11ShaderResourceView* saved_input = nullptr;
            if (!sampled && t > state->contact_anchor &&
                (t - state->contact_anchor) % checkpoint_stride == 0) {
                if (auto* checkpoint = acquire(live, prior)) {
                    // field_cs initializes every entry. Rotate buffers and
                    // read the old state directly, avoiding a 24 MiB copy at 1M.
                    state->buf.Swap(checkpoint->buf);
                    state->srv.Swap(checkpoint->srv);
                    state->uav.Swap(checkpoint->uav);
                    outputs[5] = state->uav.Get();
                    ctx->CSSetUnorderedAccessViews(5, 1, outputs + 5, nullptr);
                    saved_input = checkpoint->srv.Get();
                    ctx->CSSetShaderResources(5, 1, &saved_input);
                    checkpoint->frame = static_cast<int>(t - 1);
                    checkpoint->contact_anchor = state->contact_anchor;
                    checkpoint->contact_volume = state->contact_volume;
                    checkpoint->contact_prefix = prefix_at(state->contact_anchor, t - 1);
                }
            }
            state->frame = -1; // A failed submission cannot serve as history.
            ParticleField f = parameters_at(t);
            auto* step_src = src;
            if (sampled && history && t < tick && size_t(tick-t) <= history->samples.size()) {
                auto* view = history->samples[size_t(tick-t-1)].source.Get();
                if (view) step_src = view;
            }
            if (sampled) ctx->CSSetShaderResources(0, 1, &step_src);
            f.time = static_cast<float>(t * dt);
            f.collision_tick = static_cast<uint32_t>(t);
            f.history_dt = static_cast<float>(dt);
            f.history_drag = std::exp(-f.release * (f.drag + f.attraction) * f.step_sec);
            f.history_action = saved_input ? 4u : t == state->contact_anchor ? 0u : 1u;
            f.graph = f.sorted = 0;
            f.lens_blur = 0;
            if (!emit(f)) return false;
            if (saved_input) {
                ID3D11ShaderResourceView* none = nullptr;
                ctx->CSSetShaderResources(5, 1, &none);
            }
            // Earlier impulses can retain Z after the depth track reaches zero.
            // Preserve the same neighborhood in replays and checkpoint resumes.
            state->contact_volume |= has_field_z_motion(f);
            if (state->contact_volume) f.grid_flags |= kContactVolume;
            for (uint32_t step = 0; step < f.collision_steps; ++step) {
                f.iteration = step;
                if (!run_contact_step_locked(ctx, guard, sim, f, step_src, outputs, draws)) return false;
            }
        }
        state->contact_prefix = prefix_at(state->contact_anchor, tick);
        state->frame = static_cast<int>(tick);
    }
    // Always reconstruct from the same FP32 residual, including the first
    // visit to an integer tick. This also keeps graph and sort keys identical.
    ParticleField f = target;
    f.time = aligned ? static_cast<float>(tick * dt) : target.time;
    f.history_action = prior ? 3u : 2u;
    f.history_dt = aligned ? 0.f : static_cast<float>((exact - tick) * dt);
    f.history_drag = std::exp(-damping * f.history_dt);
    if (prior) {
        const float x = static_cast<float>(((aligned ? nearest : exact) - anchor) / overlap);
        f.grid_progress = x * x * (3.f - 2.f * x);
        ctx->CSSetShaderResources(5, 1, prior->srv.GetAddressOf());
    }
    return emit(f);
}

bool VolGpuEngine::prepare_field_buffers(ID3D11Device* dev, ParticleField& field) {
    if (field.collision_steps) {
        uint32_t n=4096;
        while (n<field.count) n*=2;
        field.hash_mask=n-1;
        if (n>m_collision_capacity || n*8u<m_collision_capacity) {
            m_vram_used_bytes -= release_contact_scratch_locked();
            const uint64_t bytes = contact_scratch_bytes(n);
            evict_vram_to_budget_locked(bytes);
            if (m_vram_used_bytes+bytes>kDefaultMaxVramBytes) return false;
            ComPtr<ID3D11UnorderedAccessView> grid,impulse,args_uav;
            ComPtr<ID3D11Buffer> args;
            D3D11_BUFFER_DESC desc{};
            desc.ByteWidth=kContactArgBytes;
            desc.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
            desc.MiscFlags=D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS | D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
            D3D11_UNORDERED_ACCESS_VIEW_DESC view{};
            view.Format=DXGI_FORMAT_R32_TYPELESS;
            view.ViewDimension=D3D11_UAV_DIMENSION_BUFFER;
            view.Buffer.NumElements=kContactArgBytes/4u;
            view.Buffer.Flags=D3D11_BUFFER_UAV_FLAG_RAW;
            if (!field_storage(dev,4,contact_grid_words(n),grid) || !field_storage(dev,kProposalStride,n,impulse) ||
                FAILED(dev->CreateBuffer(&desc,nullptr,args.GetAddressOf())) ||
                FAILED(dev->CreateUnorderedAccessView(args.Get(),&view,args_uav.GetAddressOf()))) return false;
            m_contact_args=std::move(args);
            m_contact_args_uav=std::move(args_uav);
            m_buckets=std::move(grid); m_impulses=std::move(impulse);
            m_collision_capacity=n;
            m_vram_used_bytes += bytes;
        }
    }
    return true;
}

bool VolGpuEngine::prepare_field_depth(ID3D11Device* dev, ID3D11DeviceContext* ctx, const ParticleField& field) {
    if (field.depth_mode<2) return true;
    if (!m_layer_test) {
        D3D11_DEPTH_STENCIL_DESC desc{};
        desc.DepthEnable=TRUE;
        desc.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;
        desc.DepthFunc=D3D11_COMPARISON_GREATER_EQUAL;
        if (FAILED(dev->CreateDepthStencilState(&desc,m_layer_test.GetAddressOf()))) return false;
    }
    UINT w=static_cast<UINT>(field.width), h=static_cast<UINT>(field.height);
    const auto current=aul2box_bus::current_render;
    const bool shared = field.depth_mode==2 && current.valid;
    if (!m_layer_depth || w!=m_layer_width || h!=m_layer_height) {
        const auto released=release_layer_targets_locked();
        m_vram_used_bytes -= (std::min)(released, m_vram_used_bytes);
        evict_vram_to_budget_locked(uint64_t(w)*h*4);
        D3D11_TEXTURE2D_DESC td{};
        td.Width=w; td.Height=h; td.MipLevels=td.ArraySize=td.SampleDesc.Count=1;
        td.Format=DXGI_FORMAT_R32_TYPELESS;
        td.BindFlags=D3D11_BIND_DEPTH_STENCIL|D3D11_BIND_SHADER_RESOURCE;
        D3D11_DEPTH_STENCIL_VIEW_DESC dsv{};
        dsv.Format=DXGI_FORMAT_D32_FLOAT;
        dsv.ViewDimension=D3D11_DSV_DIMENSION_TEXTURE2D;
        D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format=DXGI_FORMAT_R32_FLOAT;
        srv.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;
        srv.Texture2D.MipLevels=1;
        ComPtr<ID3D11Texture2D> tex;
        if (FAILED(dev->CreateTexture2D(&td,nullptr,tex.GetAddressOf())) ||
            FAILED(dev->CreateShaderResourceView(tex.Get(),&srv,m_layer_depth_srv.ReleaseAndGetAddressOf())) ||
            FAILED(dev->CreateDepthStencilView(tex.Get(),&dsv,m_layer_depth.ReleaseAndGetAddressOf()))) {
            release_layer_targets_locked();
            return false;
        }
        m_layer_width=w; m_layer_height=h;
        m_vram_used_bytes += uint64_t(w)*h*4;
    }
    if (shared && !m_layer_color) {
        const auto bytes=uint64_t(w)*h*8;
        evict_vram_to_budget_locked(bytes);
        D3D11_TEXTURE2D_DESC td{};
        td.Width=w; td.Height=h; td.MipLevels=td.ArraySize=td.SampleDesc.Count=1;
        td.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
        td.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        ComPtr<ID3D11Texture2D> tex;
        ComPtr<ID3D11ShaderResourceView> srv;
        if (SUCCEEDED(dev->CreateTexture2D(&td,nullptr,&tex)) &&
            SUCCEEDED(dev->CreateShaderResourceView(tex.Get(),nullptr,&srv)) &&
            SUCCEEDED(dev->CreateRenderTargetView(tex.Get(),nullptr,&m_layer_color))) {
            m_layer_color_srv=std::move(srv);
            m_vram_used_bytes+=bytes;
        }
    }
    auto wanted=current;
    wanted.object_id=wanted.effect_id=0;
    const bool publish = shared && m_layer_color && (m_ps_field_overlay ||
        SUCCEEDED(dev->CreatePixelShader(g_pt_field_overlay_dxbc,sizeof(g_pt_field_overlay_dxbc),nullptr,&m_ps_field_overlay)));
    if (!current.valid || !aul2box_bus::same_render(m_layer_stamp,&wanted) || publish!=m_layer_shared ||
        aul2box_bus::current_layer<m_layer_index ||
        (current.object_id==m_layer_stamp.object_id && current.effect_id==m_layer_stamp.effect_id)) {
        ctx->ClearDepthStencilView(m_layer_depth.Get(),D3D11_CLEAR_DEPTH,0.f,0);
        constexpr float clear[4]{};
        if (publish) ctx->ClearRenderTargetView(m_layer_color.Get(),clear);
    }
    m_layer_shared=publish;
    m_layer_stamp={}; // Publish only after the complete draw succeeds.
    return true;
}

bool VolGpuEngine::run_grid_locked(ID3D11DeviceContext* ctx,D3D11StateGuard& guard,
    FILTER_PROC_VIDEO* video,ID3D11Texture2D* input,D3D11_TEXTURE2D_DESC& desc,ParticleField grid,int& draws) {
    const UINT w=desc.Width+2*static_cast<UINT>(grid.origin_x);
    const UINT h=desc.Height+2*static_cast<UINT>(grid.origin_y);
    if (w>kMaxTextureDim || h>kMaxTextureDim || uint64_t(w)*h>kMaxTexturePixels ||
        !grid.grid_x || !grid.grid_y || grid.grid_x>64 || grid.grid_y>64) return false;
    const bool resize=w!=desc.Width || h!=desc.Height;
    if (resize && (!video || !video->set_image_data || !video->get_image_texture2d ||
        (video->object && video->object->is_filter_object()))) return false;
    if (!m_vs_grid && FAILED(m_device->CreateVertexShader(g_pt_grid_vs_dxbc,sizeof(g_pt_grid_vs_dxbc),
            nullptr,m_vs_grid.GetAddressOf()))) return false;
    if (!m_ps_grid && FAILED(m_device->CreatePixelShader(g_pt_grid_ps_dxbc,sizeof(g_pt_grid_ps_dxbc),
            nullptr,m_ps_grid.GetAddressOf()))) return false;

    // Finish every pass offscreen before replacing the host image. Resizing
    // invalidates the host source, so retain a GPU copy for a failed resize.
    guard.unbind_hazards();
    auto output=acquire_tex_locked(w,h,desc.Format,false,true);
    if (!output) return false;
    ScopedTex saved;
    ComPtr<ID3D11ShaderResourceView> direct;
    if (!resize && (desc.BindFlags&D3D11_BIND_SHADER_RESOURCE))
        m_device->CreateShaderResourceView(input,nullptr,direct.GetAddressOf());
    if (!direct) {
        saved=acquire_tex_locked(desc.Width,desc.Height,desc.Format);
        if (!saved) return false;
        ctx->CopySubresourceRegion(saved->tex.Get(),0,0,0,0,input,0,nullptr);
    }
    auto* source=direct ? direct.Get() : saved->srv.Get();
    auto* target=output->rtv.Get();
    const float clear[4]{};
    ctx->ClearRenderTargetView(target,clear);
    ctx->OMSetRenderTargets(1,&target,nullptr);
    ctx->OMSetBlendState(m_bs_premul_alpha.Get(),clear,0xffffffffu);
    ctx->OMSetDepthStencilState(m_ds_disabled.Get(),0);
    ctx->RSSetState(m_rs_cull_none.Get());
    D3D11_VIEWPORT viewport{0,0,static_cast<float>(w),static_cast<float>(h),0,1};
    ctx->RSSetViewports(1,&viewport);
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(m_vs_grid.Get(),nullptr,0);
    ctx->VSSetShaderResources(0,1,&source);
    ctx->VSSetConstantBuffers(0,1,m_cb_dynamic.GetAddressOf());
    ctx->PSSetShader(m_ps_grid.Get(),nullptr,0);
    grid.width=static_cast<float>(desc.Width);
    grid.height=static_cast<float>(desc.Height);
    const auto draw=[&](UINT pass,UINT vertices,UINT instances) {
        grid.draw_pass=pass;
        if (!update_cb_locked(ctx,&grid,sizeof(grid))) return false;
        ctx->DrawInstanced(vertices,instances,0,0);
        ++draws;
        return true;
    };
    const UINT cells=grid.grid_x*grid.grid_y;
    if (grid.face_opacity>0 && !draw(2,3,cells*2)) return false;
    if (grid.edge_opacity>0 && grid.grid_progress>0 &&
        (grid.edge_width>0 || grid.grid_line_y>0 || grid.grid_diagonal>0) && !draw(1,6,cells*5)) return false;
    if (grid.size>0 && grid.opacity>0 &&
        !draw(0,(grid.grid_flags&4u) ? 6u : 36u,(grid.grid_x+1)*(grid.grid_y+1))) return false;
    guard.unbind_hazards();
    auto* dst=input;
    if (resize) {
        const auto resized=[&](UINT width,UINT height) -> ID3D11Texture2D* {
            video->set_image_data(nullptr,static_cast<int>(width),static_cast<int>(height));
            auto* tex=video->get_image_texture2d();
            if (!tex) return nullptr;
            D3D11_TEXTURE2D_DESC d{};
            tex->GetDesc(&d);
            ComPtr<ID3D11Device> owner;
            tex->GetDevice(owner.GetAddressOf());
            return owner.Get()==m_device.Get() && d.Width==width && d.Height==height &&
                d.Format==desc.Format && d.SampleDesc.Count==1 ? tex : nullptr;
        };
        dst=resized(w,h);
        if (!dst) {
            if (auto* restore=resized(desc.Width,desc.Height))
                ctx->CopySubresourceRegion(restore,0,0,0,0,saved->tex.Get(),0,nullptr);
            return false;
        }
        dst->GetDesc(&desc);
    }
    ctx->CopySubresourceRegion(dst,0,0,0,0,output->tex.Get(),0,nullptr);
    return true;
}

bool VolGpuEngine::run_particles_locked(
    ID3D11Device* dev,
    ID3D11DeviceContext* ctx,
    D3D11StateGuard& guard,
    FILTER_PROC_VIDEO* video,
    ID3D11Texture2D* obj_tex,
    D3D11_TEXTURE2D_DESC& obj_desc,
    int frame,
    double ,
    const ParticleParams& p,
    int& out_draws, const Aul2ParticleStage* stage, bool* drawn) {

    const uint32_t max_allowed = active_max_particles();
    const uint32_t count = std::clamp(p.particle_count, p.field.count ? 1u : kMinParticles, max_allowed);
    const int target_frame = (std::max)(frame, 0);
    const int base_substeps = active_particle_substeps();

    int64_t stream_id = p.sim_id;
    const auto& owner = aul2box_bus::current_render;
    if (p.field.count && owner.valid) {
        // A reference render and an ordinary render can interleave on one device.
        uint64_t key = static_cast<uint64_t>(p.sim_id);
        for (uint64_t part : {uint64_t(owner.scene_id), uint64_t(owner.object_id),
                              uint64_t(owner.effect_id), uint64_t(owner.reference)})
            key = (key ^ part) * 1099511628211ULL;
        stream_id = static_cast<int64_t>(key | (1ull << 63));
    }
    ParticleSimState* sim = get_or_create_sim_locked(stream_id, count);
    if (!sim) return false;

    struct ScopedSimPin {
        ParticleSimState* ptr = nullptr;
        explicit ScopedSimPin(ParticleSimState* s) noexcept : ptr(s) { if (ptr) ptr->in_use = true; }
        ~ScopedSimPin() noexcept { if (ptr) ptr->in_use = false; }
        ScopedSimPin(const ScopedSimPin&) = delete;
        ScopedSimPin& operator=(const ScopedSimPin&) = delete;
    } sim_pin(sim);

    ParticleField field = p.field;
    const bool use_field = field.count != 0;
    UINT out_w = obj_desc.Width;
    UINT out_h = obj_desc.Height;
    bool resize_out = false;
    if (use_field && !stage && p.width >= 64 && p.height >= 64 &&
        video && video->set_image_data && video->get_image_texture2d &&
        (!video->object || !video->object->is_filter_object())) {
        const UINT req_w = static_cast<UINT>(std::clamp(p.width, 64, static_cast<int>(kMaxTextureDim)));
        const UINT req_h = static_cast<UINT>(std::clamp(p.height, 64, static_cast<int>(kMaxTextureDim)));
        if ((req_w != obj_desc.Width || req_h != obj_desc.Height) &&
            uint64_t(req_w) * req_h <= kMaxTexturePixels) {
            out_w = req_w;
            out_h = req_h;
            resize_out = true;
        }
    }

    const float fixed_dt = clamp_f(p.dt, 0.0005f, 0.5f);
    const int min_fps_substeps = (fixed_dt > 0.025f)
        ? clamp_i(static_cast<int>(std::ceil(fixed_dt / 0.025f)), 1, 16)
        : 1;
    const int sim_substeps = clamp_i(base_substeps * min_fps_substeps, 1, 16);
    const float target_sim_time = static_cast<float>(target_frame) * fixed_dt;
    const float aspect = static_cast<float>(out_w) / static_cast<float>((std::max)(out_h, 1u));

    CameraBasis cam = build_orbit_camera(
        out_w, out_h,
        p.cam_yaw_deg, p.cam_pitch_deg, p.cam_orbit_speed,
        p.cam_dist, p.cam_fov_deg, target_sim_time);

    ScopedTex src_copy;
    ID3D11ShaderResourceView* src_srv = m_dummy_rgba_srv.Get();
    uint32_t src_w = 0;
    uint32_t src_h = 0;
    uint32_t collect_gw = 0u;
    uint32_t collect_gh = 0u;
    if (use_field) {
        field.count = count;
        field.src_width = static_cast<float>(obj_desc.Width);
        field.src_height = static_cast<float>(obj_desc.Height);
        field.use_life_lut = p.life_lut ? 1u : 0u;
        if (field.collision_steps > 0u && base_substeps > 1) {
            const uint32_t scaled_steps = (std::min)(field.collision_steps * static_cast<uint32_t>(base_substeps), 16u);
            field.step_sec = field.step_sec * static_cast<float>(field.collision_steps) / static_cast<float>(scaled_steps);
            field.collision_steps = scaled_steps;
        }
    }
    // Stable sorting a flat emitter would only reproduce its original id order.
    const bool spatial = has_field_z_motion(field) || field.collision_steps != 0u;
    const bool need_sort = active_gpu_sort() && p.blend_mode == 1 && (!use_field || (field.points && spatial));
    // The non-field simulation also writes keys in its initialization and step passes.
    if ((!use_field || need_sort || field.collision_steps) && !sim->sort_buf[0]) {
        const uint64_t bytes = uint64_t(count) * kSortEntryBytes;
        evict_vram_to_budget_locked(bytes);
        if (!make_particle_buffer(dev, count, kSortEntryBytes,
                                  sim->sort_buf[0], sim->sort_srv[0], sim->sort_uav[0])) return false;
        sim->vram_bytes += bytes;
        m_vram_used_bytes += bytes;
    }
    const bool need_layer_rgb = !use_field && p.emitter_shape == 4;
    const bool panorama = use_field && field.reflection == 2 && (field.reflectivity > 0 || field.basis[0][3] > 0) &&
                          (field.points || field.face_opacity > 0);
    const bool field_source = use_field && (field.source == 0 || field.sprite == 3 || panorama || resize_out);
    // Sampling completes before we bind the object as a render target.
    // Sprites, environment maps, and resized canvases keep a GPU copy of the original image.
    ComPtr<ID3D11ShaderResourceView> frame_view;
    if ((!resize_out && field_source && !panorama && (stage || field.sprite != 3)) ||
        (!use_field && (need_layer_rgb || p.use_obstacle))) {
        const aul2box::HostTextureViews io(dev, obj_tex, obj_desc, obj_desc.Format, aul2box::TexturePass::ReadOnly);
        frame_view = io.input;
    }
    if (frame_view) {
        src_srv = frame_view.Get();
        src_w = obj_desc.Width;
        src_h = obj_desc.Height;
    } else if (field_source || need_layer_rgb || p.use_obstacle) {
        if (panorama && (field.roughness > 0 || field.basis[1][3] > 0 || field.material_mode))
            src_copy = acquire_tex_locked(obj_desc.Width, obj_desc.Height, obj_desc.Format, true);
        if (!src_copy) src_copy = acquire_tex_locked(obj_desc.Width, obj_desc.Height, obj_desc.Format);
        if (!src_copy) return false;
        ctx->CopySubresourceRegion(src_copy->tex.Get(), 0, 0, 0, 0, obj_tex, 0, nullptr);
        src_srv = src_copy->srv.Get();
        if (src_copy->mip_levels > 1) {
            ctx->GenerateMips(src_srv);
            field.max_mip = static_cast<float>(src_copy->mip_levels - 1);
        }
        src_w = obj_desc.Width;
        src_h = obj_desc.Height;
    }

    if (need_layer_rgb && src_w > 0u && src_h > 0u) {
        if (!collect_layer_pixels_locked(ctx, guard, src_srv, src_w, src_h, collect_gw, collect_gh)) return false;
        out_draws += 2;
    } else if (!use_field && ensure_emit_collector_locked()) {
        const UINT zeros[4] = { 0u, 0u, 0u, 0u };
        ctx->ClearUnorderedAccessViewUint(m_emit_counter_uav.Get(), zeros);
    }

    const bool read_depth = use_field ? (field.depth_mode==1 || field.depth_mode==2) : p.use_depth_collision;
    ExternalDepthRef ext_depth = read_depth ? discover_external_depth_srv_locked(dev) : ExternalDepthRef{};
    ComPtr<ID3D11ShaderResourceView> probe, irradiance, brdf_lut;
    if (use_field) {
        field.depth_source = ext_depth.srv ? ext_depth.source_type : 0u;
        field.depth_near   = ext_depth.near_z;
        field.depth_far    = ext_depth.far_z;
        field.basis[0][0]=field.basis[1][1]=field.basis[2][2]=1;
        field.focal_px=(std::max)(static_cast<float>(out_w),static_cast<float>(out_h));
        field.reflection_focal_px=field.focal_px;
        if (panorama) field.env_source=2;
        if (field.reflection==1 || panorama || field.depth_mode!=0) {
            auto acquire=aul2box_bus::resolve_symbol<Aul2AcquireIblFn>(aul2box_bus::kModMesh3D,"Mesh3D_AcquireIBL");
            auto stamp=aul2box_bus::current_render;
            stamp.object_id=stamp.effect_id=0;
            Aul2SceneLighting light{};
            light.struct_size=field.reflection==1 && field.material_mode
                ? static_cast<uint32_t>(sizeof(light)) : kAul2LightingViewSize;
            if (acquire && stamp.valid) probe.Attach(acquire(dev,&stamp,&light));
            if (probe) {
                if (field.reflection==1 || panorama) {
                    if (light.focal_px>0) {
                        const float scale=light.viewport_height ? static_cast<float>(out_h)/light.viewport_height : 1.f;
                        field.reflection_focal_px=light.focal_px*scale;
                    }
                    for (int row=0;row<3;++row)
                        std::memcpy(field.basis[row],light.camera_to_world[row],3*sizeof(float));
                }
                if (field.reflection==1) {
                    irradiance.Attach(light.irradiance);
                    brdf_lut.Attach(light.brdf_lut);
                    field.env_source=irradiance && brdf_lut ? 3u : 1u;
                    field.yaw+=light.yaw_rad;
                    field.max_mip=light.max_mip;
                    field.light_gain=light.intensity;
                }
                if (field.depth_mode!=0) {
                    if (field.plane_depth<=0 && light.origin_depth>.001f) field.plane_depth=light.origin_depth;
                    if (!stage && light.focal_px>0) field.focal_px=light.viewport_height>0
                        ? light.focal_px*out_h/light.viewport_height : light.focal_px;
                }
            }
        }
        if (field.plane_depth<=0) field.plane_depth=4;
        if (field.units_per_pixel<=0) field.units_per_pixel=field.plane_depth/field.focal_px;
    }

    auto fill_step_cb = [&](int step_f, float step_dt, float step_time) -> CBParticleStep {
        const CameraBasis step_cam = (std::abs(p.cam_orbit_speed) > 1e-6f && std::abs(step_time - target_sim_time) > 1e-6f)
            ? build_orbit_camera(out_w, out_h, p.cam_yaw_deg, p.cam_pitch_deg, p.cam_orbit_speed,
                                 p.cam_dist, p.cam_fov_deg, step_time)
            : cam;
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
        cb.sim_time          = step_time;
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
        cb.cam_pos_dist[0]   = step_cam.pos.x;
        cb.cam_pos_dist[1]   = step_cam.pos.y;
        cb.cam_pos_dist[2]   = step_cam.pos.z;
        cb.cam_pos_dist[3]   = step_cam.dist;
        cb.cam_fwd_fov[0]    = step_cam.fwd.x;
        cb.cam_fwd_fov[1]    = step_cam.fwd.y;
        cb.cam_fwd_fov[2]    = step_cam.fwd.z;
        cb.cam_fwd_fov[3]    = step_cam.tan_half_fov;
        cb.cam_right_near[0] = step_cam.right.x;
        cb.cam_right_near[1] = step_cam.right.y;
        cb.cam_right_near[2] = step_cam.right.z;
        cb.cam_right_near[3] = ext_depth.near_z;
        cb.cam_up_far[0]     = step_cam.up.x;
        cb.cam_up_far[1]     = step_cam.up.y;
        cb.cam_up_far[2]     = step_cam.up.z;
        cb.cam_up_far[3]     = ext_depth.far_z;
        cb.depth_params[0]   = clamp_f(p.depth_thickness, 0.15f, 4.0f);
        cb.depth_params[1]   = static_cast<float>(collect_gw);
        cb.depth_params[2]   = static_cast<float>(collect_gh);
        cb.depth_params[3]   = (p.use_depth_collision && ext_depth.srv) ? 1.0f : 0.0f;
        cb.view_proj         = step_cam.view_proj_t;
        return cb;
    };

    // Deterministic replay boundary: all physics, step size, substep count,
    // collision and camera-coupled parameters are hashed into cfg_hash so
    // changing any state-affecting parameter on a paused frame triggers clean
    // re-initialization. Cold jumps replay from frame 0 (or nearest snapshot)
    // using the current frame's parameters and source texture.
    const uint32_t ext_depth_kind = ext_depth.srv ? ext_depth.source_type : 0u;
    const uint64_t cfg_hash = use_field ? 0 : hash_particle_state_config(
        p, fixed_dt, sim_substeps, out_w, out_h, src_w, src_h,
        ext_depth_kind, ext_depth.near_z, ext_depth.far_z);
    bool need_init = p.reset || (sim->last_frame < 0) || (sim->config_hash != cfg_hash);
    if (use_field) {
        // Field contacts have their own simulation clock, independent of the legacy solver.
        sim->last_frame = -1;
        need_init = false;
    } else if (need_init) {
        m_vram_used_bytes = (m_vram_used_bytes >= sim->snap_bytes) ? (m_vram_used_bytes - sim->snap_bytes) : 0;
        sim->snapshots.clear();
        sim->snap_bytes  = 0;
        sim->last_frame  = -1;
        sim->config_hash = 0;
    } else if (target_frame < sim->last_frame) {
        CBParticleStep restore_cb = fill_step_cb(target_frame, 0.0f, target_sim_time);
        if (!restore_nearest_snapshot_locked(ctx, guard, *sim, target_frame, &restore_cb, sizeof(restore_cb))) {
            need_init = true;
            m_vram_used_bytes = (m_vram_used_bytes >= sim->snap_bytes) ? (m_vram_used_bytes - sim->snap_bytes) : 0;
            sim->snapshots.clear();
            sim->snap_bytes  = 0;
            sim->last_frame  = -1;
            sim->config_hash = 0;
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
        sim->config_hash = cfg_hash;
        sim->last_frame  = 0;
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

    if (use_field) {
        guard.unbind_hazards();
        field.width = static_cast<float>(out_w);
        field.height = static_cast<float>(out_h);
        if (!field.grid_y) field.grid_y = std::clamp(static_cast<uint32_t>(field.grid_x / aspect + 0.5f), 2u, 128u);
        field.sorted = need_sort;
        if (p.life_lut) {
            if (!m_cb_life_lut) {
                D3D11_BUFFER_DESC lbd{};
                lbd.ByteWidth      = sizeof(FieldLifeLut);
                lbd.Usage          = D3D11_USAGE_DYNAMIC;
                lbd.BindFlags      = D3D11_BIND_CONSTANT_BUFFER;
                lbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
                if (FAILED(dev->CreateBuffer(&lbd, nullptr, m_cb_life_lut.GetAddressOf()))) return false;
            }
            D3D11_MAPPED_SUBRESOURCE mapped{};
            if (FAILED(ctx->Map(m_cb_life_lut.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return false;
            std::memcpy(mapped.pData, p.life_lut.get(), sizeof(FieldLifeLut));
            ctx->Unmap(m_cb_life_lut.Get(), 0);
            ID3D11Buffer* lut_cb = m_cb_life_lut.Get();
            ctx->CSSetConstantBuffers(2, 1, &lut_cb);
        }
        if (!prepare_field_buffers(dev,field)) return false;
        if (field.graph && !m_cells_uav) {
            D3D11_BUFFER_DESC desc{};
            // Nearest and runner-up packed keys, reset together on every evaluated frame.
            desc.ByteWidth = 2u * 128u * 128u * sizeof(uint32_t);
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
        if (field.collision_steps && count >= kDenseLimit && !ensure_radix_buffers_locked(*sim)) return false;
        if (!run_field_locked(ctx, guard, *sim, field, src_srv, p.history.get(), p.life_lut.get(), p.reset, out_draws)) return false;
        guard.unbind_compute_io();
    } else if (start_f <= target_frame) {
        guard.unbind_compute_io();
        ctx->CSSetShader(m_cs_pt_step.Get(), nullptr, 0);
        ctx->CSSetConstantBuffers(0, 1, &cb0);
        ctx->CSSetSamplers(0, 1, &samp0);
        ctx->CSSetShaderResources(0, 4, step_srvs);
        ID3D11UnorderedAccessView* uavs[2] = { sim->pt_uav.Get(), sim->sort_uav[0].Get() };
        ctx->CSSetUnorderedAccessViews(0, 2, uavs, nullptr);

        const float dt_sub = fixed_dt / static_cast<float>(sim_substeps);
        for (int64_t step = start_f; step <= target_frame; ++step) {
            const int f = static_cast<int>(step);
            CBParticleStep step_cb{};
            for (int sub = 0; sub < sim_substeps; ++sub) {
                const float sub_time = (sim_substeps > 1)
                    ? (static_cast<float>((std::max)(f - 1, 0)) +
                       static_cast<float>(sub + 1) / static_cast<float>(sim_substeps)) * fixed_dt
                    : static_cast<float>((std::max)(f, 0)) * fixed_dt;
                step_cb = fill_step_cb(f, dt_sub, sub_time);
                if (sim_substeps > 1) {
                    step_cb.step_index = static_cast<uint32_t>((std::max)(f, 0)) * static_cast<uint32_t>(sim_substeps) +
                        static_cast<uint32_t>(sub);
                }
                if (!update_cb_locked(ctx, &step_cb, sizeof(step_cb))) {
                    guard.unbind_compute_io();
                    if (sub > 0) {
                        // Earlier substeps mutated pt_buf in-place; invalidate so retry re-initializes cleanly.
                        sim->last_frame = -1;
                    }
                    return false;
                }
                ctx->Dispatch(groups_pt, 1u, 1u);
                ++out_draws;
            }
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
        CBParticleStep step_cb = fill_step_cb(target_frame, 0.0f, target_sim_time);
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

    guard.unbind_hazards();

    auto draw_field = [&](const Aul2ParticleView* camera) {
        auto params=field;
        ID3D11ShaderResourceView* inputs[]={
            frame_view && !stage ? m_dummy_rgba_srv.Get() : src_srv,
            camera ? nullptr : ext_depth.srv.Get(),probe.Get(),irradiance.Get(),brdf_lut.Get()};
        if (camera) {
            if (!m_vs_field_scene && FAILED(dev->CreateVertexShader(g_pt_field_scene_vs_dxbc,
                sizeof(g_pt_field_scene_vs_dxbc),nullptr,&m_vs_field_scene))) return false;
            if (!m_ps_field_scene && FAILED(dev->CreatePixelShader(g_pt_field_scene_ps_dxbc,
                sizeof(g_pt_field_scene_ps_dxbc),nullptr,&m_ps_field_scene))) return false;
            if (!m_field_view) {
                D3D11_BUFFER_DESC bd{};
                bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
                bd.ByteWidth=offsetof(Aul2ParticleView,basis);
                if (FAILED(dev->CreateBuffer(&bd,nullptr,&m_field_view))) return false;
            }
            ctx->UpdateSubresource(m_field_view.Get(),0,nullptr,camera,0,0);
            ctx->VSSetConstantBuffers(1,1,m_field_view.GetAddressOf());
            ctx->PSSetConstantBuffers(1,1,m_field_view.GetAddressOf());
            for (int row=0;row<3;++row)
                std::memcpy(params.basis[row],camera->basis[row],3*sizeof(float));
            if (field.reflection==1 && camera->specular) {
                inputs[2]=camera->specular;
                inputs[3]=camera->irradiance;
                inputs[4]=camera->brdf_lut;
                params.env_source=inputs[3] && inputs[4] ? 3u : 1u;
                params.yaw=p.field.yaw+camera->env_yaw;
                params.light_gain=camera->env_intensity;
                params.max_mip=camera->env_max_mip;
            }
            params.plane_depth=p.field.plane_depth;
            params.units_per_pixel=p.field.units_per_pixel;
            params.depth_source=0;
            params.depth_mode=p.blend_mode==1 ? 5u : 4u;
            params.sorted=0;
        } else if (field.depth_mode==2 && m_layer_shared && p.blend_mode!=1) {
            params.depth_mode=4u;
        }
        ctx->RSSetState(m_rs_cull_none.Get());
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(camera ? m_vs_field_scene.Get() : m_vs_field.Get(),nullptr,0);
        ctx->VSSetConstantBuffers(0,1,&cb0);
        ID3D11ShaderResourceView* vertices[]={sim->pt_srv.Get(),sim->sort_srv[0].Get(),m_cells_srv.Get()};
        ctx->VSSetShaderResources(0,3,vertices);
        auto* ps=field.depth_mode>=2 && m_layer_shared ? m_ps_field_overlay.Get() : m_ps_field.Get();
        ctx->PSSetShader(camera ? m_ps_field_scene.Get() : ps,nullptr,0);
        ctx->PSSetConstantBuffers(0,1,&cb0);
        ctx->PSSetShaderResources(0,5,inputs);
        ID3D11SamplerState* samplers[]={samp0,m_samp_panorama.Get()};
        ctx->PSSetSamplers(0,2,samplers);
        auto draw = [&](uint32_t pass, uint32_t vertex_count, uint32_t instances) {
            params.draw_pass=pass;
            if (!update_cb_locked(ctx,&params,sizeof(params))) return false;
            ctx->DrawInstanced(vertex_count,instances,0,0);
            ++out_draws;
            return true;
        };
        const uint32_t cells=field.grid_x*field.grid_y;
        if (field.face_opacity>0 && !draw(2,3,cells*2)) return false;
        if (field.edge_opacity>0 && field.edge_width>0 && !draw(1,6,cells*3)) return false;
        return !field.points || draw(0,6,count);
    };
    if (stage && drawn) {
        const Aul2ParticleScene scene{sizeof(Aul2ParticleScene),&draw_field,
            [](void* state,const Aul2ParticleView* camera) {
                return (*static_cast<decltype(draw_field)*>(state))(camera);
            }};
        if (stage->submit(stage->state,&scene)) {
            m_layer_stamp={};
            *drawn=true;
            return true;
        }
    }

    if (need_sort && !run_radix_sort_locked(ctx,guard,*sim,out_draws)) return false;
    guard.unbind_hazards();
    if (use_field && !prepare_field_depth(dev,ctx,field)) return false;

    ComPtr<ID3D11RenderTargetView> direct_rtv;
    ScopedTex fallback_rt;
    ID3D11RenderTargetView* target_rtv = nullptr;
    // Do not clear the only copy of a media object's image before all
    // particle passes succeed. A pooled target is committed after drawing.
    if (!resize_out && !stage && !(use_field && p.clear_bg) && (obj_desc.BindFlags & D3D11_BIND_RENDER_TARGET) != 0 && obj_desc.SampleDesc.Count == 1) {
        if (SUCCEEDED(dev->CreateRenderTargetView(obj_tex, nullptr, direct_rtv.GetAddressOf()))) {
            target_rtv = direct_rtv.Get();
        }
    }
    if (!target_rtv) {
        fallback_rt = acquire_tex_locked(out_w, out_h, obj_desc.Format, false, true);
        if (!fallback_rt) return false;
        target_rtv = fallback_rt->rtv.Get();
        if (resize_out) {
            const float clear_col[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
            ctx->ClearRenderTargetView(target_rtv, clear_col);
            if (!p.clear_bg && src_copy) {
                const UINT copy_w = (std::min)(src_w, out_w);
                const UINT copy_h = (std::min)(src_h, out_h);
                const UINT sx0 = (src_w > out_w) ? (src_w - out_w) / 2u : 0u;
                const UINT sy0 = (src_h > out_h) ? (src_h - out_h) / 2u : 0u;
                const UINT dx0 = (out_w > src_w) ? (out_w - src_w) / 2u : 0u;
                const UINT dy0 = (out_h > src_h) ? (out_h - src_h) / 2u : 0u;
                D3D11_BOX box{ sx0, sy0, 0u, sx0 + copy_w, sy0 + copy_h, 1u };
                ctx->CopySubresourceRegion(fallback_rt->tex.Get(), 0, dx0, dy0, 0, src_copy->tex.Get(), 0, &box);
            }
        } else if (!p.clear_bg) {
            ctx->CopySubresourceRegion(fallback_rt->tex.Get(), 0, 0, 0, 0, obj_tex, 0, nullptr);
        }
    }

    if (p.clear_bg && !resize_out) {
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
    vp.Width    = static_cast<float>(out_w);
    vp.Height   = static_cast<float>(out_h);
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;

    const bool use_z=use_field && field.depth_mode>=2;
    ID3D11RenderTargetView* outputs[]={target_rtv,m_layer_color.Get()};
    ctx->OMSetRenderTargets(use_z && m_layer_shared ? 2u : 1u, outputs, use_z ? m_layer_depth.Get() : nullptr);
    const float blend_f[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    ctx->OMSetBlendState(p.blend_mode == 1 ? m_bs_premul_alpha.Get() : m_bs_additive_hdr.Get(), blend_f, 0xFFFFFFFFu);
    ctx->OMSetDepthStencilState(use_z ? m_layer_test.Get() : m_ds_disabled.Get(), 0);
    ctx->RSSetState(m_rs_cull_none.Get());
    ctx->RSSetViewports(1, &vp);

    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    if (use_field) {
        if (!draw_field(nullptr)) return false;
    } else {
        ctx->VSSetShader(m_vs_pt_draw.Get(), nullptr, 0);
        ctx->VSSetConstantBuffers(0, 1, &cb0);
        ID3D11ShaderResourceView* vs_srvs[2] = { sim->pt_srv.Get(), sim->sort_srv[0].Get() };
        ctx->VSSetShaderResources(0, 2, vs_srvs);
        ctx->PSSetShader(m_ps_pt_draw.Get(), nullptr, 0);
        ctx->DrawInstanced(6u, count, 0u, 0u);
        ++out_draws;
    }

    guard.unbind_hazards();

    if (fallback_rt) {
        auto* dst = obj_tex;
        if (resize_out) {
            const auto resized = [&](UINT width, UINT height) -> ID3D11Texture2D* {
                video->set_image_data(nullptr, static_cast<int>(width), static_cast<int>(height));
                auto* tex = video->get_image_texture2d();
                if (!tex) return nullptr;
                D3D11_TEXTURE2D_DESC d{};
                tex->GetDesc(&d);
                ComPtr<ID3D11Device> owner_dev;
                tex->GetDevice(owner_dev.GetAddressOf());
                return owner_dev.Get() == m_device.Get() && d.Width == width && d.Height == height &&
                       d.Format == obj_desc.Format && d.SampleDesc.Count == 1 ? tex : nullptr;
            };
            dst = resized(out_w, out_h);
            if (!dst) {
                if (src_copy) {
                    if (auto* restore = resized(obj_desc.Width, obj_desc.Height))
                        ctx->CopySubresourceRegion(restore, 0, 0, 0, 0, src_copy->tex.Get(), 0, nullptr);
                }
                return false;
            }
            dst->GetDesc(&obj_desc);
        }
        ctx->CopySubresourceRegion(dst, 0, 0, 0, 0, fallback_rt->tex.Get(), 0, nullptr);
    }
    if (use_z) {
        m_layer_stamp=aul2box_bus::current_render;
        m_layer_index=aul2box_bus::current_layer;
        m_foreground={sizeof(Aul2ParticleForeground),nullptr,nullptr,field.plane_depth,
            field.units_per_pixel,field.depth_bias,field.softness,
            p.field.plane_depth<=0 ? 1u : 0u,p.field.units_per_pixel<=0 ? 1u : 0u,out_w,out_h};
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
    cb.depth_near = depth.near_z;
    cb.depth_far  = depth.far_z;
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
    cb.depth_near = depth.near_z;
    cb.depth_far  = depth.far_z;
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
    cb.depth_range[0]    = ext_depth.near_z;
    cb.depth_range[1]    = ext_depth.far_z;
    cb.depth_range[2]    = 0.0f;
    cb.depth_range[3]    = 0.0f;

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
    const uint64_t grid_bytes  = grid_nodes * 24ULL;
    const uint64_t gvel_bytes  = grid_nodes * 8ULL;
    const uint64_t splat_bytes = static_cast<uint64_t>(s_res) * s_res * 32ULL;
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

    // Zero-stall transactional GPU-to-GPU MPM snapshot ring!
    bool recycle_front = false;
    GpuSnapshotSlot new_slot{};
    ID3D11Buffer* target_buf = nullptr;
    if (!sim.snapshots.empty() &&
        (sim.snapshots.size() >= MpmSimState::kMaxSnapshots ||
         sim.snap_bytes + blob_bytes > MpmSimState::kMaxSnapBudgetB)) {
        if (sim.snapshots.front().buf && sim.snapshots.front().bytes == blob_bytes) {
            recycle_front = true;
            target_buf    = sim.snapshots.front().buf.Get();
        }
    }

    if (!recycle_front) {
        evict_vram_to_budget_locked(blob_bytes);
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth           = static_cast<UINT>(blob_bytes);
        bd.Usage               = D3D11_USAGE_DEFAULT;
        bd.BindFlags           = D3D11_BIND_SHADER_RESOURCE;
        bd.MiscFlags           = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        bd.StructureByteStride = kMpmParticleBytes;
        if (FAILED(m_device->CreateBuffer(&bd, nullptr, new_slot.buf.GetAddressOf()))) {
            return;
        }
        new_slot.bytes = blob_bytes;
        target_buf     = new_slot.buf.Get();
    }

    ctx->CopyResource(target_buf, sim.pt_buf.Get());
    if (recycle_front) {
        GpuSnapshotSlot recycled = std::move(sim.snapshots.front());
        sim.snapshots.erase(sim.snapshots.begin());
        recycled.frame = frame;
        sim.snapshots.push_back(std::move(recycled));
    } else {
        while (!sim.snapshots.empty() &&
               (sim.snapshots.size() >= MpmSimState::kMaxSnapshots ||
                sim.snap_bytes + blob_bytes > MpmSimState::kMaxSnapBudgetB)) {
            uint64_t old_b = sim.snapshots.front().bytes;
            sim.snap_bytes    = (sim.snap_bytes >= old_b) ? (sim.snap_bytes - old_b) : 0;
            m_vram_used_bytes = (m_vram_used_bytes >= old_b) ? (m_vram_used_bytes - old_b) : 0;
            sim.snapshots.erase(sim.snapshots.begin());
        }
        new_slot.frame     = frame;
        sim.snap_bytes    += blob_bytes;
        m_vram_used_bytes += blob_bytes;
        sim.snapshots.push_back(std::move(new_slot));
    }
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

    const uint32_t max_mpm = (std::min)(kMaxMpmParticles, active_max_particles());
    const uint32_t count    = std::clamp(p.particle_count, kMinMpmParticles, (std::max)(kMinMpmParticles, max_mpm));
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

    const float fixed_dt = clamp_f(p.dt, 0.0005f, 0.5f);
    static constexpr float kBaseE[4]  = { 10.0f, 16.0f, 20.0f, 24.0f };
    static constexpr float kBaseNu[4] = { 0.20f, 0.25f, 0.20f, 0.25f };
    const float young_e = kBaseE[mat_id] * clamp_f(p.stiffness, 0.1f, 4.0f);
    const float nu      = kBaseNu[mat_id];
    const float mu0     = young_e / (2.0f * (1.0f + nu));
    const float lam0    = (young_e * nu) / ((1.0f + nu) * (1.0f - 2.0f * nu));
    const float c_wave  = std::sqrt((std::max)(lam0 + 2.0f * mu0, 1.0f));
    const float dx      = 1.0f / static_cast<float>(grid_res);
    const float dt_cfl  = 0.32f * dx / (std::max)(c_wave, 0.5f);
    const int   max_ss  = (grid_res >= 256u) ? 64 : 48;
    const int   min_ss  = clamp_i(
        static_cast<int>(std::ceil(((grid_res >= 256u) ? 12.0f : 8.0f) * (fixed_dt * 60.0f))),
        4, max_ss);
    const int   auto_ss = clamp_i(static_cast<int>(std::ceil(fixed_dt / dt_cfl)), min_ss, max_ss);
    const int   substeps = (p.substeps > 0) ? clamp_i(p.substeps, 4, 64) : auto_ss;
    const float dt_sub   = fixed_dt / static_cast<float>(substeps);

    ID3D11ShaderResourceView* effective_src = src_srv ? src_srv : m_dummy_rgba_srv.Get();
    const bool has_real_src = (src_srv != nullptr && src_srv != m_dummy_rgba_srv.Get());

    const uint64_t cfg_hash = hash_mpm_state_config(p, grid_res, fixed_dt, substeps, has_real_src, w, h);
    bool need_init = p.reset || (sim->last_frame < 0) || (sim->config_hash != cfg_hash);
    if (need_init) {
        m_vram_used_bytes = (m_vram_used_bytes >= sim->snap_bytes) ? (m_vram_used_bytes - sim->snap_bytes) : 0;
        sim->snapshots.clear();
        sim->snap_bytes  = 0;
        sim->last_frame  = -1;
        sim->config_hash = 0;
    } else if (target_frame < sim->last_frame) {
        if (!restore_nearest_mpm_snapshot_locked(ctx, *sim, target_frame)) {
            need_init = true;
            m_vram_used_bytes = (m_vram_used_bytes >= sim->snap_bytes) ? (m_vram_used_bytes - sim->snap_bytes) : 0;
            sim->snapshots.clear();
            sim->snap_bytes  = 0;
            sim->last_frame  = -1;
            sim->config_hash = 0;
        }
    }

    uint32_t collect_gw = 0u;
    uint32_t collect_gh = 0u;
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
        sim->config_hash = cfg_hash;
        sim->last_frame  = 0;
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

bool VolGpuEngine::execute_command(ID3D11Texture2D* obj_tex, int frame, double obj_time, const VolCommand& cmd,
                                   FILTER_PROC_VIDEO* video, const Aul2ParticleStage* stage, bool* drawn) {
    if (drawn) *drawn=false;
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
        if (cmd.particles.field.grid_flags)
            ok = run_grid_locked(ctx.Get(), state_guard, video, obj_tex, desc, cmd.particles.field, draws);
        else
            ok = run_particles_locked(dev.Get(), ctx.Get(), state_guard, video, obj_tex, desc, frame, obj_time, cmd.particles, draws, stage, drawn);
    } else {
        ScopedTex src_copy;
        ID3D11ShaderResourceView* src_srv = m_dummy_rgba_srv.Get();
        const bool needs_src =
            (cmd.op == VolOp::VolClouds    && (cmd.clouds.composite_src || cmd.clouds.source_mode)) ||
            (cmd.op == VolOp::VolFireSmoke && (cmd.fire_smoke.composite_src || cmd.fire_smoke.source_mode)) ||
            (cmd.op == VolOp::VolFogRays) ||
            (cmd.op == VolOp::MlsMpm2D     && (cmd.mpm_2d.composite_src || cmd.mpm_2d.use_obstacle || cmd.mpm_2d.emitter_shape == 3 || cmd.mpm_2d.source_follow > 0.f));

        state_guard.unbind_hazards();
        // Read the host directly when possible. A single pass cannot bind
        // the same resource as both an SRV and a UAV.
        const aul2box::HostTextureViews io(dev.Get(),obj_tex,desc,desc.Format,needs_src
            ? aul2box::TexturePass::Filter : aul2box::TexturePass::WriteOnly);
        if (needs_src && io.input) {
            src_srv=io.input.Get();
        } else if (needs_src) {
            src_copy = acquire_tex_locked(desc.Width,desc.Height,desc.Format);
            if (!src_copy) {
                if (timer_started) m_gpu_timer.end(ctx.Get());
                return false;
            }
            ctx->CopySubresourceRegion(src_copy->tex.Get(),0,0,0,0,obj_tex,0,nullptr);
            src_srv=src_copy->srv.Get();
        }
        ScopedTex fallback_dst;
        ID3D11UnorderedAccessView* dst_uav=io.output.Get();
        if (!dst_uav) {
            fallback_dst=acquire_tex_locked(desc.Width,desc.Height,desc.Format);
            if (!fallback_dst) {
                if (timer_started) m_gpu_timer.end(ctx.Get());
                return false;
            }
            dst_uav=fallback_dst->uav.Get();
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
        m_meta_device_gen       = m_device_gen;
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
