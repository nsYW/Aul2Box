// CompKit.aux2 - True Bidirectional Optical-Flow Frame Synthesis (Twixtor-Grade Retime) & Datamosh (cs_5_0)
// Mode 0: Symmetric bidirectional optical-flow warping with 2-step midpoint flow refinement +
//         occlusion-aware forward/backward consistency weights (vis0 / vis1)
// Mode 1: Continuous motion feedback. Mode 2: block tear. Internal mode 3: block search.

#include "compkit_common.hlsli"

cbuffer CBFlowRetimeMosh : register(b0) {
    uint  g_width;
    uint  g_height;
    uint  g_mode;
    float g_blend_t;
    float g_advect_scale;
    float g_refresh_rate;
    float g_block_size;
    float g_motion_thresh;
    uint  g_has_prev;
    uint  g_has_bidir;
    float g_pad1;
    int g_profile;
    float2 g_pan, g_center;
    float2 g_basis;
    float g_mix, g_amplitude;
    float g_phase, g_cycles, g_zoom, g_seed;
    uint g_slot, g_used, g_capacity, g_hold;
    uint g_codec_tear;
    float g_scatter_density;
    float g_block_vary;
    float g_dir_bias;
    float g_dir_cos;
    float g_dir_sin;
    float g_motion_mix;
    float g_match_block;
};

Texture2D<float4>   g_curr_color : register(t0);
Texture2D<float4>   g_prev_color : register(t1);
Texture2D<float2>   g_flow_1to0  : register(t2); // curr -> prev: prev(p - v_1to0) ~= curr(p)
Texture2D<float>    g_conf_1to0  : register(t3);
Texture2D<float2>   g_flow_0to1  : register(t4); // prev -> curr: curr(p - v_0to1) ~= prev(p)
Texture2D<float>    g_conf_0to1  : register(t5);
Texture2D<float4>   g_aux        : register(t6); // Original predecessor (flow) or macroblock predictions
Texture2DArray<float2> g_past : register(t7);
RWTexture2DArray<float2> g_record : register(u2);
SamplerState        g_samp_lin   : register(s0);

RWTexture2D<float4> g_dst_color  : register(u0);
RWTexture2D<float4> g_history    : register(u1);

void emit_mosh(uint2 pixel, float4 color, float4 current) {
    color = au2_sanitize_hdr_color(color);
    if (color.a < 1e-5 && current.a > 0) color = current;
    g_dst_color[pixel] = lerp(current, color, saturate(g_mix));
    g_history[pixel] = color;
}

float in_bounds_mask(float2 uv) {
    return step(0.0, uv.x) * step(uv.x, 1.0) * step(0.0, uv.y) * step(uv.y, 1.0);
}

// Match sparse perceptual RGB patches once per macroblock. P-frame vectors
// deliberately remain integer-valued and independent across block boundaries.
float3 block_rgb(float4 c) {
    float3 rgb = au2_sanitize_hdr_color(c).rgb;
    return rgb / (1.0 + rgb);
}

float3 mosh_rgb_to_ycbcr(float3 rgb) {
    float y  = dot(rgb, float3(0.2126, 0.7152, 0.0722));
    float cb = (rgb.b - y) * 0.538909;
    float cr = (rgb.r - y) * 0.635001;
    return float3(y, cb, cr);
}

float3 mosh_ycbcr_to_rgb(float3 ycc) {
    float r = ycc.x + ycc.z * 1.5748;
    float b = ycc.x + ycc.y * 1.8556;
    float g = ycc.x - ycc.y * 0.187324 - ycc.z * 0.468124;
    return max(float3(r, g, b), 0.0);
}

float hash_block(uint2 p, uint epoch) {
    uint x = p.x * 0x8da6b343u ^ p.y * 0xd8163841u ^ epoch * 0xcb1ab31fu;
    x ^= x >> 16u; x *= 0x7feb352du; x ^= x >> 15u; x *= 0x846ca68bu;
    return float(x ^ (x >> 16u)) * (1.0 / 4294967296.0);
}

float eval_block_sad(int2 v, float3 src[16], int2 pts[16], int2 high) {
    float sad = 0.0008 * length(float2(v));
    [unroll] for (uint j = 0u; j < 16u; ++j) {
        float3 d = abs(src[j] - block_rgb(g_prev_color.Load(int3(clamp(pts[j] + v, int2(0, 0), high), 0))));
        sad += dot(d, float3(0.30, 0.50, 0.20));
    }
    return sad;
}

float4 match_block(uint2 tile, uint usize) {
    int2 high = int2(g_width, g_height) - 1;
    uint2 base_px = tile * usize;
    float3 src[16];
    int2 pts[16];
    [unroll] for (uint i = 0u; i < 16u; ++i) {
        uint2 sub_off = ((uint2(i & 3u, i >> 2u) * 2u + 1u) * usize) >> 3u;
        pts[i] = min(high, int2(base_px + sub_off));
        src[i] = block_rgb(g_curr_color.Load(int3(pts[i], 0)));
    }

    // Seed multi-scale block search with coarse optical flow (curr -> prev, sign flipped)
    // so fast rotation, zoom, and large pans lock onto true macroblock motion vectors.
    float2 dims = max(float2((float)g_width, (float)g_height), float2(1.0, 1.0));
    float2 inv_dim = 1.0 / dims;
    float2 flow_sum = float2(0.0, 0.0);
    float  conf_sum = 0.0;
    float  conf_raw = 0.0;
    if (g_has_bidir != 0u) {
        [unroll] for (uint q = 0u; q < 4u; ++q) {
            uint2 q_off = ((uint2(q & 1u, q >> 1u) * 2u + 1u) * usize) >> 2u;
            float2 uv = (float2(min(high, int2(base_px + q_off))) + 0.5) * inv_dim;
            float2 fv = au2_sanitize_vec2(g_flow_1to0.SampleLevel(g_samp_lin, uv, 0.0));
            float  cf = saturate(au2_sanitize_scalar(g_conf_1to0.SampleLevel(g_samp_lin, uv, 0.0)));
            float  wt = cf + 0.05;
            flow_sum += fv * wt;
            conf_sum += wt;
            conf_raw += cf;
        }
    }
    float2 flow_avg = (conf_sum > 1e-4) ? (flow_sum / conf_sum) : float2(0.0, 0.0);
    float  flow_conf = conf_raw * 0.25;
    int    max_mv = max(256, int(max(g_width, g_height) >> 1u));
    int2   seed_v = clamp(int2(round(-flow_avg)), int2(-max_mv, -max_mv), int2(max_mv, max_mv));

    float zero = eval_block_sad(int2(0, 0), src, pts, high);
    int2  best = int2(0, 0);
    float cost = zero;
    if (g_has_bidir != 0u && (seed_v.x != 0 || seed_v.y != 0)) {
        float seed_cost = eval_block_sad(seed_v, src, pts, high);
        if (seed_cost < cost) {
            best = seed_v;
            cost = seed_cost;
        }
    }

    // Wider multi-scale coarse-to-fine search: stepPx = 32, 16, 8, 4, 2, 1 (+/-63 px around seed)
    if (zero >= 0.002) {
        [loop] for (uint stepPx = 32u; stepPx >= 1u; stepPx >>= 1u) {
            int2 center = best;
            int  istep  = int(stepPx);
            [loop] for (uint k = 0u; k < 9u; ++k) {
                if (k == 4u) continue;
                int2 dv = int2(int(k % 3u) - 1, int(k / 3u) - 1) * istep;
                int2 v  = clamp(center + dv, int2(-max_mv, -max_mv), int2(max_mv, max_mv));
                float sad = eval_block_sad(v, src, pts, high);
                if (sad < cost) {
                    best = v;
                    cost = sad;
                }
            }
        }
    }

    float2 v = float2(best);
    float  mismatch = smoothstep(0.15, 1.35, cost);
    float  reliability = 1.0;

    // On scene cuts (high absolute SAD or poor reduction vs zero), do NOT inject
    // synthetic random tiled jumps. Use coherent flow if confident, otherwise mark
    // reliability=0 so Mode 2 propagates smooth neighbor vectors or cleanly holds
    // the prior accumulated canvas for authentic I-frame-drop bloom/melt across cuts.
    bool is_cut = (cost > 0.95) || (cost > 0.65 && (zero - cost) < 0.50 * zero);
    if (is_cut) {
        if (g_has_bidir != 0u && flow_conf > 0.25 && length(flow_avg) >= g_motion_thresh) {
            v = float2(seed_v);
            reliability = 0.65;
        } else {
            v = float2(0.0, 0.0);
            reliability = 0.0;
        }
    }
    if (length(v) < g_motion_thresh) {
        v = float2(0.0, 0.0);
    }
    return float4(v, mismatch, reliability);
}

// Motion field processing. All offsets are forward motion in receiver pixels.
static const float TAU_MOSH = 6.28318530718;

float2 gated(float2 v) {
    v = au2_sanitize_vec2(v);
    return v * smoothstep(g_motion_thresh, g_motion_thresh+.35, length(v));
}

float2 flow_at(float2 uv) {
    return gated(g_flow_1to0.SampleLevel(g_samp_lin,uv,0));
}

// Adaptive 3-tier quadtree block selection (2x macro / 1x base / 0.5x micro shards).
void select_quadtree_tile(uint2 pix, uint base_sz, float vary, uint epoch, out uint2 tile, out uint sz) {
    uint coarse_sz = min(512u, base_sz * 2u);
    uint fine_sz   = max(4u, base_sz >> 1u);
    uint2 ct = pix / coarse_sz;
    float hc = hash_block(ct + uint2(13u, 37u), epoch);
    if (vary > 0.01 && hc < vary * 0.36) {
        tile = ct;
        sz   = coarse_sz;
    } else {
        uint2 bt = pix / base_sz;
        float hb = hash_block(bt + uint2(59u, 83u), epoch);
        if (vary > 0.01 && hb < vary * 0.44) {
            tile = pix / fine_sz;
            sz   = fine_sz;
        } else {
            tile = bt;
            sz   = base_sz;
        }
    }
}

float2 bias_direction(float2 r, float2 p, float2 dir_vec, float bias) {
    if (bias >= 0.0) {
        float mag = 0.35 + 0.95 * abs(r.x);
        float2 perp = float2(-dir_vec.y, dir_vec.x);
        float2 guided = dir_vec * mag + perp * (r.y * (1.0 - bias) * 0.65);
        return lerp(r, guided, bias);
    }
    float2 rad = p - g_center;
    float rlen = length(rad);
    float2 rdir = (rlen > 1e-4) ? (rad / rlen) : dir_vec;
    float mag = 0.40 + 0.85 * abs(r.x);
    return lerp(r, rdir * mag, -bias);
}

// Random Block & Scatter family:
//   12: Multi-scale quadtree scattered tiles
//   13: Variable-length horizontal scan runs
//   14: Variable-width column drops / vertical melt
//   15: Burst clusters (grouped macro islands)
//   76: Motion-triggered block scatter (launches along real motion)
//   77: Crawling / drifting blocks (smooth temporal momentum)
//   78: Pairwise block shuffle / spatial swap
//   79: Wavefront cascade tear (directional shockwave front)
float2 scatter_block(float2 p, float2 inv_dim, out uint2 active_tile, out uint active_sz, out float is_active) {
    uint  base_sz = max(4u, uint(g_block_size));
    uint  hold    = max(g_hold, 1u);
    uint  frame_u = uint(g_pad1);
    uint  epoch   = frame_u / hold + 65537u * uint(g_seed);
    uint2 pix     = uint2(max(p, float2(0.0, 0.0)));
    float vary    = saturate(g_block_vary);
    float density = saturate(g_scatter_density);
    float2 dir_vec = float2(g_dir_cos, g_dir_sin);

    active_tile = pix / base_sz;
    active_sz   = base_sz;
    is_active   = 0.0;
    float2 out_v = float2(0.0, 0.0);

    if (g_profile == 13) {
        // Variable-length horizontal scan runs
        uint row_sz = base_sz;
        uint row_id = pix.y / row_sz;
        float hr = hash_block(uint2(row_id, 19u), epoch);
        uint run_mult = (vary > 0.01) ? (2u + uint(floor(hr * (1.0 + vary * 14.0)))) : 8u;
        uint run_w = max(base_sz, base_sz * run_mult);
        active_tile = uint2(pix.x / run_w, row_id);
        active_sz   = row_sz;
        if (hash_block(active_tile + uint2(101u, 7u), epoch) <= density) {
            float2 r = 2.0 * float2(hash_block(active_tile, epoch), hash_block(active_tile.yx + 71u, epoch + 5u)) - 1.0;
            float sign_x = (g_dir_bias > 0.05) ? ((dir_vec.x >= 0.0) ? 1.0 : -1.0) : ((r.x >= 0.0) ? 1.0 : -1.0);
            float vx = lerp(r.x, sign_x * (0.45 + 0.85 * abs(r.x)), saturate(abs(g_dir_bias)));
            float vy = r.y * vary * 0.12;
            is_active = 1.0;
            out_v = g_amplitude * float2(vx, vy);
            if (g_motion_mix > 0.001) {
                float2 buv = saturate((float2(active_tile) * float2(float(run_w), float(row_sz)) + 0.5 * float2(float(run_w), float(row_sz))) * inv_dim);
                float fmag = length(au2_sanitize_vec2(g_flow_1to0.SampleLevel(g_samp_lin, buv, 0.0)));
                out_v *= lerp(1.0, smoothstep(g_motion_thresh, g_motion_thresh + 1.5, fmag), g_motion_mix);
            }
        }
    } else if (g_profile == 14) {
        // Variable-width vertical column drops / pixel melt
        uint col_id = pix.x / base_sz;
        float hc = hash_block(uint2(col_id, 43u), epoch);
        uint run_mult = (vary > 0.01) ? (2u + uint(floor(hc * (1.0 + vary * 10.0)))) : 6u;
        uint seg_h = max(base_sz, base_sz * run_mult);
        active_tile = uint2(col_id, pix.y / seg_h);
        active_sz   = base_sz;
        if (hash_block(active_tile + uint2(131u, 11u), epoch) <= density) {
            float2 r = 2.0 * float2(hash_block(active_tile, epoch), hash_block(active_tile.yx + 71u, epoch + 5u)) - 1.0;
            float drop_dir = (abs(g_dir_bias) > 0.05) ? ((dir_vec.y >= 0.0) ? 1.0 : -1.0) : 1.0;
            float vy = lerp(r.y, drop_dir * (0.40 + 0.90 * abs(r.y)), 0.55 + 0.45 * saturate(abs(g_dir_bias)));
            float vx = r.x * vary * 0.10;
            is_active = 1.0;
            out_v = g_amplitude * float2(vx, vy);
            if (g_motion_mix > 0.001) {
                float2 buv = saturate((float2(active_tile) * float2(float(base_sz), float(seg_h)) + 0.5 * float2(float(base_sz), float(seg_h))) * inv_dim);
                float fmag = length(au2_sanitize_vec2(g_flow_1to0.SampleLevel(g_samp_lin, buv, 0.0)));
                out_v *= lerp(1.0, smoothstep(g_motion_thresh, g_motion_thresh + 1.5, fmag), g_motion_mix);
            }
        }
    } else {
        select_quadtree_tile(pix, base_sz, vary, epoch, active_tile, active_sz);
        float2 block_center = (float2(active_tile) + 0.5) * float(active_sz);
        float2 block_uv     = saturate(block_center * inv_dim);

        if (g_profile == 15) {
            // Clustered macro islands that burst together
            uint2 cluster = pix / max(base_sz * 3u, 16u);
            float burst = hash_block(cluster + uint2(17u, 29u), epoch + 11u);
            if (burst <= density) {
                float2 cr = 2.0 * float2(hash_block(cluster, epoch), hash_block(cluster.yx + 53u, epoch + 3u)) - 1.0;
                float2 tr = 2.0 * float2(hash_block(active_tile, epoch), hash_block(active_tile.yx + 71u, epoch + 5u)) - 1.0;
                float2 r = bias_direction(lerp(cr, tr, 0.45), block_center, dir_vec, g_dir_bias);
                is_active = 1.0;
                out_v = g_amplitude * (0.65 + 0.85 * (1.0 - burst / max(density, 0.02))) * r;
                if (g_motion_mix > 0.001) {
                    float fmag = length(au2_sanitize_vec2(g_flow_1to0.SampleLevel(g_samp_lin, block_uv, 0.0)));
                    out_v *= lerp(1.0, smoothstep(g_motion_thresh, g_motion_thresh + 1.5, fmag), g_motion_mix);
                }
            }
        } else if (g_profile == 76) {
            // Motion-triggered multi-scale block scatter: real movement launches tiles
            float2 fv = au2_sanitize_vec2(g_flow_1to0.SampleLevel(g_samp_lin, block_uv, 0.0));
            float flen = length(fv);
            float gate = smoothstep(g_motion_thresh, g_motion_thresh + 1.25, flen);
            if (gate > 0.001 && hash_block(active_tile + uint2(211u, 17u), epoch) <= density) {
                float2 fdir = (flen > 1e-4) ? (fv / flen) : dir_vec;
                float2 r = 2.0 * float2(hash_block(active_tile, epoch), hash_block(active_tile.yx + 71u, epoch + 5u)) - 1.0;
                float2 spray = bias_direction(r, block_center, fdir, max(0.35, g_dir_bias));
                is_active = gate;
                out_v = gate * (fv + g_amplitude * spray);
            }
        } else if (g_profile == 77) {
            // Crawling / drifting blocks with smooth temporal velocity evolution
            if (hash_block(active_tile + uint2(313u, 41u), 65537u * uint(g_seed)) <= density) {
                float frac_t = float(frame_u % hold) / float(hold);
                float s_t = frac_t * frac_t * (3.0 - 2.0 * frac_t);
                float a0 = TAU_MOSH * hash_block(active_tile, epoch);
                float a1 = TAU_MOSH * hash_block(active_tile, epoch + 1u);
                float2 v0 = float2(cos(a0), sin(a0));
                float2 v1 = float2(cos(a1), sin(a1));
                float2 r  = bias_direction(lerp(v0, v1, s_t), block_center, dir_vec, g_dir_bias);
                is_active = 1.0;
                out_v = g_amplitude * r;
                if (g_motion_mix > 0.001) {
                    float fmag = length(au2_sanitize_vec2(g_flow_1to0.SampleLevel(g_samp_lin, block_uv, 0.0)));
                    out_v *= lerp(1.0, smoothstep(g_motion_thresh, g_motion_thresh + 1.5, fmag), g_motion_mix);
                }
            }
        } else if (g_profile == 78) {
            // Deterministic pairwise block shuffle / spatial swap
            if (g_amplitude > 1e-4) {
                uint span = max(1u, uint(round(clamp(g_amplitude / float(active_sz), 1.0, 12.0))));
                uint axis_h = (hash_block(uint2(epoch & 255u, active_sz), epoch + 7u) > 0.5) ? 1u : 0u;
                uint2 pair_id = active_tile;
                int sign_dir = -1;
                bool pair_complete = false;
                uint pair_px = 2u * span * active_sz;
                if (axis_h == 0u) {
                    uint block_pair = active_tile.x / (2u * span);
                    uint local_x = active_tile.x % (2u * span);
                    pair_id = uint2(block_pair, active_tile.y);
                    // history_position samples q = p - g_advect_scale * out_v:
                    // first half (local_x < span) samples partner at +span (negative out_v),
                    // second half (local_x >= span) samples partner at -span (positive out_v).
                    sign_dir = (local_x < span) ? -1 : 1;
                    pair_complete = ((block_pair + 1u) * pair_px <= g_width);
                } else {
                    uint block_pair = active_tile.y / (2u * span);
                    uint local_y = active_tile.y % (2u * span);
                    pair_id = uint2(active_tile.x, block_pair);
                    sign_dir = (local_y < span) ? -1 : 1;
                    pair_complete = ((block_pair + 1u) * pair_px <= g_height);
                }
                if (pair_complete && hash_block(pair_id + uint2(173u, 89u), epoch) <= density) {
                    is_active = 1.0;
                    float shift = float(sign_dir) * float(span * active_sz);
                    out_v = (axis_h == 0u) ? float2(shift, 0.0) : float2(0.0, shift);
                }
            }
        } else if (g_profile == 79) {
            // Wavefront cascade tear along dir_vec
            float proj = dot(block_uv - 0.5, dir_vec);
            float dist_w = abs(frac(proj - g_phase + 0.5) - 0.5);
            float band = 1.0 - smoothstep(0.03, 0.22 + 0.18 * density, dist_w);
            if (band > 0.001 && hash_block(active_tile + uint2(277u, 53u), epoch) <= max(density, 0.25)) {
                float2 r = 2.0 * float2(hash_block(active_tile, epoch), hash_block(active_tile.yx + 71u, epoch + 5u)) - 1.0;
                r = bias_direction(r, block_center, dir_vec, max(0.25, g_dir_bias));
                is_active = band;
                out_v = g_amplitude * band * r;
            }
        } else if (hash_block(active_tile + uint2(313u, 29u), epoch) <= density) {
            // Default profile 12: Multi-scale quadtree scattered tiles
            float2 r = 2.0 * float2(hash_block(active_tile, epoch), hash_block(active_tile.yx + 71u, epoch + 5u)) - 1.0;
            r = bias_direction(r, block_center, dir_vec, g_dir_bias);
            is_active = 1.0;
            out_v = g_amplitude * r;
            if (g_motion_mix > 0.001) {
                float fmag = length(au2_sanitize_vec2(g_flow_1to0.SampleLevel(g_samp_lin, block_uv, 0.0)));
                out_v *= lerp(1.0, smoothstep(g_motion_thresh, g_motion_thresh + 1.5, fmag), g_motion_mix);
            }
        }
    }
    return out_v;
}

// 16..27: weight vector components by position, optionally suppress the other axis.
float2 spatial_flow(float2 v, float2 uv) {
    int id = g_profile - 16;
    if (id < 8) {
        float2 w = (id >= 4) ? 1-uv : uv;
        float keep = (id & 1) ? 0 : 1;
        return v * ((id & 2) ? float2(keep,w.y) : float2(w.x,keep));
    }
    return v * float2((id==9 || id==11) ? 1-uv.x : uv.x,
                      (id==9 || id==10) ? 1-uv.y : uv.y);
}

float2 average_flow(float2 v, float2 uv, float2 inv_dim) {
    if (g_profile == 28) return .5*(v.x+v.y).xx;
    if (g_profile>=33 && g_profile<=36) {
        int count = g_profile-32;
        float2 diff = g_block_size*inv_dim;
        float2 total = v+flow_at(uv-float2(diff.x,0));
        if (count>=2) total+=flow_at(uv+float2(diff.x,0));
        if (count>=3) total+=flow_at(uv-float2(0,diff.y));
        if (count>=4) total+=flow_at(uv+float2(0,diff.y));
        return total/(count+1);
    }
    if (g_used == 0) return v;
    float2 sum = 0;
    [loop] for (uint i=1; i<=g_used; ++i) {
        uint layer = (g_slot + g_capacity - i) % max(1u,g_capacity);
        sum += gated(g_past.SampleLevel(g_samp_lin,float3(uv,layer),0));
    }
    return g_profile<33 ? sum/float(g_used) : v+sum;
}

// 40..44: reflect both the address and the direction of motion.
float2 mirror_flow(float2 uv) {
    bool flipX = g_profile==40 || (g_profile==41 && uv.x>.5) || (g_profile==42 && uv.x<.5);
    bool flipY = (g_profile==43 && uv.y>.5) || (g_profile==44 && uv.y<.5);
    float2 signXY = float2(flipX ? -1 : 1, flipY ? -1 : 1);
    return flow_at(.5+(uv-.5)*signXY)*signXY;
}

float2 sweep_flow(float2 v, float2 uv) {
    bool horizontal = g_profile < 47;
    float dir = (g_profile & 1) ? 1 : -1;
    float pos = horizontal ? uv.x : uv.y;
    float distance = frac(pos*dir - g_phase + .5)-.5;
    float band = 1-smoothstep(.02,.25,abs(distance));
    float2 push = horizontal ? float2(dir,0) : float2(0,dir);
    return (v+push*g_amplitude)*band;
}
// 49..74: axial waves, envelopes, tapered waves and quadrature.
float2 wave_flow(float2 v, float2 uv) {
    int id = g_profile-49;
    float2 a = TAU_MOSH*(uv.yx*g_cycles+g_phase);
    if (id<16) {
        bool x = (id & 2)==0;
        float t = x ? uv.x : uv.y;
        float theta = x ? a.x : a.y;
        float middle = sin(TAU_MOSH*.5*t);
        float outside = 1-middle;
        float wave = sin(theta);
        if (id<4) wave *= middle;
        else if (id<8) wave *= outside;
        else if (id<12) wave = abs(wave)*outside;
        else wave = sin(theta-TAU_MOSH*g_phase)*cos(TAU_MOSH*g_phase);
        float keep = (id & 1) ? 0 : 1;
        return x ? float2(v.x+wave*g_amplitude,v.y*keep)
                 : float2(v.x*keep,v.y+wave*g_amplitude);
    }
    if (id==16) return v+g_amplitude*sin(a);
    if (id>=24) return v+g_amplitude*(id==24 ? float2(cos(a.x),sin(a.y)) : float2(sin(a.x),cos(a.y)));
    uint variant = uint(id-17);
    float taper = variant%3u==0 ? uv.x : (variant%3u==1 ? 1-uv.x : sin(uv.x*TAU_MOSH*.5));
    float wave = sin(a.x)*taper;
    if (variant>=3) wave = sin(a.x+taper*TAU_MOSH)*taper*taper;
    if (variant==6) wave = sin(a.x+sin(uv.x*TAU_MOSH))*sin(uv.x*TAU_MOSH);
    return v+float2(g_amplitude*wave,0);
}

float2 history_position(float2 p, float2 inv_dim, out uint2 active_tile, out uint active_sz, out float is_block_active) {
    active_sz = max(4u, uint(g_block_size));
    active_tile = uint2(max(p, float2(0.0, 0.0))) / active_sz;
    is_block_active = 1.0;
    if (g_profile == 6) return p;
    if (g_profile >= 1 && g_profile <= 4) {
        float2 d=p-g_center-g_pan;
        return g_center+float2(dot(d,g_basis),dot(d,float2(-g_basis.y,g_basis.x)));
    }
    if (g_profile == 10) {
        float mag = clamp(1+g_zoom*g_advect_scale*sin(TAU_MOSH*g_phase),.1,13);
        return g_center+(p-g_center)/mag;
    }
    if (g_profile == 11) {
        // Invert a pair of elementary shears in reverse order. No singular matrices.
        p.y -= g_pan.y*(p.x-g_center.x)*inv_dim.x*2;
        p.x -= g_pan.x*(p.y-g_center.y)*inv_dim.y*2;
        return p;
    }
    if ((g_profile>=12 && g_profile<=15) || (g_profile>=76 && g_profile<=79)) {
        return p - g_advect_scale * scatter_block(p, inv_dim, active_tile, active_sz, is_block_active);
    }
    float2 uv = p*inv_dim;
    if (g_profile>=40 && g_profile<=44) return p-g_advect_scale*mirror_flow(uv);
    float2 v = gated(g_flow_1to0.Load(int3(int2(p),0)));
    if (g_profile == 5) v = -v;
    if (g_profile>=7 && g_profile<=9) {
        float2 axes = float2(g_profile==8 ? 0 : 1, g_profile==9 ? 0 : 1);
        return p-axes*(g_pan+v*g_advect_scale);
    }
    if (g_profile>=16 && g_profile<=27) v = spatial_flow(v,uv);
    else if (g_profile>=28 && g_profile<=39) v = average_flow(v,uv,inv_dim);
    else if (g_profile>=45 && g_profile<=48) v = sweep_flow(v,uv);
    else if (g_profile>=49 && g_profile<=74) v = wave_flow(v,uv);
    // 0 and 75 use the measured flow directly (object or donor).
    return p-v*g_advect_scale;
}

float2 sample_pframe_mv(uint2 gid_xy, uint size, out float mismatch) {
    uint2 tile = gid_xy / size;
    uint2 grid_dim = (uint2(g_width, g_height) + size - 1u) / size;
    float4 prediction = au2_sanitize_hdr(g_aux.Load(int3(tile, 0)));
    float2 mv = prediction.xy;
    mismatch = saturate(prediction.z);
    float rel = saturate(prediction.w);
    if (rel < 0.5) {
        float2 n_sum = float2(0.0, 0.0);
        float  w_sum = 0.0;
        [unroll] for (int dy = -1; dy <= 1; ++dy) {
            [unroll] for (int dx = -1; dx <= 1; ++dx) {
                if (dx == 0 && dy == 0) continue;
                int2 nt = clamp(int2(tile) + int2(dx, dy), int2(0, 0), int2(grid_dim) - 1);
                float4 np = au2_sanitize_hdr(g_aux.Load(int3(nt, 0)));
                float nr = saturate(np.w);
                if (nr >= 0.5) {
                    float w = (dx == 0 || dy == 0) ? 2.0 : 1.0;
                    n_sum += np.xy * (w * nr);
                    w_sum += w * nr;
                }
            }
        }
        mv = (w_sum > 1e-4) ? round(n_sum / w_sum) : float2(0.0, 0.0);
    }
    return mv;
}

float4 sample_codec_block(int2 src, int2 high, uint size, float mv_len, float mismatch) {
    float4 pred = au2_sanitize_hdr_color(g_prev_color.Load(int3(src, 0)));
    float res_amt = saturate(mismatch * 0.75 + saturate(mv_len / max(float(size) * 1.5, 8.0)) * 0.45);
    if (res_amt > 0.02 || mv_len >= 1.0) {
        uint2 usrc = uint2(src);
        int2  c2_a = int2(usrc & ~1u);
        int2  c2_b = min(c2_a + int2(1, 1), high);
        float3 rgb_c2 = 0.5 * (au2_sanitize_hdr_color(g_prev_color.Load(int3(c2_a, 0))).rgb +
                               au2_sanitize_hdr_color(g_prev_color.Load(int3(c2_b, 0))).rgb);
        float3 ycc_p  = mosh_rgb_to_ycbcr(pred.rgb);
        float3 ycc_c2 = mosh_rgb_to_ycbcr(rgb_c2);

        int2   c8 = clamp(int2((usrc & ~7u) + 3u), int2(0, 0), high);
        float3 ycc_c8 = mosh_rgb_to_ycbcr(au2_sanitize_hdr_color(g_prev_color.Load(int3(c8, 0))).rgb);
        float2 cbcr = lerp(ycc_c2.yz, ycc_c8.yz, saturate(res_amt * 0.60));

        if (res_amt > 0.06) {
            float q_c = lerp(0.008, 0.042, res_amt);
            float q_y = lerp(0.004, 0.018, res_amt);
            cbcr = round(cbcr / q_c) * q_c;
            float y_quant = round(ycc_p.x / q_y) * q_y;
            ycc_p.x = lerp(ycc_p.x, y_quant, saturate(res_amt * 0.55) * saturate(1.5 - ycc_p.x * 0.25));
        }
        pred.rgb = mosh_ycbcr_to_rgb(float3(ycc_p.x, cbcr.x, cbcr.y));
    }
    return pred;
}

[numthreads(16, 16, 1)]
void cs_flow_retime_mosh(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    if (g_mode==4u) {
        float2 uv = (float2(gid.xy)+.5)/float2(g_width,g_height);
        g_record[uint3(gid.xy,g_slot)] = au2_sanitize_vec2(g_flow_1to0.SampleLevel(g_samp_lin,uv,0));
        return;
    }
    if (g_mode==5u) {
        float2 uv = (float2(gid.xy)+.5)/float2(g_width,g_height);
        g_dst_color[gid.xy] = au2_sanitize_hdr_color(g_curr_color.SampleLevel(g_samp_lin,uv,0));
        return;
    }
    if (g_mode==3u) {
        uint block=max(8u,uint(g_block_size));
        if(all(gid.xy*block<uint2(g_width,g_height)))
            g_dst_color[gid.xy]=match_block(gid.xy,block);
        return;
    }
    int cx = (int)gid.x;
    int cy = (int)gid.y;
    float4 c_curr = au2_sanitize_hdr_color(g_curr_color.Load(int3(cx, cy, 0)));

    if (g_has_prev == 0u) {
        g_dst_color[gid.xy] = c_curr;
        return;
    }

    float2 dims    = max(float2((float)g_width, (float)g_height), float2(1.0, 1.0));
    float2 inv_dim = 1.0 / dims;
    float2 p_c     = float2(gid.xy) + 0.5;

    if (g_mode == 0u) {
        float t = saturate(g_blend_t);
        if (t <= 0.001) {
            g_dst_color[gid.xy] = au2_sanitize_hdr_color(g_prev_color.Load(int3(cx, cy, 0)));
            return;
        }
        if (t >= 0.999) {
            g_dst_color[gid.xy] = c_curr;
            return;
        }

        // Forward velocity convention (displacement from prev t=0 to curr t=1):
        //   v_from1 = +flow_1to0(q1)
        //   v_from0 = -flow_0to1(q0)
        float2 v1 = au2_sanitize_vec2(g_flow_1to0.Load(int3(cx, cy, 0)));
        float  cf1 = saturate(au2_sanitize_scalar(g_conf_1to0.Load(int3(cx, cy, 0))));

        if (g_has_bidir != 0u) {
            // 2-step symmetric midpoint velocity refinement along BOTH flow fields!
            float2 v0 = -au2_sanitize_vec2(g_flow_0to1.Load(int3(cx, cy, 0)));

            [unroll]
            for (uint step_i = 0u; step_i < 2u; ++step_i) {
                float2 q1_uv = saturate((p_c + (1.0 - t) * v1) * inv_dim);
                float2 q0_uv = saturate((p_c - t * v0) * inv_dim);
                v1 = au2_sanitize_vec2(g_flow_1to0.SampleLevel(g_samp_lin, q1_uv, 0.0));
                v0 = -au2_sanitize_vec2(g_flow_0to1.SampleLevel(g_samp_lin, q0_uv, 0.0));
            }

            // Candidate A (seeded from t=0 -> t): evaluate endpoints & forward-backward occlusion consistency
            float2 uv0_a = (p_c - t * v0) * inv_dim;
            float2 uv1_a = (p_c + (1.0 - t) * v0) * inv_dim;
            float2 f01_a = au2_sanitize_vec2(g_flow_0to1.SampleLevel(g_samp_lin, saturate(uv0_a), 0.0));
            float2 f10_at_a1 = au2_sanitize_vec2(g_flow_1to0.SampleLevel(g_samp_lin, saturate((p_c - t * v0 - f01_a) * inv_dim), 0.0));
            float  fb_err0 = length(f01_a + f10_at_a1);
            float  c01_a = saturate(au2_sanitize_scalar(g_conf_0to1.SampleLevel(g_samp_lin, saturate(uv0_a), 0.0)));
            float  vis0  = exp(-fb_err0 * fb_err0 * 0.28) * lerp(0.05, 1.0, in_bounds_mask(uv0_a)) * lerp(0.35, 1.0, c01_a);

            // Candidate B (seeded from t=1 -> t): evaluate endpoints & backward-forward occlusion consistency
            float2 uv0_b = (p_c - t * v1) * inv_dim;
            float2 uv1_b = (p_c + (1.0 - t) * v1) * inv_dim;
            float2 f10_b = au2_sanitize_vec2(g_flow_1to0.SampleLevel(g_samp_lin, saturate(uv1_b), 0.0));
            float2 f01_at_b0 = au2_sanitize_vec2(g_flow_0to1.SampleLevel(g_samp_lin, saturate((p_c + (1.0 - t) * v1 - f10_b) * inv_dim), 0.0));
            float  fb_err1 = length(f10_b + f01_at_b0);
            float  c10_b = saturate(au2_sanitize_scalar(g_conf_1to0.SampleLevel(g_samp_lin, saturate(uv1_b), 0.0)));
            float  vis1  = exp(-fb_err1 * fb_err1 * 0.28) * lerp(0.05, 1.0, in_bounds_mask(uv1_b)) * lerp(0.35, 1.0, c10_b);

            float4 c0_a = au2_sanitize_hdr_color(g_prev_color.SampleLevel(g_samp_lin, uv0_a, 0.0));
            float4 c1_a = au2_sanitize_hdr_color(g_curr_color.SampleLevel(g_samp_lin, uv1_a, 0.0));
            float4 c0_b = au2_sanitize_hdr_color(g_prev_color.SampleLevel(g_samp_lin, uv0_b, 0.0));
            float4 c1_b = au2_sanitize_hdr_color(g_curr_color.SampleLevel(g_samp_lin, uv1_b, 0.0));

            // Photometric verification across both symmetric warp candidates
            float photo_a = abs(au2_luma(c0_a.rgb) - au2_luma(c1_a.rgb));
            float photo_b = abs(au2_luma(c0_b.rgb) - au2_luma(c1_b.rgb));

            float score_a = vis0 * exp(-photo_a * 4.5);
            float score_b = vis1 * exp(-photo_b * 4.5);
            float agree   = exp(-dot(v0 - v1, v0 - v1) * 0.25);

            // When both forward & backward fields agree, blend symmetrically;
            // at disocclusion/occlusion edges where only one frame sees the surface, trust the unoccluded frame!
            float4 c0_pick = lerp((score_a >= score_b) ? c0_a : c0_b, lerp(c0_a, c0_b, 0.5), agree);
            float4 c1_pick = lerp((score_b >= score_a) ? c1_b : c1_a, lerp(c1_a, c1_b, 0.5), agree);

            float occ_bias0 = 1.0 + 4.0 * saturate(vis0 - vis1);
            float occ_bias1 = 1.0 + 4.0 * saturate(vis1 - vis0);
            float w0 = (1.0 - t) * (vis0 + 0.03) * occ_bias0;
            float w1 = t         * (vis1 + 0.03) * occ_bias1;

            float4 synth = (w0 + w1 > 1e-5) ? ((c0_pick * w0 + c1_pick * w1) / (w0 + w1)) : lerp(c0_pick, c1_pick, t);

            // Only fall back gently toward dissolve if BOTH directions fail completely (scene cut)
            float best_vis = max(vis0, vis1);
            float4 c_prev_raw = au2_sanitize_hdr_color(g_prev_color.Load(int3(cx, cy, 0)));
            float4 dissolve   = lerp(c_prev_raw, c_curr, t);
            float4 out_c      = lerp(dissolve, synth, saturate(best_vis * 2.2 + 0.20));
            g_dst_color[gid.xy] = au2_sanitize_hdr_color(out_c);
            return;
        }

        // Single-flow fallback path
        float2 uv0  = (p_c - t * v1) * inv_dim;
        float2 uv1  = (p_c + (1.0 - t) * v1) * inv_dim;
        float4 c0   = au2_sanitize_hdr_color(g_prev_color.SampleLevel(g_samp_lin, uv0, 0.0));
        float4 c1   = au2_sanitize_hdr_color(g_curr_color.SampleLevel(g_samp_lin, uv1, 0.0));
        float  w0   = (1.0 - t) * lerp(0.05, 1.0, in_bounds_mask(uv0));
        float  w1   = t         * lerp(0.05, 1.0, in_bounds_mask(uv1));
        float4 flow_interp = (w0 + w1 > 1e-5) ? ((c0 * w0 + c1 * w1) / (w0 + w1)) : lerp(c0, c1, t);
        float4 c_prev_raw  = au2_sanitize_hdr_color(g_prev_color.Load(int3(cx, cy, 0)));
        float4 out_c = lerp(lerp(c_prev_raw, c_curr, t), flow_interp, saturate(cf1 * 1.35 + 0.15));
        g_dst_color[gid.xy] = au2_sanitize_hdr_color(out_c);
        return;
    }

    if (g_mode == 2u) {
        uint  size = max(8u, uint(g_block_size));
        uint2 tile = gid.xy / size;
        float mismatch = 0.0;
        float2 mv = sample_pframe_mv(gid.xy, size, mismatch);

        int2 high = int2(g_width, g_height) - 1;
        int2 mv_px = int2(round(mv * g_advect_scale));
        int2 src = clamp(int2(gid.xy) + mv_px, int2(0, 0), high);
        float4 pred = sample_codec_block(src, high, size, length(float2(mv_px)), mismatch);

        float refresh = saturate(g_refresh_rate);
        bool intra = hash_block(tile + 197u, uint(g_pad1)) < refresh;
        emit_mosh(gid.xy, (intra || refresh >= 1.0) ? c_curr : pred, c_curr);
        return;
    }

    uint2 active_tile = uint2(0u, 0u);
    uint  active_sz   = 16u;
    float is_block_active = 1.0;
    float2 q = history_position(p_c, inv_dim, active_tile, active_sz, is_block_active);

    if (g_codec_tear >= 1u) {
        int2 high = int2(g_width, g_height) - 1;
        float mismatch = 0.0;
        float2 pframe_shift = float2(0.0, 0.0);
        if (g_codec_tear == 2u) {
            uint msz = max(8u, uint(g_match_block));
            pframe_shift = sample_pframe_mv(gid.xy, msz, mismatch) * g_advect_scale;
        }
        float2 delta = (q - p_c) + pframe_shift;
        int2 delta_px = int2(round(delta));
        int2 src = clamp(int2(gid.xy) + delta_px, int2(0, 0), high);
        float4 pred = sample_codec_block(src, high, active_sz, length(float2(delta_px)),
                                         max(mismatch, is_block_active * 0.45));
        float refresh = saturate(g_refresh_rate);
        bool intra = hash_block(active_tile + 197u, uint(g_pad1)) < refresh;
        emit_mosh(gid.xy, (intra || refresh >= 1.0) ? c_curr : pred, c_curr);
        return;
    }

    // Reflect the predictor at the border, without clamped color streaks.
    float2 uv=1-abs(frac(q*inv_dim*.5)*2-1);
    float4 prior=au2_sanitize_hdr_color(g_prev_color.SampleLevel(g_samp_lin,uv,0));
    emit_mosh(gid.xy,lerp(prior,c_curr,saturate(g_refresh_rate)),c_curr);
}
