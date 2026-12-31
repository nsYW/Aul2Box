#pragma once

#include "common_volfx.hpp"
#include "../../PublicSDK/aul2_dispatch.hpp"

namespace volfx {

enum class VolOp : uint32_t {
    None = 0,
    Particles,
    VolClouds,
    VolFireSmoke,
    VolFogRays,
    MlsMpm2D,
};

// Paired with Field in pt_field.hlsl. Coordinates and velocities are in object pixels.
struct alignas(16) ParticleField {
    uint32_t count{}, seed{}, source{}, sprite{};
    float width{}, height{}, time{}, lifetime{};
    float rate{}, stagger{}, batch{}, radius{};
    float speed{}, accel{}, direction{}, spread{};
    float jitter_speed{}, jitter_life{}, jitter_size{}, jitter_alpha{};
    float jitter_rot{}, jitter_gravity{}, jitter_wind{}, opacity{};
    float wind{}, gravity{}, drag{}, vortex{};
    float turbulence{}, frequency{}, attraction{}, depth{};
    float origin_x{}, origin_y{}, target_x{}, target_y{};
    float size{}, end_size{}, fade_in{}, fade_out{};
    float rgb_a[3]{}, gain{};
    float rgb_b[3]{}, release{};
    float threshold{}, luma_z{}, edge_width{}, edge_opacity{};
    float reach{}, face_opacity{}, specular{}, rotation{};
    uint32_t grid_x{}, grid_y{}, sorted{}, draw_pass{};
    uint32_t points{}, graph{}, sampling{}, sample_columns{};
    float scale_x{}, scale_y{}, luma_size{};
    uint32_t binary_alpha{};
    uint32_t depth_mode{}, depth_source{}, reflection{}, collision_steps{};
    float plane_depth{}, units_per_pixel{}, depth_bias{}, softness{};
    float reflectivity{}, roughness{}, yaw{}, max_mip{};
    float basis[3][4]{};
    float focal_px{}, light_gain{}, radius_px{}, restitution{};
    float friction{}, step_sec{}, focus_z{}, lens_blur{};
    uint32_t hash_mask{}, iteration{}, env_source{}, collision_tick{};
    uint32_t life_curve{}, material_mode{};
    float sample_tint{}, metallic{};
    float rgb_mid[3]{}, middle_size{};
    float reflection_focal_px{}, history_dt{}, history_drag{};
    uint32_t history_action{};
    uint32_t grid_flags{};
    float grid_progress{}, grid_line_y{}, grid_diagonal{};
    uint32_t child_motion{}, extra_motion{};
    float child_amplitude{}, child_frequency{};
    float src_width{}, src_height{};
    uint32_t use_life_lut{}, _pad_src{};
};
static_assert(sizeof(ParticleField) == 512);

struct FieldLifeLut {
    // 65 samples for u = 0/64 .. 64/64
    // rgb_size[i]    = { linear_r, linear_g, linear_b, size_mul }
    // alpha_speed[i] = { alpha_mul, speed_mul, cum_speed_integral, has_color_lut }
    float rgb_size[65][4]{};
    float alpha_speed[65][4]{};
};
static_assert(sizeof(FieldLifeLut) == 65 * 8 * sizeof(float));

struct FieldHistory {
    struct Sample {
        ParticleField parameters;
        double playback = -1.0;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> source;
    };
    std::vector<Sample> samples; // Newest first, excluding the current tick.
    std::vector<float ParticleField::*> animated;
    std::wstring file;
    int track = 0;
    bool loop = false, raw = false;

    void apply(ParticleField& dst, size_t age) const {
        if (age && age <= samples.size())
            for (auto member : animated) dst.*member = samples[age-1].parameters.*member;
    }
};

struct ParticleParams {
    std::shared_ptr<FieldHistory> history;
    std::shared_ptr<FieldLifeLut> life_lut;
    ParticleField field{};
    int64_t  sim_id           = 1;
    int      width            = 0;
    int      height           = 0;
    uint32_t particle_count   = 65536u;
    int      emitter_shape    = 2;
    int      attractor_type   = 1;
    int      shape_mode       = 0;
    int      blend_mode       = 0;
    uint32_t seed             = 1337u;

    float    emit_radius      = 1.6f;
    float    init_speed       = 0.65f;
    float    life_sec         = 6.0f;
    float    stagger_age      = 0.65f;

    float    curl_strength    = 1.8f;
    float    curl_freq        = 0.75f;
    float    attractor_force  = 1.2f;
    float    gravity          = 0.0f;
    float    vortex_strength  = 0.4f;
    float    drag             = 0.35f;

    bool     floor_enabled       = false;
    float    floor_y             = -2.0f;
    float    restitution         = 0.65f;
    bool     use_obstacle        = false;
    bool     use_depth_collision = true;
    float    depth_thickness     = 0.55f;

    float    particle_size    = 0.045f;
    float    streak_stretch   = 0.8f;
    float    hdr_intensity    = 2.4f;
    float    base_alpha       = 0.88f;
    float    col_a[3]         = { 0.12f, 0.72f, 1.00f };
    float    col_b[3]         = { 1.00f, 0.18f, 0.55f };

    float    cam_yaw_deg      = 0.0f;
    float    cam_pitch_deg    = 12.0f;
    float    cam_orbit_speed  = 18.0f;
    float    cam_dist         = 6.2f;
    float    cam_fov_deg      = 45.0f;

    float    dt               = 1.0f / 60.0f;
    bool     clear_bg         = true;
    bool     reset            = false;
};

struct VolCloudsParams {
    int source_mode = 0;
    bool use_ext_depth = false;
    int   width            = 0;
    int   height           = 0;
    float coverage         = 0.55f;
    float density          = 1.35f;
    float cloud_bottom     = 450.0f;
    float cloud_top        = 1350.0f;
    float sun_azimuth_deg  = 35.0f;
    float sun_elev_deg     = 26.0f;
    float sun_intensity    = 3.4f;
    float sun_rgb[3]       = { 1.0f, 0.90f, 0.74f };
    float silver_lining    = 0.75f;
    float sky_rgb[3]       = { 0.12f, 0.34f, 0.78f };
    float wind_speed       = 1.0f;
    int   march_steps      = 48;
    int   tonemap_mode     = 0;
    float exposure_ev      = 0.0f;
    bool  composite_src    = false;
    float sim_time         = 0.0f;
};

struct VolFireSmokeParams {
    int source_mode = 0;
    bool use_ext_depth = false;
    int   width            = 0;
    int   height           = 0;
    int   sub_mode         = 0;
    float temp_kelvin      = 3600.0f;
    float curl_turb        = 1.25f;
    float density          = 1.65f;
    float emission_boost   = 3.2f;
    float rise_speed       = 1.35f;
    float plume_scale      = 1.0f;
    float smoke_extinct    = 1.35f;
    int   march_steps      = 40;
    int   tonemap_mode     = 0;
    bool  composite_src    = true;
    float sim_time         = 0.0f;
};

struct VolFogRaysParams {
    int source_mode = 0;
    int   width            = 0;
    int   height           = 0;
    float fog_density      = 0.35f;
    float height_falloff   = 0.65f;
    float godray_intensity = 1.6f;
    float cone_angle_deg   = 38.0f;
    float light_x          = 0.0f;
    float light_y          = 0.65f;
    float light_z          = 4.5f;
    float light_rgb[3]     = { 1.0f, 0.88f, 0.65f };
    float turbulence       = 0.45f;
    float anisotropy_g     = 0.72f;
    int   march_steps      = 32;
    int   tonemap_mode     = 0;
    bool  composite_src    = true;
    bool  use_ext_depth    = true;
    float sim_time         = 0.0f;
};

struct Mpm2DParams {
    float source_follow = 0.f;
    int64_t  sim_id          = 1;
    int      width           = 0;
    int      height          = 0;
    uint32_t particle_count  = 32768u;
    int      material_id     = 0;      // 0=Liquid, 1=Jelly, 2=Snow, 3=Sand
    int      emitter_shape   = 0;      // 0=BlockDrop, 1=TwinCollide, 2=Fountain, 3=LayerAlpha
    uint32_t seed            = 1337u;
    float    gravity_x       = 0.0f;
    float    gravity_y       = 2.2f;
    float    stiffness       = 1.0f;
    float    viscosity       = 0.15f;
    float    friction_deg    = 35.0f;
    float    vortex_strength = 0.0f;
    float    wall_friction   = 0.25f;
    float    particle_radius = 1.0f;
    float    hdr_intensity   = 1.6f;
    float    col_a[3]        = { 0.08f, 0.55f, 1.00f };
    float    col_b[3]        = { 0.85f, 0.96f, 1.00f };
    int      tonemap_mode    = 0;
    bool     composite_src   = false;
    bool     use_obstacle    = false;
    int      substeps        = 0;
    uint32_t grid_res        = 256u;
    float    dt              = 1.0f / 60.0f;
    bool     reset           = false;
};

struct VolCommand {
    VolOp              op = VolOp::None;
    ParticleParams     particles;
    VolCloudsParams    clouds;
    VolFireSmokeParams fire_smoke;
    VolFogRaysParams   fog_rays;
    Mpm2DParams        mpm_2d;
};

class CommandQueue {
public:
    static constexpr uint32_t kCapacityBits    = 9u;
    static constexpr uint32_t kCapacity        = 1u << kCapacityBits;
    static constexpr uint32_t kSlotMask        = kCapacity - 1u;
    static constexpr uint32_t kGenMask         = 0x3FFFFFu;
    static constexpr uint64_t kSlotTtlEnqueues = 256ULL;

    int32_t enqueue(const VolCommand& cmd) {
        std::lock_guard<std::mutex> lk(m_mtx);
        ++m_seq;

        uint32_t chosen = m_cursor & kSlotMask;
        bool found = false;
        for (uint32_t probe = 0; probe < kCapacity; ++probe) {
            uint32_t idx = (m_cursor + probe) & kSlotMask;
            Slot& s = m_slots[idx];
            if (!s.active || (m_seq - s.enqueue_seq) > kSlotTtlEnqueues) {
                chosen = idx;
                found = true;
                break;
            }
        }
        if (!found) {
            uint64_t oldest_seq = (std::numeric_limits<uint64_t>::max)();
            for (uint32_t i = 0; i < kCapacity; ++i) {
                if (m_slots[i].enqueue_seq < oldest_seq) {
                    oldest_seq = m_slots[i].enqueue_seq;
                    chosen = i;
                }
            }
        }

        m_cursor = (chosen + 1u) & kSlotMask;

        Slot& slot = m_slots[chosen];
        if (slot.active && slot.token > 0) {
            // Queue overflow / TTL eviction: explicitly mark the evicted token
            // unavailable in the receipt table so callers never mistake eviction
            // for success, and bump generation so the expired token can never
            // consume the newly enqueued command occupying this slot.
            const uint32_t evicted_id = static_cast<uint32_t>(slot.token);
            aul2_dispatch::receipts[evicted_id % 1024].store(
                (static_cast<uint64_t>(evicted_id) << 32) | aul2_dispatch::unavailable,
                std::memory_order_release);
            aul2_dispatch::failures.fetch_add(1, std::memory_order_relaxed);
        }
        slot.generation = (slot.generation + 1u) & kGenMask;
        if (slot.generation == 0u) slot.generation = 1u;

        int32_t token = static_cast<int32_t>((slot.generation << kCapacityBits) | chosen);
        slot.token       = token;
        slot.enqueue_seq = m_seq;
        slot.active      = true;
        slot.cmd         = cmd;
        return token;
    }

    bool consume(int32_t token, VolCommand& out) {
        if (token <= 0) return false;
        std::lock_guard<std::mutex> lk(m_mtx);
        uint32_t idx = static_cast<uint32_t>(token) & kSlotMask;
        Slot& slot = m_slots[idx];
        if (!slot.active || slot.token != token) {
            return false;
        }
        out = std::move(slot.cmd);
        slot.active = false;
        slot.token  = 0;
        return true;
    }

    void clear() {
        std::lock_guard<std::mutex> lk(m_mtx);
        for (auto& s : m_slots) {
            s.cmd = {};
            s.active = false;
            s.token  = 0;
        }
    }

    int pending_count() const {
        std::lock_guard<std::mutex> lk(m_mtx);
        int cnt = 0;
        for (const auto& s : m_slots) {
            if (s.active && (m_seq - s.enqueue_seq) <= kSlotTtlEnqueues) {
                ++cnt;
            }
        }
        return cnt;
    }

private:
    struct Slot {
        uint32_t   generation  = 0;
        int32_t    token       = 0;
        uint64_t   enqueue_seq = 0;
        bool       active      = false;
        VolCommand cmd{};
    };

    mutable std::mutex          m_mtx;
    std::array<Slot, kCapacity> m_slots{};
    uint32_t                    m_cursor = 0;
    uint64_t                    m_seq    = 0;
};

}
