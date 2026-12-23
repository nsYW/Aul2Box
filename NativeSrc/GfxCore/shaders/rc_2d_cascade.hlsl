// GfxCore.aux2 - Sannikov 2D Radiance Cascades GI
// With Exact 4-Parent Bilinear Fix (Zero Thin-Wall Light Leaking / Ringing)
#include "gfxcore_common.hlsli"

cbuffer CBRcCascade : register(b0) {
    uint  g_atlas_w;
    uint  g_atlas_h;
    uint  g_img_w;
    uint  g_img_h;

    uint  g_cascade_idx;
    uint  g_num_cascades;
    uint  g_base_spacing;
    uint  g_max_steps;

    float g_interval_base;
    float g_emission_boost;
    float g_absorption;
    float g_luma_threshold;

    float4 g_ambient_sky;
};

Texture2D<float4>   g_scene      : register(t0);
Texture2D<float>    g_sdf        : register(t1);
Texture2D<float4>   g_upper      : register(t2);
SamplerState        g_samp_clamp : register(s0);
RWTexture2D<float4> g_out        : register(u0);

float4 trace_rc_segment(float2 start_pos, float2 end_pos, float2 inv_img, float min_step) {
    float2 delta = end_pos - start_pos;
    float seg_len = length(delta);
    if (seg_len < 1e-4) {
        return float4(0.0, 0.0, 0.0, 1.0);
    }
    float2 dir = delta / seg_len;

    float3 rad = float3(0.0, 0.0, 0.0);
    float transmittance = 1.0;
    float t = 0.0;

    [loop]
    for (uint s = 0u; s < g_max_steps; ++s) {
        if (t >= seg_len || transmittance < 0.01) {
            break;
        }

        float2 p = start_pos + dir * t;
        if (p.x < 0.0 || p.y < 0.0 || p.x >= float(g_img_w) || p.y >= float(g_img_h)) {
            break;
        }

        float2 uv = (p + 0.5) * inv_img;
        float dist = g_sdf.SampleLevel(g_samp_clamp, uv, 0.0);

        if (dist <= 0.75) {
            float4 sc = au2_sanitize_hdr_color(g_scene.SampleLevel(g_samp_clamp, uv, 0.0));
            float lum = au2_luma(sc.rgb);
            float emit_mask = smoothstep(g_luma_threshold * 0.5, g_luma_threshold + 0.05, lum);
            float3 emit = sc.rgb * g_emission_boost * emit_mask;

            float opacity = saturate(sc.a * g_absorption);
            rad += transmittance * emit;
            transmittance *= (1.0 - opacity);
            t += min_step;
        } else {
            // Clamp sphere-trace jump so we never overshoot segment endpoint
            float jump = max(dist * 0.85, min_step);
            t += min(jump, seg_len - t + 1e-3);
        }
    }

    return float4(rad, transmittance);
}

[numthreads(8, 8, 1)]
void csmain(uint3 tid : SV_DispatchThreadID) {
    if (tid.x >= g_atlas_w || tid.y >= g_atlas_h) {
        return;
    }

    uint ang_shift = g_cascade_idx + 1u;
    uint ang_side  = 1u << ang_shift;
    uint ang_mask  = ang_side - 1u;

    uint2 probe_idx = tid.xy >> ang_shift;
    uint2 ang_xy    = tid.xy & ang_mask;
    uint  dir_idx   = (ang_xy.y << ang_shift) | ang_xy.x;
    uint  dir_count = ang_side * ang_side;

    uint spacing_c = g_base_spacing << g_cascade_idx;
    float2 probe_pos = (float2(probe_idx) + 0.5) * float(spacing_c);

    float angle = (float(dir_idx) + 0.5) * (AU2_TWO_PI / float(dir_count));
    float2 ray_dir = float2(cos(angle), sin(angle));

    uint pow4_c    = 1u << (2u * g_cascade_idx);
    uint pow4_next = pow4_c << 2u;
    float t_start  = g_interval_base * float(pow4_c - 1u) * (1.0 / 3.0);
    float t_end    = g_interval_base * float(pow4_next - 1u) * (1.0 / 3.0);

    float2 inv_img = float2(1.0 / float(max(g_img_w, 1u)), 1.0 / float(max(g_img_h, 1u)));
    float  min_step = max(0.75, min(float(spacing_c) * 0.25, 1.5));
    float2 ray_start = probe_pos + ray_dir * t_start;

    if (g_cascade_idx + 1u < g_num_cascades) {
        // Sannikov Exact 4-Parent Bilinear Fix:
        // Trace 4 distinct local segments from ray_start to each of the 4 parent cascade
        // interval origins (parent_pos[m] + ray_dir * t_end), then merge each parent's
        // 4 angular sub-rays BEFORE applying the bilinear weights!
        uint p_ang_shift = ang_shift + 1u;
        uint p_ang_side  = 1u << p_ang_shift;
        uint p_ang_mask  = p_ang_side - 1u;
        uint p_probes_x  = g_atlas_w >> p_ang_shift;
        uint p_probes_y  = g_atlas_h >> p_ang_shift;
        uint spacing_next = spacing_c << 1u;

        float2 f_parent = float2(probe_idx) * 0.5 - 0.25;
        int2   p0 = int2(floor(f_parent));
        float2 w  = saturate(f_parent - float2(p0));

        int2 max_p = int2((int)p_probes_x - 1, (int)p_probes_y - 1);
        int2 parents[4];
        parents[0] = clamp(p0,              int2(0, 0), max_p);
        parents[1] = clamp(p0 + int2(1, 0), int2(0, 0), max_p);
        parents[2] = clamp(p0 + int2(0, 1), int2(0, 0), max_p);
        parents[3] = clamp(p0 + int2(1, 1), int2(0, 0), max_p);

        float bweights[4];
        bweights[0] = (1.0 - w.x) * (1.0 - w.y);
        bweights[1] = w.x         * (1.0 - w.y);
        bweights[2] = (1.0 - w.x) * w.y;
        bweights[3] = w.x         * w.y;

        uint base_pdir = dir_idx << 2u;
        float4 merged_total = float4(0.0, 0.0, 0.0, 0.0);

        [unroll]
        for (uint m = 0u; m < 4u; ++m) {
            float bw = bweights[m];
            if (bw <= 1e-5) {
                continue;
            }

            float2 parent_pos = (float2(parents[m]) + 0.5) * float(spacing_next);
            float2 ray_end = parent_pos + ray_dir * t_end;
            float4 local_rt = trace_rc_segment(ray_start, ray_end, inv_img, min_step);

            float3 m_rad = local_rt.rgb;
            float  m_tr  = local_rt.a;

            if (m_tr > 0.005) {
                float4 upper_avg = float4(0.0, 0.0, 0.0, 0.0);
                [unroll]
                for (uint k = 0u; k < 4u; ++k) {
                    uint pdir = base_pdir + k;
                    int2 pang = int2((int)(pdir & p_ang_mask), (int)(pdir >> p_ang_shift));
                    upper_avg += g_upper.Load(int3(parents[m] * (int)p_ang_side + pang, 0));
                }
                upper_avg *= 0.25;
                m_rad += m_tr * max(upper_avg.rgb, 0.0);
                m_tr  *= saturate(upper_avg.a);
            }

            merged_total += float4(m_rad, m_tr) * bw;
        }

        g_out[tid.xy] = au2_sanitize_hdr_color(merged_total);
    } else {
        float2 ray_end = probe_pos + ray_dir * t_end;
        float4 top_rt = trace_rc_segment(ray_start, ray_end, inv_img, min_step);
        float3 rad = top_rt.rgb + top_rt.a * g_ambient_sky.rgb * g_ambient_sky.a;
        g_out[tid.xy] = au2_sanitize_hdr_color(float4(rad, top_rt.a));
    }
}
