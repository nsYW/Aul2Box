// CompKit.aux2 - Multi-Scale McGuire 2012 TileMax + NeighborMax RSMB Motion Blur (cs_5_0)
// Entry points:
//   cs_rsmb_tile_max     : 16x16 LDS max-magnitude velocity reduction per tile
//   cs_rsmb_neighbor_max : Multi-scale gapless Chebyshev tile dilation (strides 1, 2, 4 -> up to 224px blur)
//   cs_rsmb_blur         : McGuire 2012 soft foreground/background depth-ordered reconstruction blur

#include "compkit_common.hlsli"

cbuffer CBRsmb : register(b0) {
    uint  g_width;
    uint  g_height;
    float g_shutter_scale;
    uint  g_samples;
    float g_max_blur_px;
    float g_center_weight;
    uint  g_viz_mode;
    uint  g_frame;
    uint  g_tile_w;
    uint  g_tile_h;
    uint  g_dilate_stride;
    uint  g_pad0;
};

Texture2D<float4>   g_src_color    : register(t0);
Texture2D<float2>   g_flow_tex     : register(t1);
Texture2D<float>    g_conf_tex     : register(t2);
Texture2D<float2>   g_tile_in      : register(t3);
SamplerState        g_samp_lin     : register(s0);

RWTexture2D<float4> g_dst_color    : register(u0);
RWTexture2D<float2> g_tile_out     : register(u1);

float2 clamp_vel_len(float2 v, float max_len) {
    float l = length(v);
    if (l > max_len && l > 1e-5) {
        return v * (max_len / l);
    }
    return v;
}

groupshared float2 s_tile_v[256];
groupshared float  s_tile_sq[256];

[numthreads(16, 16, 1)]
void cs_rsmb_tile_max(uint3 gid : SV_DispatchThreadID, uint3 gtid : SV_GroupThreadID, uint3 grpid : SV_GroupID) {
    uint tid = gtid.y * 16u + gtid.x;
    float2 v_best = float2(0.0, 0.0);
    float  sq_best = 0.0;

    if (gid.x < g_width && gid.y < g_height) {
        float2 v_raw = au2_sanitize_vec2(g_flow_tex.Load(int3((int)gid.x, (int)gid.y, 0)));
        float2 v_sc  = clamp_vel_len(v_raw * g_shutter_scale, max(g_max_blur_px, 1.0));
        v_best  = v_sc;
        sq_best = dot(v_sc, v_sc);
    }

    s_tile_v[tid]  = v_best;
    s_tile_sq[tid] = sq_best;
    GroupMemoryBarrierWithGroupSync();

    [unroll]
    for (uint stride = 128u; stride > 0u; stride >>= 1u) {
        if (tid < stride) {
            if (s_tile_sq[tid + stride] > s_tile_sq[tid]) {
                s_tile_sq[tid] = s_tile_sq[tid + stride];
                s_tile_v[tid]  = s_tile_v[tid + stride];
            }
        }
        GroupMemoryBarrierWithGroupSync();
    }

    if (tid == 0u && grpid.x < g_tile_w && grpid.y < g_tile_h) {
        g_tile_out[grpid.xy] = au2_sanitize_vec2(s_tile_v[0]);
    }
}

[numthreads(16, 16, 1)]
void cs_rsmb_neighbor_max(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_tile_w || gid.y >= g_tile_h) return;

    int tx   = (int)gid.x;
    int ty   = (int)gid.y;
    int maxx = max((int)g_tile_w - 1, 0);
    int maxy = max((int)g_tile_h - 1, 0);
    int st   = (int)max(g_dilate_stride, 1u);

    float2 v_best  = au2_sanitize_vec2(g_tile_in.Load(int3(tx, ty, 0)));
    float  sq_best = dot(v_best, v_best);

    [unroll]
    for (int dy = -1; dy <= 1; ++dy) {
        [unroll]
        for (int dx = -1; dx <= 1; ++dx) {
            if (dx == 0 && dy == 0) continue;
            int sx = clamp(tx + dx * st, 0, maxx);
            int sy = clamp(ty + dy * st, 0, maxy);
            float2 vn  = au2_sanitize_vec2(g_tile_in.Load(int3(sx, sy, 0)));
            float  nsq = dot(vn, vn);
            if (nsq > sq_best) {
                sq_best = nsq;
                v_best  = vn;
            }
        }
    }

    g_tile_out[gid.xy] = au2_sanitize_vec2(v_best);
}

[numthreads(16, 16, 1)]
void cs_rsmb_blur(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    float2 dims    = max(float2((float)g_width, (float)g_height), float2(1.0, 1.0));
    float2 inv_dim = 1.0 / dims;
    float2 p_c     = float2(gid.xy) + 0.5;
    int    cx      = (int)gid.x;
    int    cy      = (int)gid.y;

    float4 c_center = au2_sanitize_hdr_color(g_src_color.Load(int3(cx, cy, 0)));
    float2 v_raw    = au2_sanitize_vec2(g_flow_tex.Load(int3(cx, cy, 0)));
    float  conf_c   = saturate(au2_sanitize_scalar(g_conf_tex.Load(int3(cx, cy, 0))));
    float  max_px   = max(g_max_blur_px, 1.0);

    if (g_viz_mode == 1u) {
        float mag = length(v_raw);
        float ang = atan2(v_raw.y, v_raw.x) * (1.0 / SCOMP_TWO_PI) + 0.5;
        float val = saturate(mag / max(max_px * 0.25, 4.0));
        float3 rgb = au2_hsv_to_rgb(ang, 0.92, val);
        g_dst_color[gid.xy] = au2_sanitize_hdr_color(float4(rgb, 1.0));
        return;
    }
    if (g_viz_mode == 2u) {
        g_dst_color[gid.xy] = float4(conf_c, conf_c, conf_c, 1.0);
        return;
    }

    float jitter_a = au2_ign(float2(gid.xy) + float2((float)(g_frame & 63u) * 5.588238, (float)(g_frame & 63u) * 3.14159)) - 0.5;
    float jitter_b = au2_ign(float2(gid.xy) * 1.37 + float2(17.3, (float)(g_frame & 63u) * 7.123)) - 0.5;

    // Sample multi-scale NeighborMax tile velocity with subtle tile-boundary dither (eliminates 16x16 block seams)
    float2 tile_coord = (p_c + float2(jitter_a, jitter_b) * 4.0) * (1.0 / 16.0);
    int    tx = clamp((int)floor(tile_coord.x), 0, max((int)g_tile_w - 1, 0));
    int    ty = clamp((int)floor(tile_coord.y), 0, max((int)g_tile_h - 1, 0));
    float2 vel_dom = clamp_vel_len(au2_sanitize_vec2(g_tile_in.Load(int3(tx, ty, 0))), max_px);
    float2 vel_c   = clamp_vel_len(v_raw * g_shutter_scale, max_px);

    float len_c   = length(vel_c);
    float len_dom = length(vel_dom);
    if (len_c > len_dom) {
        vel_dom = vel_c;
        len_dom = len_c;
    }

    if (len_dom < 0.15) {
        g_dst_color[gid.xy] = c_center;
        return;
    }

    // Use pixel's own velocity if substantial, otherwise use tile-dilated dominant velocity so fast foreground
    // blurs smoothly far outside its silhouette across static background!
    float2 vel_eff = (len_c > 0.35 * len_dom) ? vel_c : vel_dom;
    float  len_eff = length(vel_eff);
    float2 dir_eff = vel_eff / max(len_eff, 1e-5);
    uint   half_n  = clamp(g_samples, 2u, 24u);
    float  inv_n   = 1.0 / (float)half_n;

    float  half_c = len_c * 0.5;
    float  w_c0   = max(g_center_weight, 0.1) * 0.35;
    float4 acc    = c_center * w_c0;
    float  w_sum  = w_c0;

    for (uint i = 1u; i <= half_n; ++i) {
        float t_base = (((float)i - 0.5) + jitter_a * 0.85) * inv_n * 0.5;
        t_base = clamp(t_base, 0.001, 0.5);

        [unroll]
        for (int dir = -1; dir <= 1; dir += 2) {
            float  t      = (float)dir * t_base;
            float2 off_px = vel_eff * t;
            float2 s_uv   = (p_c + off_px) * inv_dim;

            float4 c_s    = au2_sanitize_hdr_color(g_src_color.SampleLevel(g_samp_lin, s_uv, 0.0));
            float2 v_s    = clamp_vel_len(au2_sanitize_vec2(g_flow_tex.SampleLevel(g_samp_lin, s_uv, 0.0)) * g_shutter_scale, max_px);
            float  conf_s = saturate(au2_sanitize_scalar(g_conf_tex.SampleLevel(g_samp_lin, s_uv, 0.0)));

            float dist    = abs(t) * len_eff;
            float half_s  = length(v_s) * 0.5;

            // Directional coherence guard so unrelated perpendicular movers don't cross-bleed
            float align_s = (half_s > 0.25) ? saturate(abs(dot(v_s / max(half_s * 2.0, 1e-5), dir_eff)) * 1.4) : 0.0;

            // McGuire 2012 soft foreground-over-background & background self-reach coverage
            float fg_reach = saturate((half_s - dist + 0.75) * 0.75) * align_s;
            float bg_reach = saturate((half_c - dist + 0.75) * 0.75);
            float cov_s    = max(fg_reach, bg_reach) * lerp(0.55, 1.0, conf_s);

            float w_shutter = 1.0 - 0.25 * (t_base * 2.0);
            // Energy-conserving shutter integral: whatever fraction of shutter interval t is NOT covered
            // by a moving sample naturally exposes the underlying center pixel!
            float4 tap_col = lerp(c_center, c_s, cov_s);
            acc   += tap_col * w_shutter;
            w_sum += w_shutter;
        }
    }

    float4 result = (w_sum > 1e-5) ? (acc / w_sum) : c_center;
    g_dst_color[gid.xy] = au2_sanitize_hdr_color(result);
}
