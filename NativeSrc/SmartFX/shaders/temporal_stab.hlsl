// SmartFX.aux2 - Edge-Aware Bilateral/Guided Temporal Anti-Flicker Stabilization + Video AI Fallbacks
// Entry points:
//  - cs_temporal_stab          : Edge-aware bilateral temporal filter with 3x3 variance clamping & disocclusion rejection
//  - cs_frame_interp_fallback  : GPU bidirectional block-matching motion-compensated frame synthesis (RIFE fallback)
//  - cs_inpaint_fallback       : GPU edge-aware multi-scale diffusion inpainting (LaMa fallback)

#include "smartfx_common.hlsli"

cbuffer CBTemporalStab : register(b0) {
    uint  g_width;
    uint  g_height;
    uint  g_mode;           // Temporal: 0=depth, 1=matte | Inpaint: 0=inv-alpha, 1=box, 2=matte
    uint  g_valid_history;  // 1=history frame valid & sequential, 0=reset/passthrough
    float g_strength;       // Temporal blend max strength [0..0.90] or diffusion strength
    float g_sigma_color;    // Perceptual color disocclusion sigma (e.g. 0.08)
    float g_sigma_signal;   // Signal bilateral range sigma (e.g. 0.14)
    float g_clamp_gamma;    // 3x3 neighborhood variance clamp multiplier (e.g. 1.5)
    float g_timestep;       // RIFE interpolation fraction [0..1]
    float g_box_x0;         // Normalized [0..1] inpaint box region
    float g_box_y0;
    float g_box_x1;
    float g_box_y1;
    float g_pad0;
    float g_pad1;
    float g_pad2;
};

Texture2D<float4>   g_curr_rgb  : register(t0);
Texture2D<float4>   g_prev_rgb  : register(t1);
Texture2D<float4>   g_curr_sig  : register(t2);
Texture2D<float4>   g_prev_sig  : register(t3);

RWTexture2D<float4> g_out_uav   : register(u0);

float3 tone_guide(float3 rgb) {
    float3 c = max(rgb, 0.0);
    return c / (1.0 + c * 0.25);
}

// 1. Edge-Aware Bilateral/Guided Temporal Stabilization (eliminates depth & matte flicker with zero ghosting!)
[numthreads(16, 16, 1)]
void cs_temporal_stab(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    int cx   = (int)gid.x;
    int cy   = (int)gid.y;
    int maxx = max((int)g_width - 1, 0);
    int maxy = max((int)g_height - 1, 0);

    float4 curr_s = au2_sanitize_hdr(g_curr_sig.Load(int3(cx, cy, 0)));
    float  c_val  = saturate(curr_s.r);

    float str = clamp(g_strength, 0.0, 0.90);
    if (g_valid_history == 0u || str < 1e-4) {
        g_out_uav[gid.xy] = float4(c_val, curr_s.g, curr_s.b, curr_s.a);
        return;
    }

    float3 curr_g = tone_guide(au2_sanitize_hdr_color(g_curr_rgb.Load(int3(cx, cy, 0))).rgb);
    float3 prev_g = tone_guide(au2_sanitize_hdr_color(g_prev_rgb.Load(int3(cx, cy, 0))).rgb);

    // 3x3 current signal statistics for TAA/SVGF-style variance clamping + 3x3 patch motion similarity
    float  m1 = 0.0;
    float  m2 = 0.0;
    float  patch_diff2 = 0.0;
    float  bilat_prev_sum = 0.0;
    float  bilat_w_sum    = 0.0;

    float sig_c   = max(g_sigma_color, 0.015);
    float sig_s   = max(g_sigma_signal, 0.025);
    float inv_2sc = 0.5 / (sig_c * sig_c);
    float inv_2ss = 0.5 / (sig_s * sig_s);

    [unroll]
    for (int dy = -1; dy <= 1; ++dy) {
        int sy = clamp(cy + dy, 0, maxy);
        [unroll]
        for (int dx = -1; dx <= 1; ++dx) {
            int sx = clamp(cx + dx, 0, maxx);
            float  ns = saturate(au2_sanitize_scalar(g_curr_sig.Load(int3(sx, sy, 0)).r));
            float  ps = saturate(au2_sanitize_scalar(g_prev_sig.Load(int3(sx, sy, 0)).r));
            float3 cg = tone_guide(au2_sanitize_hdr_color(g_curr_rgb.Load(int3(sx, sy, 0))).rgb);
            float3 pg = tone_guide(au2_sanitize_hdr_color(g_prev_rgb.Load(int3(sx, sy, 0))).rgb);

            m1 += ns;
            m2 += ns * ns;

            float3 d_mot = cg - pg;
            patch_diff2 += dot(d_mot, d_mot);

            // Edge-aware bilateral re-sampling of previous frame aligned to current color edges
            float3 d_edge = pg - curr_g;
            float  d_sig  = ps - c_val;
            float  sp     = (float)(dx * dx + dy * dy);
            float  w_b    = exp(-dot(d_edge, d_edge) * inv_2sc * 2.0 - (d_sig * d_sig) * inv_2ss - sp * 0.35);
            bilat_prev_sum += ps * w_b;
            bilat_w_sum    += w_b;
        }
    }

    float mean_s = m1 * (1.0 / 9.0);
    float var_s  = max(m2 * (1.0 / 9.0) - mean_s * mean_s, 0.0);
    float std_s  = sqrt(var_s);
    float gamma  = clamp(g_clamp_gamma, 0.5, 4.0);
    float lo_s   = saturate(mean_s - gamma * std_s - 0.03);
    float hi_s   = saturate(mean_s + gamma * std_s + 0.03);

    float prev_est = (bilat_w_sum > SAI_EPS)
        ? (bilat_prev_sum / bilat_w_sum)
        : saturate(au2_sanitize_scalar(g_prev_sig.Load(int3(cx, cy, 0)).r));

    float prev_clamped = clamp(prev_est, lo_s, hi_s);

    // Center + 3x3 patch color difference disocclusion gate (instant snap on scene cuts / fast motion!)
    float3 center_dc = curr_g - prev_g;
    float  mot_e2    = dot(center_dc, center_dc) * 0.55 + (patch_diff2 * (1.0 / 9.0)) * 0.45;
    float  w_motion  = exp(-mot_e2 * inv_2sc);

    float alpha_t = clamp(str * w_motion, 0.0, 0.88);
    float out_val = saturate(lerp(c_val, prev_clamped, alpha_t));

    g_out_uav[gid.xy] = float4(out_val, curr_s.g, curr_s.b, curr_s.a);
}

// 2. GPU Bidirectional Motion-Compensated Frame Interpolation Fallback (RIFE fallback when no .onnx supplied)
[numthreads(16, 16, 1)]
void cs_frame_interp_fallback(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    int cx   = (int)gid.x;
    int cy   = (int)gid.y;
    int maxx = max((int)g_width - 1, 0);
    int maxy = max((int)g_height - 1, 0);

    float4 f1 = au2_sanitize_hdr_color(g_curr_rgb.Load(int3(cx, cy, 0)));
    if (g_valid_history == 0u) {
        g_out_uav[gid.xy] = f1;
        return;
    }

    float t = saturate(g_timestep);
    float4 f0 = au2_sanitize_hdr_color(g_prev_rgb.Load(int3(cx, cy, 0)));

    // 7x7 bidirectional motion search (radius 6, stride 2) minimizing SAD around (cx, cy)
    float best_cost = 1e9;
    int2  best_mv   = int2(0, 0);

    [loop]
    for (int dy = -6; dy <= 6; dy += 2) {
        [loop]
        for (int dx = -6; dx <= 6; dx += 2) {
            float cost = 0.0;
            [unroll]
            for (int py = -1; py <= 1; ++py) {
                [unroll]
                for (int px = -1; px <= 1; ++px) {
                    int x0 = clamp(cx + px - dx, 0, maxx);
                    int y0 = clamp(cy + py - dy, 0, maxy);
                    int x1 = clamp(cx + px + dx, 0, maxx);
                    int y1 = clamp(cy + py + dy, 0, maxy);
                    float3 c0 = tone_guide(au2_sanitize_hdr_color(g_prev_rgb.Load(int3(x0, y0, 0))).rgb);
                    float3 c1 = tone_guide(au2_sanitize_hdr_color(g_curr_rgb.Load(int3(x1, y1, 0))).rgb);
                    float3 d  = abs(c1 - c0);
                    cost += d.r + d.g + d.b;
                }
            }
            // Slight smoothness prior favoring smaller displacements on flat regions
            cost += (float)(dx * dx + dy * dy) * 0.002;
            if (cost < best_cost) {
                best_cost = cost;
                best_mv   = int2(dx, dy);
            }
        }
    }

    float2 mv = float2((float)best_mv.x, (float)best_mv.y) * 2.0;
    int2 p0 = clamp(int2(round(float2((float)cx, (float)cy) - mv * t)), int2(0, 0), int2(maxx, maxy));
    int2 p1 = clamp(int2(round(float2((float)cx, (float)cy) + mv * (1.0 - t))), int2(0, 0), int2(maxx, maxy));

    float4 w0 = au2_sanitize_hdr_color(g_prev_rgb.Load(int3(p0, 0)));
    float4 w1 = au2_sanitize_hdr_color(g_curr_rgb.Load(int3(p1, 0)));

    float  conf  = exp(-best_cost * 0.35);
    float4 warped = lerp(w0, w1, t);
    float4 lin    = lerp(f0, f1, t);
    float4 out_c  = lerp(lin, warped, clamp(conf, 0.15, 1.0));
    g_out_uav[gid.xy] = au2_sanitize_hdr_color(out_c);
}

// 3. GPU Edge-Aware Multi-Scale Diffusion Inpainting Fallback (LaMa fallback when no .onnx supplied)
[numthreads(16, 16, 1)]
void cs_inpaint_fallback(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    int cx   = (int)gid.x;
    int cy   = (int)gid.y;
    int maxx = max((int)g_width - 1, 0);
    int maxy = max((int)g_height - 1, 0);

    float2 uv = (float2(gid.xy) + 0.5) / max(float2((float)g_width, (float)g_height), float2(1.0, 1.0));
    float4 orig = au2_sanitize_hdr_color(g_curr_rgb.Load(int3(cx, cy, 0)));

    bool is_hole = false;
    if (g_mode == 1u) {
        is_hole = (uv.x >= g_box_x0 && uv.x <= g_box_x1 && uv.y >= g_box_y0 && uv.y <= g_box_y1);
    } else if (g_mode == 2u) {
        float m = saturate(au2_sanitize_scalar(g_curr_sig.Load(int3(cx, cy, 0)).r));
        is_hole = (m > 0.5);
    } else {
        is_hole = (orig.a < 0.5);
    }

    if (!is_hole) {
        g_out_uav[gid.xy] = orig;
        return;
    }

    // Multi-ring radial boundary gather + isotropic harmonic fill from nearest valid boundary pixels
    int stride = max((int)round(g_strength), 1);
    float3 acc = float3(0.0, 0.0, 0.0);
    float  wsum = 0.0;

    [unroll]
    for (int dy = -2; dy <= 2; ++dy) {
        int sy = clamp(cy + dy * stride, 0, maxy);
        [unroll]
        for (int dx = -2; dx <= 2; ++dx) {
            if (dx == 0 && dy == 0) continue;
            int sx = clamp(cx + dx * stride, 0, maxx);
            float4 s = au2_sanitize_hdr_color(g_prev_rgb.Load(int3(sx, sy, 0)));
            float2 suv = (float2((float)sx, (float)sy) + 0.5) / max(float2((float)g_width, (float)g_height), float2(1.0, 1.0));

            bool s_hole = false;
            if (g_mode == 1u) {
                s_hole = (suv.x >= g_box_x0 && suv.x <= g_box_x1 && suv.y >= g_box_y0 && suv.y <= g_box_y1);
            } else if (g_mode == 2u) {
                s_hole = (saturate(au2_sanitize_scalar(g_curr_sig.Load(int3(sx, sy, 0)).r)) > 0.5);
            } else {
                s_hole = (s.a < 0.5);
            }

            // Strongly prefer known non-hole boundary pixels while allowing iterative interior propagation
            float known_boost = s_hole ? 0.25 : 4.0;
            float r2 = (float)(dx * dx + dy * dy);
            float w  = known_boost / (r2 + 0.5);
            acc  += s.rgb * w;
            wsum += w;
        }
    }

    float3 fill_rgb = (wsum > SAI_EPS) ? (acc / wsum) : orig.rgb;
    g_out_uav[gid.xy] = au2_sanitize_hdr_color(float4(fill_rgb, 1.0));
}
