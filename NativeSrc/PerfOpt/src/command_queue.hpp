#pragma once

#include "common_opt.hpp"

namespace sopt {

enum class OptOp : uint32_t {
    None = 0,
    FastBlur,
    FastGlow,
    FastOutline,
    ResizeAnime4K,
    OklabKey,
    NoiseGrain,
    ReduceStats,
};

struct FastBlurParams {
    bool legacy_radius = false;
    float radius     = 8.0f;
    float aspect     = 0.0f;
    int   quality    = 0;
    bool  keep_alpha = false;
};

struct FastGlowParams {
    bool legacy_radius = false;
    float threshold   = 0.80f;
    float soft_knee   = 0.50f;
    float intensity   = 1.00f;
    float radius      = 24.0f;
    int   blend_mode  = 0;
    float tint_r      = 1.0f;
    float tint_g      = 1.0f;
    float tint_b      = 1.0f;
    float anamorphic  = 0.0f;
    float alpha_boost = 0.25f;
};

struct FastOutlineParams {
    float outline_width = 6.0f;
    float ol_r          = 1.0f;
    float ol_g          = 1.0f;
    float ol_b          = 1.0f;
    float ol_a          = 1.0f;
    float shadow_off_x  = 8.0f;
    float shadow_off_y  = 8.0f;
    float shadow_blur   = 10.0f;
    float sh_r          = 0.0f;
    float sh_g          = 0.0f;
    float sh_b          = 0.0f;
    float sh_a          = 0.65f;
    float alpha_thresh  = 0.50f;
};

struct ResizeAnime4KParams {
    float scale         = 1.0f;
    int   filter_mode   = 0;     // 0=Lanczos-3, 1=Catmull-Rom, 2=Bilinear/Anime4K-only, 3=FidelityFX CAS (HDR)
    float a4k_strength  = 0.75f;
    float line_thin     = 0.25f;
    float anti_ring     = 0.85f;
    bool  cas_hdr_mode  = true;
};

struct OklabKeyParams {
    float key_r      = 0.0f;
    float key_g      = 1.0f;
    float key_b      = 0.0f;
    float tolerance  = 0.22f;
    float softness   = 0.10f;
    float despill    = 0.85f;
    float feather    = 0.50f;
    float choke      = 0.0f;
    bool  view_matte = false;
};

struct NoiseGrainParams {
    int   mode     = 0;
    float strength = 0.08f;
    float scale    = 32.0f;
    int   octaves  = 4;
    float speed    = 1.0f;
    float chroma   = 0.25f;
    int   seed     = 0;
    // Mode 4. Leave the positional API for the original modes unchanged.
    int   kind        = 0;
    int   output      = 0;
    float roughness   = 0.5f;
    float evolution   = 0.0f;
    int   loop_frames = 0;
    float stretch     = 1.0f;
    float offset_x    = 0.0f;
    float offset_y    = 0.0f;
    float contrast    = 1.0f;
    float threshold   = 0.5f;
    float softness    = 0.0f;
    bool  invert      = false;
};

struct ReduceStatsParams {
    float alpha_threshold = 0.01f;
};

struct OptGpuCommand {
    OptOp op = OptOp::None;
    FastBlurParams      blur;
    FastGlowParams      glow;
    FastOutlineParams   outline;
    ResizeAnime4KParams a4k;
    OklabKeyParams      key;
    NoiseGrainParams    noise;
    ReduceStatsParams   stats;
};

struct GpuStatsResult {
    bool     valid             = false;
    int32_t  min_x             = -1;
    int32_t  min_y             = -1;
    int32_t  max_x             = -1;
    int32_t  max_y             = -1;
    double   mean_luma         = 0.0;
    double   max_luma          = 0.0;
    uint32_t alpha_pixels      = 0;
    uint32_t total_pixels      = 0;
    uint32_t non_finite_pixels = 0;
    std::array<uint32_t, 256> hist{};
};

// Bounded, thread-safe generational command queue (ZERO D3D11 calls!).
// Unconsumed commands auto-expire after kSlotTtlEnqueues so Lua errors never leak tokens.
class OptCommandQueue {
public:
    static constexpr uint32_t kCapacityBits    = 9u;
    static constexpr uint32_t kCapacity        = 1u << kCapacityBits;
    static constexpr uint32_t kSlotMask        = kCapacity - 1u;
    static constexpr uint32_t kGenMask         = 0x3FFFFFu;
    static constexpr uint64_t kSlotTtlEnqueues = 256ULL;

    int32_t enqueue(const OptGpuCommand& cmd) {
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

    bool consume(int32_t token, OptGpuCommand& out) {
        if (token <= 0) return false;
        std::lock_guard<std::mutex> lk(m_mtx);
        uint32_t idx = static_cast<uint32_t>(token) & kSlotMask;
        Slot& slot = m_slots[idx];
        if (!slot.active || slot.token != token) {
            return false;
        }
        out = slot.cmd;
        slot.active = false;
        slot.token  = 0;
        return true;
    }

    void clear() {
        std::lock_guard<std::mutex> lk(m_mtx);
        for (auto& s : m_slots) {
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
        uint32_t      generation  = 0;
        int32_t       token       = 0;
        uint64_t      enqueue_seq = 0;
        bool          active      = false;
        OptGpuCommand cmd{};
    };

    mutable std::mutex m_mtx;
    std::array<Slot, kCapacity> m_slots{};
    uint32_t m_cursor = 0;
    uint64_t m_seq    = 0;
};

}
