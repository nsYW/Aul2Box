#pragma once

#include "common_colorio.hpp"

namespace scio {

enum class ColorOp : uint32_t {
    None = 0,
    AcesLogGrade,
    GpuScopes,
};

struct AcesGradeParams {
    int   idt_mode       = 0;
    int   odt_mode       = 2;
    float exposure_ev    = 0.0f;
    float temperature    = 0.0f;
    float tint           = 0.0f;
    float contrast       = 1.0f;
    float shadow_bal     = 0.0f;
    float midtone_bal    = 0.0f;
    float highlight_bal  = 0.0f;
    float saturation     = 1.0f;

    float lift_r         = 0.0f;
    float lift_g         = 0.0f;
    float lift_b         = 0.0f;
    float lift_master    = 0.0f;

    float gamma_r        = 1.0f;
    float gamma_g        = 1.0f;
    float gamma_b        = 1.0f;
    float gamma_master   = 1.0f;

    float gain_r         = 1.0f;
    float gain_g         = 1.0f;
    float gain_b         = 1.0f;
    float gain_master    = 1.0f;

    float offset_r       = 0.0f;
    float offset_g       = 0.0f;
    float offset_b       = 0.0f;
    float offset_master  = 0.0f;

    float hvh[6]         = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
    float hvs[6]         = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
    float sat_shadow     = 0.0f;
    float sat_highlight  = 0.0f;
    float mix            = 1.0f;

    bool         legacy_peak = false;
    float        peak_nits    = 100.0f; // SDR=100, HDR PQ/HLG=1000..4000
    std::wstring lut_path;              // Optional Adobe .cube 3D LUT file path
    float        lut_strength = 0.0f;   // 0..1
    int          lut_space    = 0;      // 0=Post-ODT Display LUT, 1=Pre-ODT ACEScct Working Space LUT
    uint32_t     look_only    = 0;      // 1=file, 2..4=procedural look without IDT/ODT
    int          working_space = -1;    // -1=auto (Control Center default), 0=ACEScg, 1=Linear sRGB, 2=Rec.709
};

struct ScopesParams {
    bool  use_oklab_vector = false;
    bool  is_linear_in     = false;
    float hdr_ceiling      = 1.25f;
    int   stride           = 1;
    int   display_mode     = -1;
};

struct ColorGpuCommand {
    ColorOp         op = ColorOp::None;
    AcesGradeParams aces;
    ScopesParams    scopes;
    bool measure_graded = false;
};

class ColorCommandQueue {
public:
    static constexpr uint32_t kCapacityBits    = 9u;
    static constexpr uint32_t kCapacity        = 1u << kCapacityBits;
    static constexpr uint32_t kSlotMask        = kCapacity - 1u;
    static constexpr uint32_t kGenMask         = 0x3FFFFFu;
    static constexpr uint64_t kSlotTtlEnqueues = 256ULL;

    int32_t enqueue(const ColorGpuCommand& cmd) {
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

        int32_t token    = static_cast<int32_t>((slot.generation << kCapacityBits) | chosen);
        slot.token       = token;
        slot.enqueue_seq = m_seq;
        slot.active      = true;
        slot.cmd         = cmd;
        return token;
    }

    bool consume(int32_t token, ColorGpuCommand& out) {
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

private:
    struct Slot {
        uint32_t        generation  = 0;
        int32_t         token       = 0;
        uint64_t        enqueue_seq = 0;
        bool            active      = false;
        ColorGpuCommand cmd{};
    };

    mutable std::mutex          m_mtx;
    std::array<Slot, kCapacity> m_slots{};
    uint32_t                    m_cursor = 0;
    uint64_t                    m_seq    = 0;
};

}
