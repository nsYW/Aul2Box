#pragma once

#include "common_compkit.hpp"

namespace scomp {

enum class CompOp : uint32_t {
    None = 0,
    RsmbBlur,
    FlowRetimeMosh,
    SvgfDenoise,
    PlanarStabilizer,
    IbkKeyer,
    BezierRoto,
    OpticalFlares,
    ZDefocus,
    SmartVectorUv,
    LaplacianBlend,
    PlanarTrack,
};

struct RsmbParams {
    float shutter_angle = 180.0f;
    int   samples       = 12;
    float sensitivity   = 1.0f;
    float max_blur_px   = 64.0f;
    float center_weight = 1.0f;
    int   viz_mode      = 0;
};

struct RetimeMoshParams {
    int   mode          = 0;
    float blend_t       = 0.5f;
    float advect_scale  = 1.0f;
    float refresh_rate  = 0.04f;
    float block_size    = 1.0f;
    float motion_thresh = 0.25f;
    bool  reset_mosh    = false;
    int   motion_profile = 0; // 0..79, see flow_retime_mosh.hlsl
    int   frame_plus_one = 0; // outer script clock, zero uses FILTER_PROC_VIDEO
    float pan_x = 0, pan_y = 0, angle = 0, zoom = 0;
    float center_x = 0, center_y = 0;
    float mix = 1, ramp = 0, speed = 1, amplitude = 12, cycles = 2, phase = 0;
    int seed = 1, tile = 32, hold = 3, donor_layer = 0;
    int duration = 0;
    int   codec_tear      = 0;     // 0=smooth, 1=macroblock tear, 2=real P-frame + algorithm overlay
    float scatter_density = 0.55f; // 0.05..1.0 block coverage density
    float block_vary      = 0.50f; // 0.0..1.0 multi-scale quadtree block variation
    float dir_angle       = 0.0f;  // -180..180 deg scatter/drift angle
    float dir_bias        = 0.0f;  // -1..1 (-1=radial burst, 0=isotropic, +1=directional)
    float motion_mix      = 0.0f;  // 0..1 motion-gated scatter weight
    // Set only in the synchronous filter callback, never by the queued script.
    ID3D11Texture2D* donor = nullptr;
};

struct SvgfParams {
    float temporal_strength = 0.85f;
    float clamp_sigma       = 1.75f;
    float spatial_strength  = 0.75f;
    float sigma_luma        = 3.5f;
    float sigma_chroma      = 0.18f;
    float deflicker         = 0.35f;
    int   atrous_passes     = 3;
    float max_history       = 16.0f;
};

struct StabilizerParams {
    bool automatic = false;
    float strength      = 0.85f;
    float grid_strength = 0.0f; // Optional synchronous 8x8 local correction
    float min_cutoff    = 0.45f; // One-Euro min cutoff Hz (lower = smoother)
    float beta          = 0.05f; // One-Euro speed response (higher = less lag on fast pans)
    bool  stab_rotation = true;
    bool  stab_scale    = false;
    bool  stab_shear    = true;  // 6-DOF affine shear/skew stabilization
    bool  auto_zoom     = true;
    float max_zoom      = 1.25f;
    int   border_mode   = 0;
    bool  reset_track   = false;
};

struct IbkKeyerParams {
    int   screen_type    = 0;
    float screen_r       = 0.05f;
    float screen_g       = 0.90f;
    float screen_b       = 0.05f;
    float screen_balance = 0.50f;
    float screen_gain    = 1.25f;
    float clip_black     = 0.10f;
    float clip_white     = 0.88f;
    float edge_softness  = 1.00f;
    float despill        = 0.90f; // 0..1 luminance-preserving Oklab despill
    float choke          = 0.00f;
    float light_wrap     = 0.25f;
    float wrap_radius    = 6.0f;
    float wrap_r         = 0.90f;
    float wrap_g         = 0.95f;
    float wrap_b         = 1.00f;
    float clean_plate    = 0.85f; // 0..1 auto-iterative IBK clean-plate screen generation
    float edge_extend    = 0.55f; // 0..1 foreground interior color bleed into semi-transparent fringe
    bool  capture_bg     = false; // true = capture current input as persistent real BG light-wrap plate
    int   view_mode      = 0;     // 0=Final, 1=Alpha, 2=Status, 3=Despilled, 4=Clean Plate
};

struct BezierNode {
    float x            = 0.0f;
    float y            = 0.0f;
    float in_dx        = 0.0f;
    float in_dy        = 0.0f;
    float out_dx       = 0.0f;
    float out_dy       = 0.0f;
    float edge_feather = 1.0f; // Per-vertex edge feather multiplier (interpolated smoothly along spline!)
};

struct RotoShape {
    int        enabled       = 0;
    int        node_count    = 4;
    int        bool_op       = 0; // 0=Add (Union), 1=Subtract, 2=Intersect
    int        invert        = 0;
    float      feather_inner = 4.0f;
    float      feather_outer = 6.0f;
    float      expansion     = 0.0f;
    float      opacity       = 1.0f;
    BezierNode nodes[8]{};
};

struct BezierRotoData {
    static constexpr int kMaxShapes = 8;
    int       version      = 2;
    int       initialized  = 0;
    int       last_w       = 1280;
    int       last_h       = 720;
    int       active_shape = 0;
    int       shape_count  = 1;
    RotoShape shapes[kMaxShapes]{};
};

inline void init_default_roto_shape(
    RotoShape& sh, int count, float cx = 0.0f, float cy = 0.0f, float rad = 0.30f, int bool_op = 0) noexcept {
    count = clamp_i(count, 4, 8);
    sh.enabled       = 1;
    sh.node_count    = count;
    sh.bool_op       = clamp_i(bool_op, 0, 2);
    sh.invert        = 0;
    sh.feather_inner = 4.0f;
    sh.feather_outer = 6.0f;
    sh.expansion     = 0.0f;
    sh.opacity       = 1.0f;

    constexpr float kTwoPi = 6.28318530717958647692f;
    const float kappa = (4.0f / 3.0f) * std::tan(3.14159265358979323846f / (2.0f * static_cast<float>(count))) * rad;

    for (int i = 0; i < count; ++i) {
        const float ang = -0.78539816f + (kTwoPi * static_cast<float>(i)) / static_cast<float>(count);
        const float ca  = std::cos(ang);
        const float sa  = std::sin(ang);
        const float tx  = -sa;
        const float ty  =  ca;
        sh.nodes[i].x            = cx + ca * rad;
        sh.nodes[i].y            = cy + sa * rad;
        sh.nodes[i].out_dx       =  tx * kappa;
        sh.nodes[i].out_dy       =  ty * kappa;
        sh.nodes[i].in_dx        = -tx * kappa;
        sh.nodes[i].in_dy        = -ty * kappa;
        sh.nodes[i].edge_feather = 1.0f;
    }
}

inline void init_default_bezier_polygon(BezierRotoData& d, int count) noexcept {
    d.version      = 2;
    d.initialized  = 1;
    d.active_shape = 0;
    d.shape_count  = 1;
    for (int s = 0; s < BezierRotoData::kMaxShapes; ++s) {
        d.shapes[s] = RotoShape{};
    }
    init_default_roto_shape(d.shapes[0], count, 0.0f, 0.0f, 0.30f, 0);
}

struct BezierRotoParams {
    int            seg_count         = 4;
    float          feather_inner     = 4.0f;
    float          feather_outer     = 6.0f;
    float          expansion         = 0.0f;
    bool           invert            = false;
    int            view_mode         = 0;
    bool           link_planar_track = false;
    bool           use_per_shape_fe  = false; // true when multi-shape scripts set independent feathers per shape
    BezierRotoData shape{};
};

struct PlanarTrackData {
    int   version     = 1;
    int   initialized = 0;
    int   last_w      = 1280;
    int   last_h      = 720;
    float corners[4][2]{
        { -0.25f, -0.25f }, // TL
        {  0.25f, -0.25f }, // TR
        {  0.25f,  0.25f }, // BR
        { -0.25f,  0.25f }  // BL
    };
};

inline void init_default_planar_quad(PlanarTrackData& d) noexcept {
    d.version     = 1;
    d.initialized = 1;
    d.corners[0][0] = -0.25f; d.corners[0][1] = -0.25f;
    d.corners[1][0] =  0.25f; d.corners[1][1] = -0.25f;
    d.corners[2][0] =  0.25f; d.corners[2][1] =  0.25f;
    d.corners[3][0] = -0.25f; d.corners[3][1] =  0.25f;
}

struct PlanarTrackParams {
    int             output_mode = 2; // 0=CornerPinWarp, 1=StabilizePlane, 2=QuadOverlay
    int             border_mode = 0; // 0=Clamp, 1=Mirror, 2=Transparent
    bool            reset_track = false;
    PlanarTrackData quad{};
};

struct OpticalFlaresParams {
    float light_x     = 0.25f;
    float light_y     = -0.20f;
    float intensity   = 1.25f;
    float scale       = 1.0f;
    float chroma_disp = 0.45f;
    float anamorphic  = 0.85f;
    float starburst   = 0.90f;
    int   blades      = 6;
    float ghost_str   = 1.00f;
    float hoop_str    = 0.65f;
    float dirt_str    = 0.55f;
    float tint_r      = 1.00f;
    float tint_g      = 0.90f;
    float tint_b      = 0.78f;
    float blade_rot   = 0.0f;
    bool  flare_only  = false;
};

struct ZDefocusParams {
    int   depth_source     = 0;
    bool  invert_depth     = false;
    float focal_depth      = 0.25f;
    float aperture         = 2.0f;
    float max_coc          = 18.0f;
    int   blades           = 6;
    float blade_rot        = 0.0f;
    float highlight_boost  = 0.85f;
    float depth_scale      = 5.0f;
    int   viz_mode         = 0;
    float catseye_strength = 0.0f;
    float barrel_ratio     = 1.05f;
};

struct SmartVectorParams {
    int   output_mode     = 0;     // 0=WarpedRefComposite, 1=STMapUV, 2=ConfidenceMask
    float occ_sigma       = 1.5f;
    float blend           = 1.0f;
    float bilateral_sigma = 0.12f;
    float uv_decay        = 0.995f;
    bool  use_lighting    = true;
    bool  reset_ref       = false;
};

struct LaplacianBlendParams {
    int   mask_mode   = 1;     // 0=SrcAlpha, 1=Radial, 2=SplitWipe, 3=SmartFXMatte
    int   levels      = 5;
    float param0      = 0.50f;
    float param1      = 0.50f;
    float param2      = 0.30f;
    float param3      = 0.08f;
    float bg_r        = 0.12f;
    float bg_g        = 0.18f;
    float bg_b        = 0.28f;
    bool  invert_mask = false;
    bool  capture_b   = false;
};

struct CompGpuCommand {
    CompOp               op = CompOp::None;
    uint64_t             instance_override = 0;
    RsmbParams           rsmb;
    RetimeMoshParams     retime;
    SvgfParams           svgf;
    StabilizerParams     stab;
    IbkKeyerParams       ibk;
    BezierRotoParams     roto;
    OpticalFlaresParams  flare;
    ZDefocusParams       zdefocus;
    SmartVectorParams    smartvec;
    LaplacianBlendParams laplacian;
    PlanarTrackParams    planar;
};

// Bounded, thread-safe generational command queue (ZERO D3D11 calls!).
// Unconsumed commands auto-expire after kSlotTtlEnqueues so Lua errors never leak tokens.
class CompCommandQueue {
public:
    static constexpr uint32_t kCapacityBits    = 9u;
    static constexpr uint32_t kCapacity        = 1u << kCapacityBits;
    static constexpr uint32_t kSlotMask        = kCapacity - 1u;
    static constexpr uint32_t kGenMask         = 0x3FFFFFu;
    static constexpr uint64_t kSlotTtlEnqueues = 256ULL;

    int32_t enqueue(const CompGpuCommand& cmd) {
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

    bool consume(int32_t token, CompGpuCommand& out) {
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
        uint32_t       generation  = 0;
        int32_t        token       = 0;
        uint64_t       enqueue_seq = 0;
        bool           active      = false;
        CompGpuCommand cmd{};
    };

    mutable std::mutex m_mtx;
    std::array<Slot, kCapacity> m_slots{};
    uint32_t m_cursor = 0;
    uint64_t m_seq    = 0;
};

} // namespace scomp
