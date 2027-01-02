#include "common_compkit.hpp"
#include "../../PublicSDK/rgb_item.hpp"
#include "../../PublicSDK/aul2box_bus.hpp"
#include "../../PublicSDK/aul2_dispatch.hpp"
#include "../../PublicSDK/automatic_output.hpp"
#include "command_queue.hpp"
#include "gpu_comp_engine.hpp"

// Native AviUtl2 .auf2 Filters hosted inside CompKit.aux2:
//  Part A (Temporal Multi-Frame GPU Optical Flow Suite):
//   1. CompKit RSMB Motion Blur             (McGuire 2012 TileMax + Multi-Scale NeighborMax)
//   2. CompKit Flow Retime & Datamosh       (True Bidirectional Optical-Flow Synthesis + Datamosh)
//   3. CompKit Temporal Denoise & Deflicker (SVGF + Zero-Stall Async Deflicker)
//   4. CompKit Planar Stabilizer            (Zero-Stall Async 6-DOF Affine/Homography + One-Euro)
//  Part B (Pro Compositing Suite):
//   5. CompKit IBK Pro Chroma Keyer         (Auto Clean-Plate + Edge-Extend + True Separable Gaussian BG Light-Wrap)
//   6. CompKit Bezier Roto Mask             (8 Multi-Spline Boolean Ops + Per-Edge Feather + Planar Track Link)
//   7. CompKit 4-Point Planar Tracker       (GPU Pyramid LK + 8-DOF Homography IRLS + ANCHOR_HANDLE 4-Corner Pin)
//   8. CompKit Optical Flares               (Physically-Based HDR Optical Flares + ANCHOR_HANDLE)
//   9. CompKit Z-Defocus                    (Multi-Layer Depth-Peel Bokeh + Tile CoC Dilation + Cat's-Eye Vignetting)
//  Part C (Zero-Copy Script Bridge):
//  10. CompKit::Dispatch                    (FLAG_HIDEMENU gated >= 2011000)

namespace scomp {

namespace {

std::atomic<uint64_t> g_next_inst_uid{ 1ULL };

struct CompInstanceData {
    uint64_t uid       = 0ULL;
    int64_t  effect_id = 0LL;
};

void* proc_create_instance(int64_t effect_id) {
    try {
        auto* inst = new CompInstanceData();
        inst->uid       = g_next_inst_uid.fetch_add(1ULL, std::memory_order_relaxed);
        inst->effect_id = effect_id;
        return inst;
    } catch (...) {
        return nullptr;
    }
}

void proc_destroy_instance(int64_t , void* userdata) {
    try {
        auto* inst = static_cast<CompInstanceData*>(userdata);
        if (!inst) return;
        const uint64_t key = inst->uid;
        delete inst;
        if (g_gpu_engine && key != 0ULL) {
            g_gpu_engine->release_instance(key);
        }
    } catch (...) {
    }
}

uint64_t derive_instance_key(FILTER_PROC_VIDEO* video, uint64_t op_tag) noexcept {
    if (video && g_host_version.load(std::memory_order_relaxed) >= kVerUserDataSafe && video->userdata) {
        auto* inst = static_cast<CompInstanceData*>(video->userdata);
        if (inst->uid != 0ULL) {
            return CompGpuEngine::kCreated | (op_tag << 48) | (inst->uid & CompGpuEngine::kUidMask);
        }
    }
    uint64_t sid = (video && video->scene)  ? static_cast<uint64_t>(static_cast<uint32_t>(video->scene->id)) : 0ULL;
    uint64_t oid = (video && video->object) ? static_cast<uint64_t>(video->object->id) : 0ULL;
    uint64_t eid = (video && video->object) ? static_cast<uint64_t>(video->object->effect_id) : 0ULL;
    uint64_t h   = (op_tag << 48) ^ (sid * 0xA0761D6478BD642FULL) ^ (oid * 0x9E3779B97F4A7C15ULL) ^ (eid * 0xBF58476D1CE4E5B9ULL);
    h &= ~(CompGpuEngine::kCreated | CompGpuEngine::kReference);
    return (h == 0ULL) ? (op_tag | 1ULL) : h;
}

double derive_fps(FILTER_PROC_VIDEO* video) noexcept {
    if (video && video->scene && video->scene->rate > 0 && video->scene->scale > 0) {
        return static_cast<double>(video->scene->rate) / static_cast<double>(video->scene->scale);
    }
    return 60.0;
}

// 1. CompKit RSMB Motion Blur (McGuire 2012 TileMax + NeighborMax)
FILTER_ITEM_SELECT::ITEM g_rsmb_viz_opts[] = {
    { L"Final Motion Blur",       0 },
    { L"Motion Vectors (HSV)",    1 },
    { L"Occlusion Confidence",    2 },
    { nullptr,                    0 }
};

FILTER_ITEM_TRACK  g_rsmb_shutter = { L"Shutter Angle",  180.0, 0.0,  720.0, 1.0  };
FILTER_ITEM_TRACK  g_rsmb_samples = { L"Samples",        12.0,  2.0,  24.0,  1.0  };
FILTER_ITEM_TRACK  g_rsmb_sens    = { L"Sensitivity",    1.00,  0.0,  4.0,   0.01 };
FILTER_ITEM_TRACK  g_rsmb_maxpx   = { L"Max Blur (px)",  64.0,  1.0,  192.0, 1.0  };
FILTER_ITEM_TRACK  g_rsmb_center  = { L"Center Weight",  1.00,  0.1,  4.0,   0.05 };
FILTER_ITEM_SELECT g_rsmb_viz     = { L"Output View",    0,     g_rsmb_viz_opts   };

void* g_rsmb_items[] = {
    &g_rsmb_shutter, &g_rsmb_samples, &g_rsmb_sens,
    &g_rsmb_maxpx, &g_rsmb_center, &g_rsmb_viz, nullptr
};

bool proc_video_rsmb(FILTER_PROC_VIDEO* video) {
    SCOMP_FILTER_TRY
    if (!g_compkit_enabled.load(std::memory_order_relaxed)) return true;
    if (!video || !video->get_image_texture2d || !g_gpu_engine) return true;
    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return true;

    CompGpuCommand cmd{};
    cmd.op                 = CompOp::RsmbBlur;
    cmd.rsmb.shutter_angle = safe_finite_f(g_rsmb_shutter.value, 180.0f);
    cmd.rsmb.samples       = static_cast<int>(std::llround(safe_finite(g_rsmb_samples.value, 12.0)));
    cmd.rsmb.sensitivity   = safe_finite_f(g_rsmb_sens.value, 1.0f);
    cmd.rsmb.max_blur_px   = safe_finite_f(g_rsmb_maxpx.value, 64.0f);
    cmd.rsmb.center_weight = safe_finite_f(g_rsmb_center.value, 1.0f);
    cmd.rsmb.viz_mode      = clamp_i(g_rsmb_viz.value, 0, 2);

    const int frame = video->object ? video->object->frame : 0;
    aul2box_bus::RenderScope render_scope(video, g_host_version.load(std::memory_order_relaxed));
    g_gpu_engine->execute_command(tex, derive_instance_key(video, 1ULL), frame, derive_fps(video), cmd);
    return true;
    SCOMP_FILTER_CATCH(true)
}

// 2. CompKit Flow Retime & Datamosh (True Bidirectional Optical-Flow Synthesis)
FILTER_ITEM_SELECT::ITEM g_retime_mode_opts[] = {
    { L"Optical Flow Retime (Bidir)", 0 },
    { L"Datamosh Velocity Advect",    1 },
    { L"Datamosh Block Tear",         2 },
    { nullptr,                        0 }
};

FILTER_ITEM_SELECT g_rt_mode    = { L"Mode",              0,    g_retime_mode_opts };
FILTER_ITEM_TRACK  g_rt_blend   = { L"Blend T",           0.50, 0.0,  1.0,  0.005  };
FILTER_ITEM_TRACK  g_rt_advect  = { L"Advect Scale",      1.20, 0.0,  6.0,  0.02   };
FILTER_ITEM_TRACK  g_rt_refresh = { L"Mosh Refresh",      0.04, 0.0,  1.0,  0.005  };
FILTER_ITEM_TRACK  g_rt_block   = { L"Macroblock Size",   1.0,  1.0,  32.0, 1.0    };
FILTER_ITEM_TRACK  g_rt_thresh  = { L"Motion Threshold",  0.25, 0.0,  8.0,  0.05   };
FILTER_ITEM_CHECK  g_rt_reset   = { L"Reset Datamosh",    false                    };

FILTER_ITEM_SELECT::ITEM rt_group_opts[] = {
    { L"Flow and transforms", 0 },
    { L"Vector offset and lens", 1 },
    { L"Random blocks", 2 },
    { L"Spatial weighting", 3 },
    { L"Average and accumulate", 4 },
    { L"Mirror vectors", 5 },
    { L"Directional sweep", 6 },
    { L"Sine waves", 7 },
    { L"Taper and quadrature", 8 },
    { L"Swap motion", 9 },
    { nullptr, 0 }
};
FILTER_ITEM_SELECT g_rt_group = { L"Mosh family", 0, rt_group_opts };
FILTER_ITEM_SELECT::ITEM rt_path_opts[] = {
    { L"Follow flow", 0 },
    { L"Translate history", 1 },
    { L"Rotate history", 2 },
    { L"Scale history", 3 },
    { L"Pan + spin + zoom", 4 },
    { L"Reverse flow", 5 },
    { L"Hold history", 6 },
    { nullptr, 0 }
};
FILTER_ITEM_SELECT g_rt_profile = { L"Motion field", 0, rt_path_opts };
FILTER_ITEM_SELECT::ITEM rt_offset_opts[] = {
    { L"Add XY to flow", 0 },
    { L"Vertical motion", 1 },
    { L"Horizontal motion", 2 },
    { L"Pulsing zoom", 3 },
    { L"Shear history", 4 },
    { nullptr, 0 }
};
FILTER_ITEM_SELECT g_rt_offset = { L"Offset type", 0, rt_offset_opts };
FILTER_ITEM_SELECT::ITEM rt_scatter_opts[] = {
    { L"Scattered tiles", 0 },
    { L"Horizontal runs", 1 },
    { L"Column drops", 2 },
    { L"Burst clusters", 3 },
    { nullptr, 0 }
};
FILTER_ITEM_SELECT g_rt_scatter = { L"Block pattern", 0, rt_scatter_opts };
FILTER_ITEM_SELECT::ITEM rt_space_opts[] = {
    { L"X gradient", 0 },
    { L"X gradient only", 1 },
    { L"Y gradient", 2 },
    { L"Y gradient only", 3 },
    { L"Inverse X gradient", 4 },
    { L"Inverse X only", 5 },
    { L"Inverse Y gradient", 6 },
    { L"Inverse Y only", 7 },
    { L"XY gradients", 8 },
    { L"Inverse XY gradients", 9 },
    { L"X and inverse Y", 10 },
    { L"Y and inverse X", 11 },
    { nullptr, 0 }
};
FILTER_ITEM_SELECT g_rt_space = { L"Spatial mask", 0, rt_space_opts };
FILTER_ITEM_SELECT::ITEM rt_average_opts[] = {
    { L"Mean of X and Y", 0 },
    { L"Mean of past 3", 1 },
    { L"Mean of past 5", 2 },
    { L"Mean of past 10", 3 },
    { L"Mean of past 15", 4 },
    { L"Mean with 1 adjacent", 5 },
    { L"Mean with 2 adjacent", 6 },
    { L"Mean with 3 adjacent", 7 },
    { L"Mean with 4 adjacent", 8 },
    { L"Add past 3", 9 },
    { L"Add past 5", 10 },
    { L"Add past 10", 11 },
    { nullptr, 0 }
};
FILTER_ITEM_SELECT g_rt_average = { L"Vector filter", 0, rt_average_opts };
FILTER_ITEM_SELECT::ITEM rt_mirror_opts[] = {
    { L"Reflect entire field", 0 },
    { L"Copy left half", 1 },
    { L"Copy right half", 2 },
    { L"Copy upper half", 3 },
    { L"Copy lower half", 4 },
    { nullptr, 0 }
};
FILTER_ITEM_SELECT g_rt_mirror = { L"Mirror source", 0, rt_mirror_opts };
FILTER_ITEM_SELECT::ITEM rt_sweep_opts[] = {
    { L"Sweep right", 0 },
    { L"Sweep left", 1 },
    { L"Sweep down", 2 },
    { L"Sweep up", 3 },
    { nullptr, 0 }
};
FILTER_ITEM_SELECT g_rt_sweep = { L"Sweep direction", 0, rt_sweep_opts };
FILTER_ITEM_SELECT::ITEM rt_sine_opts[] = {
    { L"Middle X", 0 },
    { L"Middle X without Y", 1 },
    { L"Middle Y", 2 },
    { L"Middle Y without X", 3 },
    { L"Outer X", 4 },
    { L"Outer X without Y", 5 },
    { L"Outer Y", 6 },
    { L"Outer Y without X", 7 },
    { L"Outer half-wave X", 8 },
    { L"Outer half-wave X without Y", 9 },
    { L"Outer half-wave Y", 10 },
    { L"Outer half-wave Y without X", 11 },
    { L"Oscillating X", 12 },
    { L"Oscillating X without Y", 13 },
    { L"Oscillating Y", 14 },
    { L"Oscillating Y without X", 15 },
    { L"Oscillating XY", 16 },
    { nullptr, 0 }
};
FILTER_ITEM_SELECT g_rt_sine = { L"Sine shape", 0, rt_sine_opts };
FILTER_ITEM_SELECT::ITEM rt_wave_opts[] = {
    { L"Right taper 1", 0 },
    { L"Left taper 1", 1 },
    { L"Both taper 1", 2 },
    { L"Right taper 2", 3 },
    { L"Left taper 2", 4 },
    { L"Both taper 2", 5 },
    { L"Both taper 3", 6 },
    { L"Cos X and sin Y", 7 },
    { L"Sin X and cos Y", 8 },
    { nullptr, 0 }
};
FILTER_ITEM_SELECT g_rt_wave = { L"Wave shape", 0, rt_wave_opts };
FILTER_ITEM_TRACK g_rt_pan_x = { L"Pan X (px/frame)", 12, -1024, 1024, 0.01 };
FILTER_ITEM_TRACK g_rt_pan_y = { L"Pan Y (px/frame)", 0, -1024, 1024, 0.01 };
FILTER_ITEM_TRACK g_rt_angle = { L"Spin (deg/frame)", 2, -180, 180, 0.01 };
FILTER_ITEM_TRACK g_rt_zoom = { L"Zoom (%/frame)", 3, -80, 200, 0.01 };
FILTER_ITEM_TRACK g_rt_center_x = { L"Pivot X (px)", 0, -8192, 8192, 0.01 };
FILTER_ITEM_TRACK g_rt_center_y = { L"Pivot Y (px)", 0, -8192, 8192, 0.01 };
FILTER_ITEM_TRACK g_rt_flow_gate = { L"Flow threshold", 0.25, 0, 8, 0.01 };
FILTER_ITEM_TRACK g_rt_push_x = { L"Extra X (px)", 12, -1024, 1024, 0.01 };
FILTER_ITEM_TRACK g_rt_push_y = { L"Extra Y (px)", 8, -1024, 1024, 0.01 };
FILTER_ITEM_TRACK g_rt_pulse = { L"Zoom amplitude (%)", 3, -80, 200, 0.01 };
FILTER_ITEM_TRACK g_rt_pulse_speed = { L"Pulse rate (Hz)", 1, -30, 30, 0.01 };
FILTER_ITEM_TRACK g_rt_pulse_phase = { L"Pulse phase (deg)", 0, -360, 360, 0.1 };
FILTER_ITEM_TRACK g_rt_offset_gate = { L"Offset threshold", 0.25, 0, 8, 0.01 };
FILTER_ITEM_TRACK g_rt_tile = { L"Tile size (px)", 32, 1, 512, 1 };
FILTER_ITEM_TRACK g_rt_hold = { L"Pattern hold (frames)", 3, 1, 120, 1 };
FILTER_ITEM_TRACK g_rt_seed = { L"Block seed", 1, 0, 999999, 1 };
FILTER_ITEM_TRACK g_rt_distance = { L"Scatter distance (px)", 24, -512, 512, 0.1 };
FILTER_ITEM_TRACK g_rt_spacing = { L"Neighbor spacing (px)", 16, 1, 512, 1 };
FILTER_ITEM_TRACK g_rt_amplitude = { L"Wave displacement (px)", 12, -512, 512, 0.1 };
FILTER_ITEM_TRACK g_rt_cycles = { L"Wave count", 2, 0.01, 64, 0.01 };
FILTER_ITEM_TRACK g_rt_speed = { L"Wave rate (Hz)", 1, -30, 30, 0.01 };
FILTER_ITEM_TRACK g_rt_phase = { L"Wave phase (deg)", 0, -360, 360, 0.1 };
FILTER_ITEM_TRACK g_rt_gate_all = { L"Vector threshold", 0.25, 0, 8, 0.01 };
FILTER_ITEM_TRACK g_rt_ramp = { L"Acceleration (%)", 0, -100, 100, 0.1 };
FILTER_ITEM_TRACK g_rt_mix = { L"Mosh blend (%)", 100, 0, 100, 0.1 };

using RtOp = FILTER_ITEM_HIDE_RULE::OPERATOR;
FILTER_ITEM_HIDE_RULE rt_rules[] = {
    { L"Blend T", L"Mode", RtOp::NOT_EQUAL, 0 },
    { L"Advect Scale", L"Mode", RtOp::EQUAL, 0 },
    { L"Mosh Refresh", L"Mode", RtOp::EQUAL, 0 },
    { L"Macroblock Size", L"Mode", RtOp::NOT_EQUAL, 2 },
    { L"Motion Threshold", L"Mode", RtOp::NOT_EQUAL, 2 },
    { L"Reset Datamosh", L"Mode", RtOp::EQUAL, 0 },
    { L"Mosh family", L"Mode", RtOp::NOT_EQUAL, 1 },
    { L"Motion field", L"Mode", RtOp::NOT_EQUAL, 1 },
    { L"Motion field", L"Mosh family", RtOp::NOT_EQUAL, 0 },
    { L"Offset type", L"Mode", RtOp::NOT_EQUAL, 1 },
    { L"Offset type", L"Mosh family", RtOp::NOT_EQUAL, 1 },
    { L"Block pattern", L"Mode", RtOp::NOT_EQUAL, 1 },
    { L"Block pattern", L"Mosh family", RtOp::NOT_EQUAL, 2 },
    { L"Spatial mask", L"Mode", RtOp::NOT_EQUAL, 1 },
    { L"Spatial mask", L"Mosh family", RtOp::NOT_EQUAL, 3 },
    { L"Vector filter", L"Mode", RtOp::NOT_EQUAL, 1 },
    { L"Vector filter", L"Mosh family", RtOp::NOT_EQUAL, 4 },
    { L"Mirror source", L"Mode", RtOp::NOT_EQUAL, 1 },
    { L"Mirror source", L"Mosh family", RtOp::NOT_EQUAL, 5 },
    { L"Sweep direction", L"Mode", RtOp::NOT_EQUAL, 1 },
    { L"Sweep direction", L"Mosh family", RtOp::NOT_EQUAL, 6 },
    { L"Sine shape", L"Mode", RtOp::NOT_EQUAL, 1 },
    { L"Sine shape", L"Mosh family", RtOp::NOT_EQUAL, 7 },
    { L"Wave shape", L"Mode", RtOp::NOT_EQUAL, 1 },
    { L"Wave shape", L"Mosh family", RtOp::NOT_EQUAL, 8 },
    { L"Pan X (px/frame)", L"Mode", RtOp::NOT_EQUAL, 1 },
    { L"Pan X (px/frame)", L"Mosh family", RtOp::NOT_EQUAL, 0 },
    { L"Pan X (px/frame)", L"Motion field", RtOp::EQUAL, 0 },
    { L"Pan X (px/frame)", L"Motion field", RtOp::EQUAL, 2 },
    { L"Pan X (px/frame)", L"Motion field", RtOp::EQUAL, 3 },
    { L"Pan X (px/frame)", L"Motion field", RtOp::EQUAL, 5 },
    { L"Pan X (px/frame)", L"Motion field", RtOp::EQUAL, 6 },
    { L"Pan Y (px/frame)", L"Mode", RtOp::NOT_EQUAL, 1 },
    { L"Pan Y (px/frame)", L"Mosh family", RtOp::NOT_EQUAL, 0 },
    { L"Pan Y (px/frame)", L"Motion field", RtOp::EQUAL, 0 },
    { L"Pan Y (px/frame)", L"Motion field", RtOp::EQUAL, 2 },
    { L"Pan Y (px/frame)", L"Motion field", RtOp::EQUAL, 3 },
    { L"Pan Y (px/frame)", L"Motion field", RtOp::EQUAL, 5 },
    { L"Pan Y (px/frame)", L"Motion field", RtOp::EQUAL, 6 },
    { L"Spin (deg/frame)", L"Mode", RtOp::NOT_EQUAL, 1 },
    { L"Spin (deg/frame)", L"Mosh family", RtOp::NOT_EQUAL, 0 },
    { L"Spin (deg/frame)", L"Motion field", RtOp::EQUAL, 0 },
    { L"Spin (deg/frame)", L"Motion field", RtOp::EQUAL, 1 },
    { L"Spin (deg/frame)", L"Motion field", RtOp::EQUAL, 3 },
    { L"Spin (deg/frame)", L"Motion field", RtOp::EQUAL, 5 },
    { L"Spin (deg/frame)", L"Motion field", RtOp::EQUAL, 6 },
    { L"Zoom (%/frame)", L"Mode", RtOp::NOT_EQUAL, 1 },
    { L"Zoom (%/frame)", L"Mosh family", RtOp::NOT_EQUAL, 0 },
    { L"Zoom (%/frame)", L"Motion field", RtOp::EQUAL, 0 },
    { L"Zoom (%/frame)", L"Motion field", RtOp::EQUAL, 1 },
    { L"Zoom (%/frame)", L"Motion field", RtOp::EQUAL, 2 },
    { L"Zoom (%/frame)", L"Motion field", RtOp::EQUAL, 5 },
    { L"Zoom (%/frame)", L"Motion field", RtOp::EQUAL, 6 },
    { L"Pivot X (px)", L"Mode", RtOp::NOT_EQUAL, 1 },
    { L"Pivot X (px)", L"Mosh family", RtOp::NOT_EQUAL, 0 },
    { L"Pivot X (px)", L"Motion field", RtOp::EQUAL, 0 },
    { L"Pivot X (px)", L"Motion field", RtOp::EQUAL, 1 },
    { L"Pivot X (px)", L"Motion field", RtOp::EQUAL, 5 },
    { L"Pivot X (px)", L"Motion field", RtOp::EQUAL, 6 },
    { L"Pivot Y (px)", L"Mode", RtOp::NOT_EQUAL, 1 },
    { L"Pivot Y (px)", L"Mosh family", RtOp::NOT_EQUAL, 0 },
    { L"Pivot Y (px)", L"Motion field", RtOp::EQUAL, 0 },
    { L"Pivot Y (px)", L"Motion field", RtOp::EQUAL, 1 },
    { L"Pivot Y (px)", L"Motion field", RtOp::EQUAL, 5 },
    { L"Pivot Y (px)", L"Motion field", RtOp::EQUAL, 6 },
    { L"Flow threshold", L"Mode", RtOp::NOT_EQUAL, 1 },
    { L"Flow threshold", L"Mosh family", RtOp::NOT_EQUAL, 0 },
    { L"Flow threshold", L"Motion field", RtOp::EQUAL, 1 },
    { L"Flow threshold", L"Motion field", RtOp::EQUAL, 2 },
    { L"Flow threshold", L"Motion field", RtOp::EQUAL, 3 },
    { L"Flow threshold", L"Motion field", RtOp::EQUAL, 4 },
    { L"Flow threshold", L"Motion field", RtOp::EQUAL, 6 },
    { L"Extra X (px)", L"Mode", RtOp::NOT_EQUAL, 1 },
    { L"Extra X (px)", L"Mosh family", RtOp::NOT_EQUAL, 1 },
    { L"Extra X (px)", L"Offset type", RtOp::EQUAL, 1 },
    { L"Extra X (px)", L"Offset type", RtOp::EQUAL, 3 },
    { L"Extra Y (px)", L"Mode", RtOp::NOT_EQUAL, 1 },
    { L"Extra Y (px)", L"Mosh family", RtOp::NOT_EQUAL, 1 },
    { L"Extra Y (px)", L"Offset type", RtOp::EQUAL, 2 },
    { L"Extra Y (px)", L"Offset type", RtOp::EQUAL, 3 },
    { L"Zoom amplitude (%)", L"Mode", RtOp::NOT_EQUAL, 1 },
    { L"Zoom amplitude (%)", L"Mosh family", RtOp::NOT_EQUAL, 1 },
    { L"Zoom amplitude (%)", L"Offset type", RtOp::NOT_EQUAL, 3 },
    { L"Pulse rate (Hz)", L"Mode", RtOp::NOT_EQUAL, 1 },
    { L"Pulse rate (Hz)", L"Mosh family", RtOp::NOT_EQUAL, 1 },
    { L"Pulse rate (Hz)", L"Offset type", RtOp::NOT_EQUAL, 3 },
    { L"Pulse phase (deg)", L"Mode", RtOp::NOT_EQUAL, 1 },
    { L"Pulse phase (deg)", L"Mosh family", RtOp::NOT_EQUAL, 1 },
    { L"Pulse phase (deg)", L"Offset type", RtOp::NOT_EQUAL, 3 },
    { L"Offset threshold", L"Mode", RtOp::NOT_EQUAL, 1 },
    { L"Offset threshold", L"Mosh family", RtOp::NOT_EQUAL, 1 },
    { L"Offset threshold", L"Offset type", RtOp::GREATER, 2 },
    { L"Tile size (px)", L"Mode", RtOp::NOT_EQUAL, 1 },
    { L"Tile size (px)", L"Mosh family", RtOp::NOT_EQUAL, 2 },
    { L"Pattern hold (frames)", L"Mode", RtOp::NOT_EQUAL, 1 },
    { L"Pattern hold (frames)", L"Mosh family", RtOp::NOT_EQUAL, 2 },
    { L"Block seed", L"Mode", RtOp::NOT_EQUAL, 1 },
    { L"Block seed", L"Mosh family", RtOp::NOT_EQUAL, 2 },
    { L"Scatter distance (px)", L"Mode", RtOp::NOT_EQUAL, 1 },
    { L"Scatter distance (px)", L"Mosh family", RtOp::NOT_EQUAL, 2 },
    { L"Neighbor spacing (px)", L"Mode", RtOp::NOT_EQUAL, 1 },
    { L"Neighbor spacing (px)", L"Mosh family", RtOp::NOT_EQUAL, 4 },
    { L"Neighbor spacing (px)", L"Vector filter", RtOp::LESS, 5 },
    { L"Neighbor spacing (px)", L"Vector filter", RtOp::GREATER, 8 },
    { L"Wave displacement (px)", L"Mode", RtOp::NOT_EQUAL, 1 },
    { L"Wave displacement (px)", L"Mosh family", RtOp::LESS, 6 },
    { L"Wave displacement (px)", L"Mosh family", RtOp::GREATER, 8 },
    { L"Wave count", L"Mode", RtOp::NOT_EQUAL, 1 },
    { L"Wave count", L"Mosh family", RtOp::LESS, 7 },
    { L"Wave count", L"Mosh family", RtOp::GREATER, 8 },
    { L"Wave rate (Hz)", L"Mode", RtOp::NOT_EQUAL, 1 },
    { L"Wave rate (Hz)", L"Mosh family", RtOp::LESS, 6 },
    { L"Wave rate (Hz)", L"Mosh family", RtOp::GREATER, 8 },
    { L"Wave phase (deg)", L"Mode", RtOp::NOT_EQUAL, 1 },
    { L"Wave phase (deg)", L"Mosh family", RtOp::LESS, 6 },
    { L"Wave phase (deg)", L"Mosh family", RtOp::GREATER, 8 },
    { L"Vector threshold", L"Mode", RtOp::NOT_EQUAL, 1 },
    { L"Vector threshold", L"Mosh family", RtOp::LESS, 3 },
    { L"Acceleration (%)", L"Mode", RtOp::NOT_EQUAL, 1 },
    { L"Mosh blend (%)", L"Mode", RtOp::NOT_EQUAL, 1 },
};
void* g_retime_items[] = {
    &g_rt_mode, &g_rt_blend, &g_rt_advect, &g_rt_refresh, &g_rt_block,
    &g_rt_thresh, &g_rt_reset, &g_rt_group, &g_rt_profile, &g_rt_offset,
    &g_rt_scatter, &g_rt_space, &g_rt_average, &g_rt_mirror, &g_rt_sweep,
    &g_rt_sine, &g_rt_wave, &g_rt_pan_x, &g_rt_pan_y, &g_rt_angle,
    &g_rt_zoom, &g_rt_center_x, &g_rt_center_y, &g_rt_flow_gate, &g_rt_push_x,
    &g_rt_push_y, &g_rt_pulse, &g_rt_pulse_speed, &g_rt_pulse_phase, &g_rt_offset_gate,
    &g_rt_tile, &g_rt_hold, &g_rt_seed, &g_rt_distance, &g_rt_spacing,
    &g_rt_amplitude, &g_rt_cycles, &g_rt_speed, &g_rt_phase, &g_rt_gate_all,
    &g_rt_ramp, &g_rt_mix, &rt_rules[0], &rt_rules[1], &rt_rules[2],
    &rt_rules[3], &rt_rules[4], &rt_rules[5], &rt_rules[6], &rt_rules[7],
    &rt_rules[8], &rt_rules[9], &rt_rules[10], &rt_rules[11], &rt_rules[12],
    &rt_rules[13], &rt_rules[14], &rt_rules[15], &rt_rules[16], &rt_rules[17],
    &rt_rules[18], &rt_rules[19], &rt_rules[20], &rt_rules[21], &rt_rules[22],
    &rt_rules[23], &rt_rules[24], &rt_rules[25], &rt_rules[26], &rt_rules[27],
    &rt_rules[28], &rt_rules[29], &rt_rules[30], &rt_rules[31], &rt_rules[32],
    &rt_rules[33], &rt_rules[34], &rt_rules[35], &rt_rules[36], &rt_rules[37],
    &rt_rules[38], &rt_rules[39], &rt_rules[40], &rt_rules[41], &rt_rules[42],
    &rt_rules[43], &rt_rules[44], &rt_rules[45], &rt_rules[46], &rt_rules[47],
    &rt_rules[48], &rt_rules[49], &rt_rules[50], &rt_rules[51], &rt_rules[52],
    &rt_rules[53], &rt_rules[54], &rt_rules[55], &rt_rules[56], &rt_rules[57],
    &rt_rules[58], &rt_rules[59], &rt_rules[60], &rt_rules[61], &rt_rules[62],
    &rt_rules[63], &rt_rules[64], &rt_rules[65], &rt_rules[66], &rt_rules[67],
    &rt_rules[68], &rt_rules[69], &rt_rules[70], &rt_rules[71], &rt_rules[72],
    &rt_rules[73], &rt_rules[74], &rt_rules[75], &rt_rules[76], &rt_rules[77],
    &rt_rules[78], &rt_rules[79], &rt_rules[80], &rt_rules[81], &rt_rules[82],
    &rt_rules[83], &rt_rules[84], &rt_rules[85], &rt_rules[86], &rt_rules[87],
    &rt_rules[88], &rt_rules[89], &rt_rules[90], &rt_rules[91], &rt_rules[92],
    &rt_rules[93], &rt_rules[94], &rt_rules[95], &rt_rules[96], &rt_rules[97],
    &rt_rules[98], &rt_rules[99], &rt_rules[100], &rt_rules[101], &rt_rules[102],
    &rt_rules[103], &rt_rules[104], &rt_rules[105], &rt_rules[106], &rt_rules[107],
    &rt_rules[108], &rt_rules[109], &rt_rules[110], &rt_rules[111], &rt_rules[112],
    &rt_rules[113], &rt_rules[114], &rt_rules[115], &rt_rules[116], &rt_rules[117],
    &rt_rules[118], &rt_rules[119],
    nullptr
};

// Borrowed textures are valid only during this FILTER_PROC_VIDEO call.
static void bind_mosh_source(FILTER_PROC_VIDEO* video, RetimeMoshParams& p) {
    if (p.mode != 1) return;
    if (p.duration <= 0 && video->object) p.duration = video->object->frame_total;
    if (p.motion_profile != 75 || g_host_version.load(std::memory_order_relaxed) < 2011500) return;
    if (p.donor_layer > 0 && video->get_image_resource_texture2d)
        p.donor = video->get_image_resource_texture2d(L"cache:aul2_mosh_donor");
    else if (p.donor_layer == 0 && video->get_framebuffer_texture2d)
        p.donor = video->get_framebuffer_texture2d();
}

bool proc_video_retime_mosh(FILTER_PROC_VIDEO* video) {
    SCOMP_FILTER_TRY
    if (!g_compkit_enabled.load(std::memory_order_relaxed)) return true;
    if (!video || !video->get_image_texture2d || !g_gpu_engine) return true;
    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return true;

    CompGpuCommand cmd{};
    cmd.op                   = CompOp::FlowRetimeMosh;
    cmd.retime.mode          = clamp_i(g_rt_mode.value, 0, 2);
    cmd.retime.blend_t       = safe_finite_f(g_rt_blend.value, 0.5f);
    cmd.retime.advect_scale  = safe_finite_f(g_rt_advect.value, 1.2f);
    cmd.retime.refresh_rate  = safe_finite_f(g_rt_refresh.value, 0.04f);
    cmd.retime.block_size    = safe_finite_f(g_rt_block.value, 1.0f);
    const int family = clamp_i(g_rt_group.value,0,9);
    const int profiles[] = {
        clamp_i(g_rt_profile.value,0,6), 7+clamp_i(g_rt_offset.value,0,4),
        12+clamp_i(g_rt_scatter.value,0,3), 16+clamp_i(g_rt_space.value,0,11),
        28+clamp_i(g_rt_average.value,0,11), 40+clamp_i(g_rt_mirror.value,0,4),
        45+clamp_i(g_rt_sweep.value,0,3), 49+clamp_i(g_rt_sine.value,0,16),
        66+clamp_i(g_rt_wave.value,0,8), 75
    };
    auto& p = cmd.retime;
    p.motion_profile = profiles[family];
    p.motion_thresh = safe_finite_f(p.mode != 1 ? g_rt_thresh.value :
        family == 0 ? g_rt_flow_gate.value : family == 1 ? g_rt_offset_gate.value : g_rt_gate_all.value, .25f);
    p.reset_mosh = g_rt_reset.value;
    p.pan_x = safe_finite_f(family == 1 ? g_rt_push_x.value : g_rt_pan_x.value, 12.f);
    p.pan_y = safe_finite_f(family == 1 ? g_rt_push_y.value : g_rt_pan_y.value, 0.f);
    p.angle = safe_finite_f(g_rt_angle.value, 2.f);
    p.zoom = safe_finite_f(family == 1 ? g_rt_pulse.value : g_rt_zoom.value, 3.f);
    p.center_x = family == 0 ? safe_finite_f(g_rt_center_x.value, 0.f) : 0.f;
    p.center_y = family == 0 ? safe_finite_f(g_rt_center_y.value, 0.f) : 0.f;
    p.mix = safe_finite_f(g_rt_mix.value, 100.f)*.01f;
    p.ramp = safe_finite_f(g_rt_ramp.value, 0.f)*.01f;
    p.speed = safe_finite_f(family == 1 ? g_rt_pulse_speed.value : g_rt_speed.value, 1.f);
    p.phase = safe_finite_f(family == 1 ? g_rt_pulse_phase.value : g_rt_phase.value, 0.f);
    p.cycles = safe_finite_f(g_rt_cycles.value, 2.f);
    p.amplitude = safe_finite_f(family == 2 ? g_rt_distance.value : g_rt_amplitude.value, 12.f);
    p.seed = static_cast<int>(safe_finite_f(g_rt_seed.value,1.f));
    p.tile = static_cast<int>(safe_finite_f(family == 4 ? g_rt_spacing.value : g_rt_tile.value,32.f));
    p.hold = static_cast<int>(safe_finite_f(g_rt_hold.value,3.f));
    bind_mosh_source(video,p);

    const int frame = video->object ? video->object->frame : 0;
    aul2box_bus::RenderScope render_scope(video, g_host_version.load(std::memory_order_relaxed));
    g_gpu_engine->execute_command(tex, derive_instance_key(video, 2ULL), frame, derive_fps(video), cmd);
    return true;
    SCOMP_FILTER_CATCH(true)
}

// 3. CompKit Temporal Denoise & Deflicker (SVGF)
FILTER_ITEM_TRACK g_svgf_temp   = { L"Temporal Strength", 0.85, 0.0,  1.0,  0.01 };
FILTER_ITEM_TRACK g_svgf_clamp  = { L"Ghost Clamp Sigma", 1.75, 0.5,  4.0,  0.05 };
FILTER_ITEM_TRACK g_svgf_spat   = { L"Spatial A-Trous",   0.75, 0.0,  1.0,  0.01 };
FILTER_ITEM_TRACK g_svgf_sluma  = { L"Edge Luma Sigma",   3.50, 0.1,  20.0, 0.05 };
FILTER_ITEM_TRACK g_svgf_schrm  = { L"Edge Chroma Sigma", 0.18, 0.02, 2.0,  0.01 };
FILTER_ITEM_TRACK g_svgf_deflick= { L"Deflicker",         0.35, 0.0,  1.0,  0.01 };
FILTER_ITEM_TRACK g_svgf_passes = { L"Wavelet Passes",    3.0,  0.0,  3.0,  1.0  };
FILTER_ITEM_TRACK g_svgf_maxh   = { L"Max History",       16.0, 2.0,  32.0, 1.0  };

void* g_svgf_items[] = {
    &g_svgf_temp, &g_svgf_clamp, &g_svgf_spat, &g_svgf_sluma,
    &g_svgf_schrm, &g_svgf_deflick, &g_svgf_passes, &g_svgf_maxh, nullptr
};

bool proc_video_svgf(FILTER_PROC_VIDEO* video) {
    SCOMP_FILTER_TRY
    if (!g_compkit_enabled.load(std::memory_order_relaxed)) return true;
    if (!video || !video->get_image_texture2d || !g_gpu_engine) return true;
    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return true;

    CompGpuCommand cmd{};
    cmd.op                     = CompOp::SvgfDenoise;
    cmd.svgf.temporal_strength = safe_finite_f(g_svgf_temp.value, 0.85f);
    cmd.svgf.clamp_sigma       = safe_finite_f(g_svgf_clamp.value, 1.75f);
    cmd.svgf.spatial_strength  = safe_finite_f(g_svgf_spat.value, 0.75f);
    cmd.svgf.sigma_luma        = safe_finite_f(g_svgf_sluma.value, 3.5f);
    cmd.svgf.sigma_chroma      = safe_finite_f(g_svgf_schrm.value, 0.18f);
    cmd.svgf.deflicker         = safe_finite_f(g_svgf_deflick.value, 0.35f);
    cmd.svgf.atrous_passes     = static_cast<int>(std::llround(safe_finite(g_svgf_passes.value, 3.0)));
    cmd.svgf.max_history       = safe_finite_f(g_svgf_maxh.value, 16.0f);

    const int frame = video->object ? video->object->frame : 0;
    aul2box_bus::RenderScope render_scope(video, g_host_version.load(std::memory_order_relaxed));
    g_gpu_engine->execute_command(tex, derive_instance_key(video, 3ULL), frame, derive_fps(video), cmd);
    return true;
    SCOMP_FILTER_CATCH(true)
}

// 4. CompKit Planar Stabilizer (Zero-Stall Async 6-DOF Affine/Homography)
FILTER_ITEM_SELECT::ITEM g_stab_border_opts[] = {
    { L"Clamp Edge",        0 },
    { L"Mirror Reflect",    1 },
    { L"Transparent Black", 2 },
    { nullptr,              0 }
};

FILTER_ITEM_TRACK  g_stab_str    = { L"Smooth Strength",       0.85, 0.0,  1.0,  0.01  };
FILTER_ITEM_TRACK  g_stab_cutoff = { L"Min Cutoff (Hz)",       0.45, 0.05, 8.0,  0.02  };
FILTER_ITEM_TRACK  g_stab_beta   = { L"Pan Speed Beta",        0.05, 0.0,  2.0,  0.005 };
FILTER_ITEM_TRACK  g_stab_grid   = { L"Local Mesh Strength",  0.0,  0.0,  1.0,  0.01  };
FILTER_ITEM_CHECK  g_stab_auto   = { L"Auto Stabilize", false };
FILTER_ITEM_CHECK  g_stab_rot    = { L"Stabilize Rotation",    true                    };
FILTER_ITEM_CHECK  g_stab_scale  = { L"Stabilize Scale",       false                   };
FILTER_ITEM_CHECK  g_stab_shear  = { L"Stabilize Shear (6DOF)",true                    };
FILTER_ITEM_CHECK  g_stab_zoom   = { L"Auto Edge Zoom",        true                    };
FILTER_ITEM_TRACK  g_stab_maxz   = { L"Max Auto Zoom",         1.25, 1.0,  2.0,  0.01  };
FILTER_ITEM_SELECT g_stab_border = { L"Border Mode",           0,    g_stab_border_opts};
FILTER_ITEM_CHECK  g_stab_reset  = { L"Reset Trajectory",      false                   };

void* g_stab_items[] = {
    &g_stab_str, &g_stab_cutoff, &g_stab_beta, &g_stab_rot,
    &g_stab_scale, &g_stab_shear, &g_stab_zoom, &g_stab_maxz, &g_stab_border, &g_stab_reset, &g_stab_grid, &g_stab_auto, nullptr
};

bool proc_video_stabilizer(FILTER_PROC_VIDEO* video) {
    SCOMP_FILTER_TRY
    if (!g_compkit_enabled.load(std::memory_order_relaxed)) return true;
    if (!video || !video->get_image_texture2d || !g_gpu_engine) return true;
    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return true;

    CompGpuCommand cmd{};
    cmd.op                 = CompOp::PlanarStabilizer;
    cmd.stab.strength      = safe_finite_f(g_stab_str.value, 0.85f);
    cmd.stab.min_cutoff    = safe_finite_f(g_stab_cutoff.value, 0.45f);
    cmd.stab.beta          = safe_finite_f(g_stab_beta.value, 0.05f);
    cmd.stab.grid_strength = safe_finite_f(g_stab_grid.value, 0.0f);
    cmd.stab.automatic = g_stab_auto.value;
    cmd.stab.stab_rotation = g_stab_rot.value;
    cmd.stab.stab_scale    = g_stab_scale.value;
    cmd.stab.stab_shear    = g_stab_shear.value;
    cmd.stab.auto_zoom     = g_stab_zoom.value;
    cmd.stab.max_zoom      = safe_finite_f(g_stab_maxz.value, 1.25f);
    cmd.stab.border_mode   = clamp_i(g_stab_border.value, 0, 2);
    cmd.stab.reset_track   = g_stab_reset.value;

    const int frame = video->object ? video->object->frame : 0;
    aul2box_bus::RenderScope render_scope(video, g_host_version.load(std::memory_order_relaxed));
    g_gpu_engine->execute_command(tex, derive_instance_key(video, 4ULL), frame, derive_fps(video), cmd);
    return true;
    SCOMP_FILTER_CATCH(true)
}

// 5. CompKit IBK Pro Chroma Keyer (Clean-Plate + Edge-Extend + Gaussian Light-Wrap)
FILTER_ITEM_SELECT::ITEM g_ibk_screen_opts[] = {
    { L"Green Screen",  0 },
    { L"Blue Screen",   1 },
    { L"Custom Color",  2 },
    { nullptr,          0 }
};

FILTER_ITEM_SELECT::ITEM g_ibk_view_opts[] = {
    { L"Final Composite",  0 },
    { L"Alpha Matte",      1 },
    { L"Status Map",       2 },
    { L"Despilled RGB",    3 },
    { L"Auto Clean Plate", 4 },
    { nullptr,             0 }
};

FILTER_ITEM_SELECT g_ibk_screen  = { L"Screen Type",      0,      g_ibk_screen_opts };
aul2box::RgbItem  g_ibk_color   = { L"Custom Screen",    0x0CE60C                  };
FILTER_ITEM_TRACK  g_ibk_bal     = { L"Screen Balance",   0.50,   0.0,  1.0,  0.01  };
FILTER_ITEM_TRACK  g_ibk_gain    = { L"Screen Gain",      1.25,   0.25, 4.0,  0.01  };
FILTER_ITEM_TRACK  g_ibk_cplate  = { L"Clean Plate Auto", 0.85,   0.0,  1.0,  0.01  };
FILTER_ITEM_TRACK  g_ibk_cblk    = { L"Clip Black",       0.10,   0.0,  0.95, 0.005 };
FILTER_ITEM_TRACK  g_ibk_cwht    = { L"Clip White",       0.88,   0.05, 1.0,  0.005 };
FILTER_ITEM_TRACK  g_ibk_soft    = { L"Edge Softness",    1.00,   0.0,  8.0,  0.05  };
FILTER_ITEM_TRACK  g_ibk_despill = { L"Despill (Oklab)",  0.90,   0.0,  1.0,  0.01  };
FILTER_ITEM_TRACK  g_ibk_eext    = { L"Edge Extend",      0.55,   0.0,  1.0,  0.01  };
FILTER_ITEM_TRACK  g_ibk_choke   = { L"Edge Choke",       0.00,  -6.0,  6.0,  0.05  };
FILTER_ITEM_TRACK  g_ibk_wrap    = { L"Light-Wrap",       0.25,   0.0,  2.0,  0.01  };
FILTER_ITEM_TRACK  g_ibk_wrad    = { L"Wrap Radius",      6.0,    1.0,  32.0, 0.5   };
aul2box::RgbItem  g_ibk_wcol    = { L"Wrap Color",       0xE6F2FF                  };
FILTER_ITEM_CHECK  g_ibk_capbg   = { L"Capture BG Plate", false                     };
FILTER_ITEM_SELECT g_ibk_view    = { L"Output View",      0,      g_ibk_view_opts   };

void* g_ibk_items[] = {
    &g_ibk_screen, &g_ibk_color, &g_ibk_bal, &g_ibk_gain, &g_ibk_cplate,
    &g_ibk_cblk, &g_ibk_cwht, &g_ibk_soft, &g_ibk_despill, &g_ibk_eext,
    &g_ibk_choke, &g_ibk_wrap, &g_ibk_wrad, &g_ibk_wcol, &g_ibk_capbg, &g_ibk_view, nullptr
};

bool proc_video_ibk(FILTER_PROC_VIDEO* video) {
    SCOMP_FILTER_TRY
    if (!g_compkit_enabled.load(std::memory_order_relaxed)) return true;
    if (!video || !video->get_image_texture2d || !g_gpu_engine) return true;
    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return true;

    CompGpuCommand cmd{};
    cmd.op                 = CompOp::IbkKeyer;
    cmd.ibk.screen_type    = clamp_i(g_ibk_screen.value, 0, 2);
    cmd.ibk.screen_r       = static_cast<float>(g_ibk_color.value.r) / 255.0f;
    cmd.ibk.screen_g       = static_cast<float>(g_ibk_color.value.g) / 255.0f;
    cmd.ibk.screen_b       = static_cast<float>(g_ibk_color.value.b) / 255.0f;
    cmd.ibk.screen_balance = safe_finite_f(g_ibk_bal.value, 0.50f);
    cmd.ibk.screen_gain    = safe_finite_f(g_ibk_gain.value, 1.25f);
    cmd.ibk.clean_plate    = safe_finite_f(g_ibk_cplate.value, 0.85f);
    cmd.ibk.clip_black     = safe_finite_f(g_ibk_cblk.value, 0.10f);
    cmd.ibk.clip_white     = safe_finite_f(g_ibk_cwht.value, 0.88f);
    cmd.ibk.edge_softness  = safe_finite_f(g_ibk_soft.value, 1.0f);
    cmd.ibk.despill        = safe_finite_f(g_ibk_despill.value, 0.90f);
    cmd.ibk.edge_extend    = safe_finite_f(g_ibk_eext.value, 0.55f);
    cmd.ibk.choke          = safe_finite_f(g_ibk_choke.value, 0.0f);
    cmd.ibk.light_wrap     = safe_finite_f(g_ibk_wrap.value, 0.25f);
    cmd.ibk.wrap_radius    = safe_finite_f(g_ibk_wrad.value, 6.0f);
    cmd.ibk.wrap_r         = static_cast<float>(g_ibk_wcol.value.r) / 255.0f;
    cmd.ibk.wrap_g         = static_cast<float>(g_ibk_wcol.value.g) / 255.0f;
    cmd.ibk.wrap_b         = static_cast<float>(g_ibk_wcol.value.b) / 255.0f;
    cmd.ibk.capture_bg     = g_ibk_capbg.value;
    cmd.ibk.view_mode      = clamp_i(g_ibk_view.value, 0, 4);

    const int frame = video->object ? video->object->frame : 0;
    aul2box_bus::RenderScope render_scope(video, g_host_version.load(std::memory_order_relaxed));
    g_gpu_engine->execute_command(tex, derive_instance_key(video, 5ULL), frame, derive_fps(video), cmd);
    return true;
    SCOMP_FILTER_CATCH(true)
}

// 6. CompKit Bezier Roto Mask (Multi-Spline up to 8 Shapes + Boolean Ops + Planar Track Link)
FILTER_ITEM_SELECT::ITEM g_roto_view_opts[] = {
    { L"Apply Mask",              0 },
    { L"Mask Alpha Only",         1 },
    { L"Overlay Outline Preview", 2 },
    { nullptr,                    0 }
};

FILTER_ITEM_SELECT::ITEM g_roto_op_opts[] = {
    { L"Add (Union)",     0 },
    { L"Subtract (Hole)", 1 },
    { L"Intersect",       2 },
    { nullptr,            0 }
};

FILTER_ITEM_TRACK  g_roto_shape_i = { L"Active Shape",    1.0,   1.0,   8.0,   1.0  };
FILTER_ITEM_CHECK  g_roto_sh_on   = { L"Shape Enabled",   true                      };
FILTER_ITEM_SELECT g_roto_sh_op   = { L"Shape Op",        0,     g_roto_op_opts     };
FILTER_ITEM_TRACK  g_roto_nodes   = { L"Node Count",      4.0,   4.0,   8.0,   1.0  };
FILTER_ITEM_TRACK  g_roto_fin     = { L"Feather Inner",   4.0,   0.0,   256.0, 0.5  };
FILTER_ITEM_TRACK  g_roto_fout    = { L"Feather Outer",   6.0,   0.0,   256.0, 0.5  };
FILTER_ITEM_TRACK  g_roto_expand  = { L"Expansion (px)",  0.0,  -256.0, 256.0, 0.5  };
FILTER_ITEM_CHECK  g_roto_invert  = { L"Invert Mask",     false                     };
FILTER_ITEM_CHECK  g_roto_linkpt  = { L"Link Planar Track", false                   };
FILTER_ITEM_CHECK  g_roto_tang    = { L"Show Tangents",   true                      };
FILTER_ITEM_SELECT g_roto_view    = { L"Output View",     0,     g_roto_view_opts   };
FILTER_ITEM_DATA<BezierRotoData> g_roto_data = { L"CompKitBezierRoto" };

void on_roto_reset_btn(EDIT_SECTION* , OBJECT_HANDLE , LPCWSTR , LPCWSTR ) {
    try {
        if (g_roto_data.value) {
            int cnt = clamp_i(static_cast<int>(std::llround(safe_finite(g_roto_nodes.value, 4.0))), 4, 8);
            init_default_bezier_polygon(*g_roto_data.value, cnt);
            g_roto_shape_i.value = 1.0;
            g_roto_sh_on.value   = true;
            g_roto_sh_op.value   = 0;
            g_roto_nodes.value   = static_cast<double>(cnt);
        }
    } catch (...) {
    }
}
FILTER_ITEM_BUTTON g_roto_reset_btn = { L"Reset Bezier Polygon", &on_roto_reset_btn };

void* g_roto_items[] = {
    &g_roto_shape_i, &g_roto_sh_on, &g_roto_sh_op,
    &g_roto_nodes, &g_roto_fin, &g_roto_fout, &g_roto_expand,
    &g_roto_invert, &g_roto_linkpt, &g_roto_tang, &g_roto_view, &g_roto_reset_btn,
    &g_roto_data, nullptr
};

void on_roto_anchor_drag(ANCHOR_SECTION* anchor) {
    try {
        if (!anchor || !g_roto_data.value) return;
        BezierRotoData& d = *g_roto_data.value;
        if (!d.initialized) {
            init_default_bezier_polygon(d, clamp_i(static_cast<int>(std::llround(safe_finite(g_roto_nodes.value, 4.0))), 4, 8));
        }
        const int sidx = clamp_i(d.active_shape, 0, BezierRotoData::kMaxShapes - 1);
        RotoShape& sh  = d.shapes[sidx];
        const float fw = static_cast<float>((std::max)(d.last_w, 1));
        const float fh = static_cast<float>((std::max)(d.last_h, 1));
        const int   n  = clamp_i(sh.node_count, 3, 8);

        const float nx = clamp_f(anchor->x / fw, -1.5f, 1.5f);
        const float ny = clamp_f(anchor->y / fh, -1.5f, 1.5f);

        if (anchor->index >= 0 && anchor->index < n) {
            sh.nodes[anchor->index].x = nx;
            sh.nodes[anchor->index].y = ny;
        } else if (anchor->index >= 100 && anchor->index < 100 + n) {
            int i = anchor->index - 100;
            sh.nodes[i].in_dx = clamp_f(nx - sh.nodes[i].x, -1.0f, 1.0f);
            sh.nodes[i].in_dy = clamp_f(ny - sh.nodes[i].y, -1.0f, 1.0f);
        } else if (anchor->index >= 200 && anchor->index < 200 + n) {
            int i = anchor->index - 200;
            sh.nodes[i].out_dx = clamp_f(nx - sh.nodes[i].x, -1.0f, 1.0f);
            sh.nodes[i].out_dy = clamp_f(ny - sh.nodes[i].y, -1.0f, 1.0f);
        }
    } catch (...) {
    }
}

void publish_bezier_roto_anchors(FILTER_PROC_VIDEO* video, const BezierRotoData& d, int w, int h) noexcept {
    const DWORD ver = g_host_version.load(std::memory_order_relaxed);
    if (ver < kVerAnchorHandle || !video || !video->anchor || !video->anchor->set_anchor_move_point) {
        return;
    }

    const float fw   = static_cast<float>((std::max)(w, 1));
    const float fh   = static_cast<float>((std::max)(h, 1));
    const int   sidx = clamp_i(d.active_shape, 0, BezierRotoData::kMaxShapes - 1);

    const PIXEL_RGBA col_active   = PIXEL_RGBA::FROM_CODE(0x30F0FF);
    const PIXEL_RGBA col_inactive = PIXEL_RGBA::FROM_CODE(0x6688AA);
    const PIXEL_RGBA col_tang     = PIXEL_RGBA::FROM_CODE(0xFFB84D);

    if (video->anchor->set_anchor_line_color) {
        constexpr int kSteps = 8;
        for (int s = 0; s < BezierRotoData::kMaxShapes; ++s) {
            const RotoShape& sh = d.shapes[s];
            if (!sh.enabled || sh.node_count < 3) continue;
            const int n = clamp_i(sh.node_count, 3, 8);
            const PIXEL_RGBA line_col = (s == sidx) ? col_active : col_inactive;
            for (int i = 0; i < n; ++i) {
                const BezierNode& a = sh.nodes[i];
                const BezierNode& b = sh.nodes[(i + 1) % n];

                const float p0x = a.x * fw,               p0y = a.y * fh;
                const float p1x = (a.x + a.out_dx) * fw,  p1y = (a.y + a.out_dy) * fh;
                const float p2x = (b.x + b.in_dx)  * fw,  p2y = (b.y + b.in_dy)  * fh;
                const float p3x = b.x * fw,               p3y = b.y * fh;

                float prev_x = p0x;
                float prev_y = p0y;
                for (int k = 1; k <= kSteps; ++k) {
                    const float t  = static_cast<float>(k) / static_cast<float>(kSteps);
                    const float u  = 1.0f - t;
                    const float u2 = u * u;
                    const float t2 = t * t;
                    const float cx = u2 * u * p0x + 3.0f * u2 * t * p1x + 3.0f * u * t2 * p2x + t2 * t * p3x;
                    const float cy = u2 * u * p0y + 3.0f * u2 * t * p1y + 3.0f * u * t2 * p2y + t2 * t * p3y;
                    video->anchor->set_anchor_line_color(prev_x, prev_y, 0.0f, cx, cy, 0.0f, 0, line_col);
                    prev_x = cx;
                    prev_y = cy;
                }
            }
        }
    }

    const RotoShape& ash = d.shapes[sidx];
    if (ash.enabled && ash.node_count >= 3) {
        const int n = clamp_i(ash.node_count, 3, 8);
        for (int i = 0; i < n; ++i) {
            const BezierNode& a = ash.nodes[i];
            const float px = a.x * fw;
            const float py = a.y * fh;

            video->anchor->set_anchor_move_point(i, px, py, 0.0f, 0, &on_roto_anchor_drag);

            if (g_roto_tang.value) {
                const float ix = (a.x + a.in_dx)  * fw;
                const float iy = (a.y + a.in_dy)  * fh;
                const float ox = (a.x + a.out_dx) * fw;
                const float oy = (a.y + a.out_dy) * fh;

                if (video->anchor->set_anchor_line_color) {
                    video->anchor->set_anchor_line_color(px, py, 0.0f, ix, iy, 0.0f, 0, col_tang);
                    video->anchor->set_anchor_line_color(px, py, 0.0f, ox, oy, 0.0f, 0, col_tang);
                }
                video->anchor->set_anchor_move_point(100 + i, ix, iy, 0.0f, ANCHOR_HANDLE::FLAG_SMALL_POINT, &on_roto_anchor_drag);
                video->anchor->set_anchor_move_point(200 + i, ox, oy, 0.0f, ANCHOR_HANDLE::FLAG_SMALL_POINT, &on_roto_anchor_drag);
            }
        }
    }
}

bool proc_video_bezier_roto(FILTER_PROC_VIDEO* video) {
    SCOMP_FILTER_TRY
    if (!g_compkit_enabled.load(std::memory_order_relaxed)) return true;
    if (!video || !video->get_image_texture2d || !g_gpu_engine) return true;
    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return true;

    D3D11_TEXTURE2D_DESC td{};
    tex->GetDesc(&td);

    BezierRotoData* d = g_roto_data.value ? g_roto_data.value : &g_roto_data.default_value;
    const int req_n = clamp_i(static_cast<int>(std::llround(safe_finite(g_roto_nodes.value, 4.0))), 4, 8);
    if (!d->initialized) {
        init_default_bezier_polygon(*d, req_n);
    }

    const int prev_sidx = clamp_i(d->active_shape, 0, BezierRotoData::kMaxShapes - 1);
    const int sidx      = clamp_i(static_cast<int>(std::llround(safe_finite(g_roto_shape_i.value, 1.0))) - 1, 0, BezierRotoData::kMaxShapes - 1);
    const bool switched_shape = (sidx != prev_sidx);
    d->active_shape = sidx;
    RotoShape& ash  = d->shapes[sidx];

    auto init_new_slot = [&](int slot_idx, int node_cnt, int op_val) noexcept {
        const float cx  = (slot_idx <= 1) ? 0.0f : (0.06f * static_cast<float>(slot_idx - 1));
        const float rad = (slot_idx == 0) ? 0.30f : 0.16f;
        init_default_roto_shape(d->shapes[slot_idx], node_cnt, cx, 0.0f, rad, op_val);
        d->shape_count = (std::max)(d->shape_count, slot_idx + 1);
    };

    if (switched_shape) {
        if (!is_roto_shape_valid_geometry(ash)) {
            // Newly selected uncreated slot: initialize a valid non-collapsed polygon immediately
            init_new_slot(sidx, req_n, 0);
        }
        // Load target shape's saved properties into UI controls instead of overwriting with previous shape's controls
        g_roto_sh_on.value = (ash.enabled != 0);
        g_roto_sh_op.value = clamp_i(ash.bool_op, 0, 2);
        g_roto_nodes.value = static_cast<double>(clamp_i(ash.node_count, 4, 8));
    } else {
        if (!is_roto_shape_valid_geometry(ash)) {
            if (g_roto_sh_on.value) {
                init_new_slot(sidx, req_n, clamp_i(g_roto_sh_op.value, 0, 2));
            }
        } else {
            ash.enabled = g_roto_sh_on.value ? 1 : 0;
            ash.bool_op = clamp_i(g_roto_sh_op.value, 0, 2);
            if (req_n != ash.node_count) {
                resample_roto_shape(ash, req_n);
            }
        }
    }
    d->last_w   = static_cast<int>(td.Width);
    d->last_h   = static_cast<int>(td.Height);

    CompGpuCommand cmd{};
    cmd.op                     = CompOp::BezierRoto;
    cmd.roto.seg_count         = req_n;
    cmd.roto.feather_inner     = safe_finite_f(g_roto_fin.value, 4.0f);
    cmd.roto.feather_outer     = safe_finite_f(g_roto_fout.value, 6.0f);
    cmd.roto.expansion         = safe_finite_f(g_roto_expand.value, 0.0f);
    cmd.roto.invert            = g_roto_invert.value;
    cmd.roto.link_planar_track = g_roto_linkpt.value;
    cmd.roto.view_mode         = clamp_i(g_roto_view.value, 0, 2);
    cmd.roto.shape             = *d;

    const int frame = video->object ? video->object->frame : 0;
    aul2box_bus::RenderScope render_scope(video, g_host_version.load(std::memory_order_relaxed));
    g_gpu_engine->execute_command(tex, derive_instance_key(video, 6ULL), frame, derive_fps(video), cmd);

    publish_bezier_roto_anchors(video, *d, static_cast<int>(td.Width), static_cast<int>(td.Height));
    return true;
    SCOMP_FILTER_CATCH(true)
}

// 7. CompKit 4-Point Planar Tracker (GPU Pyramid LK + 8-DOF Homography IRLS)
FILTER_ITEM_SELECT::ITEM g_pt_mode_opts[] = {
    { L"CornerPin Perspective Warp", 0 },
    { L"Stabilize Tracked Plane",    1 },
    { L"Tracked Quad Overlay",       2 },
    { nullptr,                       0 }
};

FILTER_ITEM_SELECT g_pt_mode   = { L"Output Mode",    2,     g_pt_mode_opts     };
FILTER_ITEM_SELECT g_pt_border = { L"Border Mode",    0,     g_stab_border_opts };
FILTER_ITEM_CHECK  g_pt_reset  = { L"Reset Tracking", false                     };
FILTER_ITEM_DATA<PlanarTrackData> g_pt_data = { L"CompKitPlanarQuad" };
std::atomic<uint64_t> g_planar_quad_rev{ 0ULL };

void on_planar_reset_btn(EDIT_SECTION* , OBJECT_HANDLE , LPCWSTR , LPCWSTR ) {
    try {
        if (g_pt_data.value) {
            init_default_planar_quad(*g_pt_data.value);
            g_planar_quad_rev.fetch_add(1ULL, std::memory_order_relaxed);
        }
    } catch (...) {
    }
}
FILTER_ITEM_BUTTON g_pt_reset_btn = { L"Reset 4-Point Quad", &on_planar_reset_btn };

void* g_pt_items[] = {
    &g_pt_mode, &g_pt_border, &g_pt_reset, &g_pt_reset_btn, &g_pt_data, nullptr
};

void on_planar_anchor_drag(ANCHOR_SECTION* anchor) {
    try {
        if (!anchor || !g_pt_data.value) return;
        PlanarTrackData& q = *g_pt_data.value;
        if (!q.initialized) init_default_planar_quad(q);
        if (anchor->index >= 0 && anchor->index < 4) {
            const float fw = static_cast<float>((std::max)(q.last_w, 1));
            const float fh = static_cast<float>((std::max)(q.last_h, 1));
            q.corners[anchor->index][0] = clamp_f(anchor->x / fw, -1.5f, 1.5f);
            q.corners[anchor->index][1] = clamp_f(anchor->y / fh, -1.5f, 1.5f);
            g_planar_quad_rev.fetch_add(1ULL, std::memory_order_relaxed);
        }
    } catch (...) {
    }
}

bool proc_video_planar_track(FILTER_PROC_VIDEO* video) {
    SCOMP_FILTER_TRY
    if (!g_compkit_enabled.load(std::memory_order_relaxed)) return true;
    if (!video || !video->get_image_texture2d || !g_gpu_engine) return true;
    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return true;

    D3D11_TEXTURE2D_DESC td{};
    tex->GetDesc(&td);

    PlanarTrackData* q = g_pt_data.value ? g_pt_data.value : &g_pt_data.default_value;
    if (!q->initialized) init_default_planar_quad(*q);
    q->last_w = static_cast<int>(td.Width);
    q->last_h = static_cast<int>(td.Height);

    CompGpuCommand cmd{};
    cmd.op                   = CompOp::PlanarTrack;
    cmd.planar.output_mode   = clamp_i(g_pt_mode.value, 0, 2);
    cmd.planar.border_mode   = clamp_i(g_pt_border.value, 0, 2);
    cmd.planar.reset_track   = g_pt_reset.value;
    cmd.planar.quad_revision = g_planar_quad_rev.load(std::memory_order_relaxed);
    cmd.planar.quad          = *q;

    const int frame = video->object ? video->object->frame : 0;
    aul2box_bus::RenderScope render_scope(video, g_host_version.load(std::memory_order_relaxed));
    g_gpu_engine->execute_command(tex, derive_instance_key(video, 9ULL), frame, derive_fps(video), cmd);

    const DWORD ver = g_host_version.load(std::memory_order_relaxed);
    if (ver >= kVerAnchorHandle && video->anchor && video->anchor->set_anchor_move_point) {
        const float fw = static_cast<float>((std::max)(td.Width, 1u));
        const float fh = static_cast<float>((std::max)(td.Height, 1u));
        const PIXEL_RGBA col_q = PIXEL_RGBA::FROM_CODE(0x30F0FF);
        for (int i = 0; i < 4; ++i) {
            const float ax = q->corners[i][0] * fw;
            const float ay = q->corners[i][1] * fh;
            const float bx = q->corners[(i + 1) & 3][0] * fw;
            const float by = q->corners[(i + 1) & 3][1] * fh;
            video->anchor->set_anchor_move_point(i, ax, ay, 0.0f, 0, &on_planar_anchor_drag);
            if (video->anchor->set_anchor_line_color) {
                video->anchor->set_anchor_line_color(ax, ay, 0.0f, bx, by, 0.0f, 0, col_q);
            }
        }
    }
    return true;
    SCOMP_FILTER_CATCH(true)
}

// 8. CompKit Optical Flares
FILTER_ITEM_TRACK g_flare_lx    = { L"Light X (%)",       25.0,  -150.0, 150.0, 0.5  };
FILTER_ITEM_TRACK g_flare_ly    = { L"Light Y (%)",      -20.0,  -150.0, 150.0, 0.5  };
FILTER_ITEM_TRACK g_flare_int   = { L"Intensity",         1.25,   0.0,   12.0,  0.02 };
FILTER_ITEM_TRACK g_flare_scale = { L"Optical Scale",     1.00,   0.1,   4.0,   0.02 };
FILTER_ITEM_TRACK g_flare_disp  = { L"Chromatic Disp",    0.45,   0.0,   1.0,   0.01 };
FILTER_ITEM_TRACK g_flare_anamo = { L"Anamorphic Streak", 0.85,   0.0,   4.0,   0.02 };
FILTER_ITEM_TRACK g_flare_star  = { L"Iris Starburst",    0.90,   0.0,   4.0,   0.02 };
FILTER_ITEM_TRACK g_flare_blade = { L"Aperture Blades",   6.0,    4.0,   12.0,  1.0  };
FILTER_ITEM_TRACK g_flare_rot   = { L"Iris Rotation",     0.0,   -180.0, 180.0, 1.0  };
FILTER_ITEM_TRACK g_flare_ghost = { L"Aperture Ghosts",   1.00,   0.0,   4.0,   0.02 };
FILTER_ITEM_TRACK g_flare_hoop  = { L"Chromatic Hoop",    0.65,   0.0,   4.0,   0.02 };
FILTER_ITEM_TRACK g_flare_dirt  = { L"Sensor Lens Dirt",  0.55,   0.0,   3.0,   0.02 };
aul2box::RgbItem g_flare_tint  = { L"Light Tint",        0xFFE6C8                   };
FILTER_ITEM_CHECK g_flare_only  = { L"Flare Only",        false                      };

struct FlareAnchorState {
    int last_w = 1280;
    int last_h = 720;
};
FILTER_ITEM_DATA<FlareAnchorState> g_flare_anchor_data = { L"CompKitFlareState" };

void* g_flare_items[] = {
    &g_flare_lx, &g_flare_ly, &g_flare_int, &g_flare_scale, &g_flare_disp,
    &g_flare_anamo, &g_flare_star, &g_flare_blade, &g_flare_rot,
    &g_flare_ghost, &g_flare_hoop, &g_flare_dirt, &g_flare_tint, &g_flare_only,
    &g_flare_anchor_data, nullptr
};

void on_flare_anchor_drag(ANCHOR_SECTION* anchor) {
    try {
        if (!anchor || !anchor->set_filter_item_track_value) return;
        const FlareAnchorState* st = g_flare_anchor_data.value ? g_flare_anchor_data.value : &g_flare_anchor_data.default_value;
        const float fw = static_cast<float>((std::max)(st->last_w, 1));
        const float fh = static_cast<float>((std::max)(st->last_h, 1));
        const float lx_pct = clamp_f((anchor->x / fw) * 100.0f, -150.0f, 150.0f);
        const float ly_pct = clamp_f((anchor->y / fh) * 100.0f, -150.0f, 150.0f);
        anchor->set_filter_item_track_value(&g_flare_lx, 0, lx_pct);
        anchor->set_filter_item_track_value(&g_flare_ly, 0, ly_pct);
    } catch (...) {
    }
}

bool proc_video_optical_flares(FILTER_PROC_VIDEO* video) {
    SCOMP_FILTER_TRY
    if (!g_compkit_enabled.load(std::memory_order_relaxed)) return true;
    if (!video || !video->get_image_texture2d || !g_gpu_engine) return true;
    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return true;

    D3D11_TEXTURE2D_DESC td{};
    tex->GetDesc(&td);
    if (g_flare_anchor_data.value) {
        g_flare_anchor_data.value->last_w = static_cast<int>(td.Width);
        g_flare_anchor_data.value->last_h = static_cast<int>(td.Height);
    }

    CompGpuCommand cmd{};
    cmd.op                = CompOp::OpticalFlares;
    cmd.flare.light_x     = safe_finite_f(g_flare_lx.value, 25.0f) * 0.01f;
    cmd.flare.light_y     = safe_finite_f(g_flare_ly.value, -20.0f) * 0.01f;
    cmd.flare.intensity   = safe_finite_f(g_flare_int.value, 1.25f);
    cmd.flare.scale       = safe_finite_f(g_flare_scale.value, 1.0f);
    cmd.flare.chroma_disp = safe_finite_f(g_flare_disp.value, 0.45f);
    cmd.flare.anamorphic  = safe_finite_f(g_flare_anamo.value, 0.85f);
    cmd.flare.starburst   = safe_finite_f(g_flare_star.value, 0.90f);
    cmd.flare.blades      = static_cast<int>(std::llround(safe_finite(g_flare_blade.value, 6.0)));
    cmd.flare.blade_rot   = safe_finite_f(g_flare_rot.value, 0.0f);
    cmd.flare.ghost_str   = safe_finite_f(g_flare_ghost.value, 1.0f);
    cmd.flare.hoop_str    = safe_finite_f(g_flare_hoop.value, 0.65f);
    cmd.flare.dirt_str    = safe_finite_f(g_flare_dirt.value, 0.55f);
    cmd.flare.tint_r      = static_cast<float>(g_flare_tint.value.r) / 255.0f;
    cmd.flare.tint_g      = static_cast<float>(g_flare_tint.value.g) / 255.0f;
    cmd.flare.tint_b      = static_cast<float>(g_flare_tint.value.b) / 255.0f;
    cmd.flare.flare_only  = g_flare_only.value;

    const int frame = video->object ? video->object->frame : 0;
    aul2box_bus::RenderScope render_scope(video, g_host_version.load(std::memory_order_relaxed));
    g_gpu_engine->execute_command(tex, derive_instance_key(video, 7ULL), frame, derive_fps(video), cmd);

    const DWORD ver = g_host_version.load(std::memory_order_relaxed);
    if (ver >= kVerAnchorHandle && video->anchor && video->anchor->set_anchor_move_point) {
        const float lx = cmd.flare.light_x * static_cast<float>(td.Width);
        const float ly = cmd.flare.light_y * static_cast<float>(td.Height);
        video->anchor->set_anchor_move_point(0, lx, ly, 0.0f, 0, &on_flare_anchor_drag);
        if (video->anchor->set_anchor_line_color) {
            video->anchor->set_anchor_line_color(lx, ly, 0.0f, -lx, -ly, 0.0f, 0, PIXEL_RGBA::FROM_CODE(0xFFD866));
        }
    }
    return true;
    SCOMP_FILTER_CATCH(true)
}

// 9. CompKit Z-Defocus (Multi-Layer Depth-Peel Bokeh + Cat's-Eye Optical Vignetting)
FILTER_ITEM_SELECT::ITEM g_zdef_src_opts[] = {
    { L"Auto (Mesh3D / SmartFX / Radial)", 0 },
    { L"Mesh3D Shared Depth",             1 },
    { L"SmartFX Shared Depth",             2 },
    { L"Luminance Depth",                 3 },
    { L"Radial Focus Depth",              4 },
    { nullptr,                            0 }
};

FILTER_ITEM_SELECT::ITEM g_zdef_viz_opts[] = {
    { L"Final Z-Defocus",    0 },
    { L"Depth Map",          1 },
    { L"Signed CoC Heatmap", 2 },
    { nullptr,               0 }
};

FILTER_ITEM_SELECT g_zdef_src    = { L"Depth Source",       0,     g_zdef_src_opts };
FILTER_ITEM_CHECK  g_zdef_inv    = { L"Invert Depth",       false                  };
FILTER_ITEM_TRACK  g_zdef_focal  = { L"Focal Depth",        0.25,  0.0,  1.0,  0.005 };
FILTER_ITEM_TRACK  g_zdef_apert  = { L"Aperture",           2.00,  0.1,  8.0,  0.02  };
FILTER_ITEM_TRACK  g_zdef_maxcoc = { L"Max CoC (px)",       18.0,  1.0,  48.0, 0.5   };
FILTER_ITEM_TRACK  g_zdef_blades = { L"Iris Blades",        6.0,   0.0,  12.0, 1.0   };
FILTER_ITEM_TRACK  g_zdef_rot    = { L"Iris Rotation",      0.0,  -180.0,180.0,1.0   };
FILTER_ITEM_TRACK  g_zdef_hboost = { L"Bokeh Boost",        0.85,  0.0,  4.0,  0.05  };
FILTER_ITEM_TRACK  g_zdef_cat    = { L"Cat's-Eye Vignette", 0.00,  0.0,  2.5,  0.02  };
FILTER_ITEM_TRACK  g_zdef_barrel = { L"Lens Barrel Ratio",  1.05,  0.75, 1.60, 0.01  };
FILTER_ITEM_TRACK  g_zdef_dscale = { L"3D Depth Pivot",     5.0,   0.5,  50.0, 0.1   };
FILTER_ITEM_SELECT g_zdef_viz    = { L"Output View",        0,     g_zdef_viz_opts   };

void* g_zdef_items[] = {
    &g_zdef_src, &g_zdef_inv, &g_zdef_focal, &g_zdef_apert, &g_zdef_maxcoc,
    &g_zdef_blades, &g_zdef_rot, &g_zdef_hboost, &g_zdef_cat, &g_zdef_barrel,
    &g_zdef_dscale, &g_zdef_viz, nullptr
};

bool proc_video_z_defocus(FILTER_PROC_VIDEO* video) {
    SCOMP_FILTER_TRY
    if (!g_compkit_enabled.load(std::memory_order_relaxed)) return true;
    if (!video || !video->get_image_texture2d || !g_gpu_engine) return true;
    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) return true;

    CompGpuCommand cmd{};
    cmd.op                        = CompOp::ZDefocus;
    cmd.zdefocus.depth_source     = clamp_i(g_zdef_src.value, 0, 4);
    cmd.zdefocus.invert_depth     = g_zdef_inv.value;
    cmd.zdefocus.focal_depth      = safe_finite_f(g_zdef_focal.value, 0.25f);
    cmd.zdefocus.aperture         = safe_finite_f(g_zdef_apert.value, 2.0f);
    cmd.zdefocus.max_coc          = safe_finite_f(g_zdef_maxcoc.value, 18.0f);
    cmd.zdefocus.blades           = static_cast<int>(std::llround(safe_finite(g_zdef_blades.value, 6.0)));
    cmd.zdefocus.blade_rot        = safe_finite_f(g_zdef_rot.value, 0.0f);
    cmd.zdefocus.highlight_boost  = safe_finite_f(g_zdef_hboost.value, 0.85f);
    cmd.zdefocus.catseye_strength = safe_finite_f(g_zdef_cat.value, 0.0f);
    cmd.zdefocus.barrel_ratio     = safe_finite_f(g_zdef_barrel.value, 1.05f);
    cmd.zdefocus.depth_scale      = safe_finite_f(g_zdef_dscale.value, 5.0f);
    cmd.zdefocus.viz_mode         = clamp_i(g_zdef_viz.value, 0, 2);

    const int frame = video->object ? video->object->frame : 0;
    aul2box_bus::RenderScope render_scope(video, g_host_version.load(std::memory_order_relaxed));
    g_gpu_engine->execute_command(tex, derive_instance_key(video, 8ULL), frame, derive_fps(video), cmd);
    return true;
    SCOMP_FILTER_CATCH(true)
}

// 10. CompKit::Dispatch (Hidden Script Bridge)
FILTER_ITEM_TRACK  g_disp_token     = { L"token",     0.0, 0.0, 2147483647.0, 1.0 };
FILTER_ITEM_STRING g_disp_token_str = { L"token_str", L"" };
void* g_disp_items[] = { &g_disp_token, &g_disp_token_str, nullptr };

int32_t parse_dispatch_token() noexcept {
    if (g_disp_token_str.value && g_disp_token_str.value[0] != L'\0') {
        uint32_t token = 0;
        int64_t  owner = 0;
        if (aul2box::read_final_owner(g_disp_token_str.value, token, owner)) {
            return static_cast<int32_t>(token);
        }
        wchar_t* endp = nullptr;
        long long parsed = std::wcstoll(g_disp_token_str.value, &endp, 0);
        if (endp != g_disp_token_str.value && *endp == L'\0' && parsed > 0 && parsed <= 0x7FFFFFFFLL) {
            return static_cast<int32_t>(parsed);
        }
        // A malformed non-empty token string must never consume a stale numeric track token.
        return 0;
    }
    double v = safe_finite(g_disp_token.value, 0.0);
    if (v >= 1.0 && v <= 2147483647.0) {
        return static_cast<int32_t>(std::llround(v));
    }
    return 0;
}

bool proc_video_dispatch(FILTER_PROC_VIDEO* video) {
    SCOMP_FILTER_TRY
    int32_t tok = parse_dispatch_token();
    if (tok <= 0) return true;
    aul2_dispatch::Receipt receipt(tok);

    if (!video || !video->get_image_texture2d || !g_cmd_queue || !g_gpu_engine) {
        receipt.status = aul2_dispatch::unavailable;
        return true;
    }

    if (!g_compkit_enabled.load(std::memory_order_relaxed)) {
        CompGpuCommand discarded{};
        g_cmd_queue->consume(tok, discarded);
        receipt.status = aul2_dispatch::unavailable;
        return true;
    }

    CompGpuCommand cmd{};
    if (!g_cmd_queue->consume(tok, cmd)) {
        // Expired / overflowed / already-consumed token: mark receipt unavailable cleanly
        // so Lua fallback runs reliably and an old token can never consume a newer command.
        receipt.status = aul2_dispatch::unavailable;
        return true;
    }

    ID3D11Texture2D* tex = video->get_image_texture2d();
    if (!tex) {
        receipt.status = aul2_dispatch::unavailable;
        return true;
    }

    const int frame = video->object ? video->object->frame : 0;
    const uint64_t inst_key = derive_instance_key(video, 0x10ULL + static_cast<uint64_t>(cmd.op));
    receipt.status = aul2_dispatch::failed;
    aul2box_bus::RenderScope render_scope(video, g_host_version.load(std::memory_order_relaxed));
    if (cmd.op == CompOp::FlowRetimeMosh) bind_mosh_source(video, cmd.retime);
    receipt.complete(g_gpu_engine->execute_command(tex, inst_key, frame, derive_fps(video), cmd));
    return true;
    SCOMP_FILTER_CATCH(true)
}

} // namespace

FILTER_PLUGIN_TABLE g_filter_rsmb = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER,
    L"CompKit RSMB Motion Blur",
    L"GfxCore",
    L"CompKit McGuire 2012 Multi-Scale TileMax + NeighborMax Optical-Flow RSMB Motion Blur v1.0.0",
    g_rsmb_items,
    &proc_video_rsmb,
    nullptr,
    &proc_create_instance,
    &proc_destroy_instance
};

FILTER_PLUGIN_TABLE g_filter_retime_mosh = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER,
    L"CompKit Flow Retime & Datamosh",
    L"GfxCore",
    L"CompKit True Bidirectional Optical-Flow Occlusion-Aware Retime & Velocity Datamosh v1.0.0",
    g_retime_items,
    &proc_video_retime_mosh,
    nullptr,
    &proc_create_instance,
    &proc_destroy_instance
};

FILTER_PLUGIN_TABLE g_filter_svgf = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER,
    L"CompKit Temporal Denoise & Deflicker",
    L"GfxCore",
    L"CompKit Motion-Compensated SVGF Temporal Denoise & Zero-Stall Async Deflicker v1.0.0",
    g_svgf_items,
    &proc_video_svgf,
    nullptr,
    &proc_create_instance,
    &proc_destroy_instance
};

FILTER_PLUGIN_TABLE g_filter_stabilizer = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER,
    L"CompKit Planar Stabilizer",
    L"GfxCore",
    L"CompKit Zero-Stall Triple-Buffered Async 6-DOF Affine/Homography + One-Euro Stabilizer v1.0.0",
    g_stab_items,
    &proc_video_stabilizer,
    nullptr,
    &proc_create_instance,
    &proc_destroy_instance
};

FILTER_PLUGIN_TABLE g_filter_ibk = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER,
    L"CompKit IBK Pro Chroma Keyer",
    L"GfxCore",
    L"CompKit Auto Clean-Plate IBK Keyer w/ Oklab Despill, Edge-Extend & Separable Gaussian Light-Wrap v1.0.0",
    g_ibk_items,
    &proc_video_ibk,
    nullptr,
    &proc_create_instance,
    &proc_destroy_instance
};

FILTER_PLUGIN_TABLE g_filter_bezier_roto = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER,
    L"CompKit Bezier Roto Mask",
    L"GfxCore",
    L"CompKit 8-Shape Multi-Spline Cubic Bezier Roto w/ Boolean Ops, Per-Edge Feather & Planar Track Link v1.0.0",
    g_roto_items,
    &proc_video_bezier_roto,
    nullptr,
    &proc_create_instance,
    &proc_destroy_instance
};

FILTER_PLUGIN_TABLE g_filter_planar_track = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER,
    L"CompKit 4-Point Planar Tracker",
    L"GfxCore",
    L"CompKit GPU Pyramid LK + Cauchy IRLS 8-DOF Homography 4-Point Perspective Planar Tracker v1.0.0",
    g_pt_items,
    &proc_video_planar_track,
    nullptr,
    &proc_create_instance,
    &proc_destroy_instance
};

FILTER_PLUGIN_TABLE g_filter_optical_flares = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER,
    L"CompKit Optical Flares",
    L"GfxCore",
    L"CompKit Physically-Based Multi-Element HDR Optical Flares w/ Lens Dirt v1.0.0",
    g_flare_items,
    &proc_video_optical_flares,
    nullptr, nullptr, nullptr
};

FILTER_PLUGIN_TABLE g_filter_z_defocus = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER,
    L"CompKit Z-Defocus",
    L"GfxCore",
    L"CompKit Multi-Layer Depth-Peel Polygonal CoC Z-Defocus w/ Tile Dilation & Cat's-Eye Vignetting v1.0.0",
    g_zdef_items,
    &proc_video_z_defocus,
    nullptr, nullptr, nullptr
};

FILTER_PLUGIN_TABLE g_filter_dispatch = {
    FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER,
    L"CompKit::Dispatch",
    L"GfxCore",
    L"CompKit Zero-Copy HDR Temporal & Compositing Script Bridge v1.0.0",
    g_disp_items,
    &proc_video_dispatch,
    nullptr, nullptr, nullptr
};

} // namespace scomp
