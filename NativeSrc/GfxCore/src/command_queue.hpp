#pragma once

#include "common_gfxcore.hpp"

namespace gfxcore {

// Cumulative counters survive device resets and script reloads.
inline std::atomic<uint64_t> sprite_draws{}, sprite_fallbacks{};

enum class GpuOp : uint32_t {
    None = 0,
    JfaSdf,
    RadianceCascades,
    KawaseBloom,
    Kuwahara,
    FluidStep,
    AgxLut3dSpectral,
    CinematicPost,
    TileBatch,
    SpriteBatch,
    Spectrum,
    ScriptShader,
    Canvas,
    HostSpriteBatch,
    Blur,
    BlurFixed,
    Mosaic,
    ChannelShift,
    DirectionalBlur,
    Geometry,
    RadialBlur,
    LensBlur,
    ScriptDraw,
};

struct JfaSdfParams {
    float alpha_threshold = 0.5f;
    float max_dist        = 64.0f;
    int   output_mode     = 0;    // 0=HDR Glow+Outline, 1=Raw FP16 (sd,gx,gy,a), 2=Visual SDF Map
    float glow_strength   = 1.5f;
    float outline_width   = 2.0f;
    float glow_r          = 0.30f;
    float glow_g          = 0.80f;
    float glow_b          = 2.00f;
};

struct RadianceCascadesParams {
    int   num_cascades    = 5;
    float interval_base   = 2.5f;
    float gi_intensity    = 1.25f;
    float emission_boost  = 2.0f;
    float absorption      = 1.0f;
    float ambient_r       = 0.02f;
    float ambient_g       = 0.03f;
    float ambient_b       = 0.05f;
    float sky_strength    = 0.15f;
    float luma_threshold  = 0.20f;
    float direct_mix      = 1.0f;
    float alpha_glow      = 0.35f;
};

struct KawaseBloomParams {
    float threshold       = 0.80f;
    float soft_knee       = 0.50f;
    float intensity       = 0.85f;
    float radius          = 1.00f;
    int   mip_levels      = 5;
    float scatter         = 0.72f;
    float tint_r          = 1.00f;
    float tint_g          = 1.00f;
    float tint_b          = 1.00f;
    float alpha_boost     = 0.25f;
};

struct KuwaharaParams {
    int   radius          = 5;
    float sharpness       = 8.0f;
    float eccentricity    = 1.0f;
    float alpha_aniso     = 1.0f;
};

struct FluidStepParams {
    int64_t sim_id           = 1;
    float   dt               = 0.016f;
    float   viscosity        = 0.0005f;
    float   vorticity        = 18.0f;
    float   dissipation      = 0.992f;
    int     pressure_iters   = 20;
    float   splat_x          = 0.5f;
    float   splat_y          = 0.5f;
    float   splat_fx         = 0.0f;
    float   splat_fy         = -120.0f;
    float   splat_radius     = 0.05f;
    float   dye_r            = 2.0f;
    float   dye_g            = 0.8f;
    float   dye_b            = 0.2f;
    float   blend            = 1.0f;
    bool    reset            = false;
    bool    use_src_obstacle = true;
    bool    paired = false;
    bool    multigrid = false;
    struct Splat { float u, v, fx, fy, r, g, b; };
    std::shared_ptr<const std::vector<Splat>> replay;
};

struct AgxSpectralParams {
    int   lut_slot           = 0;
    float lut_strength       = 0.0f;
    float exposure_ev        = 0.0f;
    int   enable_agx         = 2;
    float dispersion         = 0.008f;
    float contrast           = 1.0f;
    float saturation         = 1.0f;
    float vignette           = 0.15f;
    float grain              = 0.02f;
    float halation           = 0.0f;
    float halation_tail      = 0.55f;
    float halation_threshold = 0.85f;
    float halation_radius    = 1.0f;
    float halation_tint_r    = 1.00f;
    float halation_tint_g    = 0.36f;
    float halation_tint_b    = 0.03f;
    int   film_stock         = 0;     // 0=Off, 1=Kodak 2383, 2=Fuji 3513, 3=Classic 35mm Neutral
    float gate_weave         = 0.0f;  // 0..1 subtle deterministic projector gate weave
};

struct CinematicPostParams {
    KawaseBloomParams bloom;
    AgxSpectralParams post;
};

struct ScriptShader {
    static constexpr int MaxSources = 16;
    int index = -1;
    UINT groups[3]{};
    UINT sampler{};
    // Internal full-surface compute kernels may skip initialization. The
    // public script/API defaults still preserve untouched destination pixels.
    bool writes_all{};
    UINT batch_rows{}; // group rows per dispatch; varying selects the group offset constant
    // Optional feedback loop. Only the first texture and one constant change.
    int64_t final_effect=0;
    int varying=-1;
    std::vector<float> steps;
    std::wstring dest;
    std::vector<std::wstring> sources;
    std::vector<float> constants;
};
int script_shader_count() noexcept;
int shader_index(const char* name, bool compute) noexcept;

struct GpuCommand {
    std::shared_ptr<const ScriptShader> shader;
    GpuOp op = GpuOp::None;
    int16_t border_x{}, border_y{}; // canvas left/top or filter radius
    int16_t border_right{}, border_bottom{}; // signed, as on the left/top
    bool extend_edges{};
    struct DrawArgs {
        int64_t owner{};
        float x{}, y{}, z{}, zoom{}, alpha{}, rx{}, ry{}, rz{};
    } draw;
    float shift_x{}, shift_y{}; // subpixel displacement, independent of the integer padding
    uint8_t shift_pair{}; // RG, RB, GB in A (0..2) and B (3..5)
    int16_t direction_radius{};
    int8_t direction_axis{}; // 1 horizontal, -1 vertical, 0 oblique
    int16_t radial_centipercent{};
    bool image=false; // draw() samples transparent pixels beyond the source rectangle
    unsigned sprite_billboard=0;
    unsigned sprite_blend=0; // Script2 blend, independent of the object's output mode
    unsigned sprite_sampler=0; // 0 default, 1 clip, 2 clamp, 3 loop, 4 mirror, 5 dot
    bool sprite_cull=false, force_blend=false, continuation=false, camera_order=false;
    // The combined group matrix omits the final projection pivot.
    unsigned outer_depth=0;
    float outer_x{}, outer_y{};
    bool triangles=false;
    JfaSdfParams           jfa;
    RadianceCascadesParams rc;
    KawaseBloomParams      bloom;
    KuwaharaParams         kuwahara;
    FluidStepParams        fluid;
    AgxSpectralParams      agx;
    CinematicPostParams    cinematic;
    float spectrum_pulse{};
    UINT spectrum_mode{};
    std::shared_ptr<const std::vector<VERTEX_TEXTURE>> quads;
    std::shared_ptr<const std::vector<VERTEX_COLOR>> colors;
    std::shared_ptr<const std::vector<GpuCommand>> chain;
};

// Bounded, thread-safe generational command queue.
// ZERO D3D11 calls: .mod2 Lua callbacks ONLY enqueue commands here and receive an opaque 31-bit integer token.
// Unconsumed commands expire automatically after kSlotTtlEnqueues so Lua exceptions never leak slots!
class CommandQueue {
public:
    static constexpr uint32_t kCapacityBits     = 9u;
    static constexpr uint32_t kCapacity         = 1u << kCapacityBits;
    static constexpr uint32_t kSlotMask         = kCapacity - 1u;
    static constexpr uint32_t kGenMask          = 0x3FFFFFu;
    static constexpr uint64_t kSlotTtlEnqueues  = 256ULL;

    int32_t enqueue(const GpuCommand& cmd) {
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
        slot.generation = (slot.generation + 1u) & kGenMask;
        if (slot.generation == 0u) slot.generation = 1u;

        int32_t token = static_cast<int32_t>((slot.generation << kCapacityBits) | chosen);
        slot.token       = token;
        slot.enqueue_seq = m_seq;
        slot.active      = true;
        slot.cmd         = cmd;
        return token;
    }

    // Validate the entire batch before transferring ownership. Stateful
    // simulations and draw commands stay in their own host transactions.
    static constexpr int kMaxPasses = 16;
    int32_t combine(const int32_t* tokens, int count) {
        if (!tokens || count<2 || count>kMaxPasses) return 0;
        auto chain=std::make_shared<std::vector<GpuCommand>>();
        chain->reserve(count);
        std::lock_guard<std::mutex> lk(m_mtx);
        for (int i=0;i<count;++i) {
            const int32_t id=tokens[i];
            if (id<=0) return 0;
            for (int j=0;j<i;++j) if (tokens[j]==id) return 0;
            auto& s=m_slots[uint32_t(id)&kSlotMask];
            if (!s.active || s.token!=id || s.cmd.chain) return 0;
            switch (s.cmd.op) {
                case GpuOp::JfaSdf: case GpuOp::RadianceCascades: case GpuOp::KawaseBloom:
                case GpuOp::Kuwahara: case GpuOp::AgxLut3dSpectral: case GpuOp::CinematicPost:
                    break;
                default: return 0;
            }
        }
        for (int i=0;i<count;++i) {
            auto& s=m_slots[uint32_t(tokens[i])&kSlotMask];
            chain->push_back(std::move(s.cmd));
            if (i) { s.active=false; s.token=0; }
        }
        auto& first=m_slots[uint32_t(tokens[0])&kSlotMask];
        first.cmd={};
        first.cmd.op=chain->front().op;
        first.cmd.chain=std::move(chain);
        return first.token;
    }

    bool consume(int32_t token, GpuCommand& out) {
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
        GpuCommand cmd{};
    };

    mutable std::mutex m_mtx;
    std::array<Slot, kCapacity> m_slots{};
    uint32_t m_cursor = 0;
    uint64_t m_seq    = 0;
};

}
