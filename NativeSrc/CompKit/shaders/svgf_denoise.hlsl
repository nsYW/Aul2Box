// CompKit.aux2 - Motion-Compensated SVGF Temporal Denoise & Exposure Deflicker (cs_5_0)
//   cs_svgf_temporal : Motion-compensated reprojection + YCoCg 3x3 variance clamping (zero ghosting)
//                      + adaptive EMA moments accumulation + temporal exposure deflicker
//   cs_svgf_atrous   : Variance-guided 5x5 B3-spline edge-stopping A-Trous wavelet spatial filter

#include "compkit_common.hlsli"

cbuffer CBSvgf : register(b0) {
    uint  g_width;
    uint  g_height;
    uint  g_has_history;
    uint  g_step_size;
    float g_temporal_strength;
    float g_clamp_sigma;
    float g_sigma_luma;
    float g_sigma_chroma;
    float g_spatial_strength;
    float g_deflicker_gain;
    float g_deflicker_local;
    float g_max_history;
};

Texture2D<float4>   g_curr_color   : register(t0);
Texture2D<float4>   g_hist_color   : register(t1);
Texture2D<float4>   g_hist_moments : register(t2);
Texture2D<float2>   g_flow_tex     : register(t3);
Texture2D<float>    g_conf_tex     : register(t4);

SamplerState        g_samp_lin     : register(s0);

RWTexture2D<float4> g_out_color    : register(u0);
RWTexture2D<float4> g_out_moments  : register(u1);

float3 rgb_to_ycocg(float3 c) {
    float co = c.r - c.b;
    float t  = c.b + 0.5 * co;
    float cg = c.g - t;
    float y  = t + 0.5 * cg;
    return float3(y, co, cg);
}

float3 ycocg_to_rgb(float3 ycc) {
    float t = ycc.x - 0.5 * ycc.z;
    float g = ycc.z + t;
    float b = t - 0.5 * ycc.y;
    float r = b + ycc.y;
    return max(float3(r, g, b), 0.0);
}

[numthreads(16, 16, 1)]
void cs_svgf_temporal(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    int maxx = max((int)g_width  - 1, 0);
    int maxy = max((int)g_height - 1, 0);
    int cx   = (int)gid.x;
    int cy   = (int)gid.y;

    float4 curr = au2_sanitize_hdr_color(g_curr_color.Load(int3(cx, cy, 0)));

    float g_gain = clamp(au2_sanitize_scalar(g_deflicker_gain), 0.5, 2.0);
    curr.rgb *= g_gain;
    float luma_c = au2_luma(curr.rgb);

    if (g_has_history == 0u || g_temporal_strength <= 0.001) {
        g_out_color[gid.xy]   = au2_sanitize_hdr_color(curr);
        g_out_moments[gid.xy] = float4(luma_c, luma_c * luma_c, 1.0, 0.05);
        return;
    }

    float2 dims    = max(float2((float)g_width, (float)g_height), float2(1.0, 1.0));
    float2 inv_dim = 1.0 / dims;
    float2 flow    = au2_sanitize_vec2(g_flow_tex.Load(int3(cx, cy, 0)));
    float  conf    = saturate(au2_sanitize_scalar(g_conf_tex.Load(int3(cx, cy, 0))));

    float2 prev_px = (float2(gid.xy) + 0.5) - flow;
    float2 prev_uv = prev_px * inv_dim;
    bool   in_b    = (prev_px.x >= 0.5 && prev_px.x <= dims.x - 0.5 &&
                      prev_px.y >= 0.5 && prev_px.y <= dims.y - 0.5);

    if (!in_b || conf < 0.15) {
        g_out_color[gid.xy]   = au2_sanitize_hdr_color(curr);
        g_out_moments[gid.xy] = float4(luma_c, luma_c * luma_c, 1.0, 0.05);
        return;
    }

    float3 m1_ycc  = float3(0.0, 0.0, 0.0);
    float3 m2_ycc  = float3(0.0, 0.0, 0.0);
    float  m1_luma = 0.0;
    float  a_min   = 1.0;
    float  a_max   = 0.0;

    [unroll]
    for (int dy = -1; dy <= 1; ++dy) {
        [unroll]
        for (int dx = -1; dx <= 1; ++dx) {
            float4 n = au2_sanitize_hdr_color(g_curr_color.Load(int3(clamp(cx + dx, 0, maxx), clamp(cy + dy, 0, maxy), 0)));
            n.rgb *= g_gain;
            float3 ycc = rgb_to_ycocg(n.rgb);
            m1_ycc  += ycc;
            m2_ycc  += ycc * ycc;
            m1_luma += au2_luma(n.rgb);
            a_min    = min(a_min, n.a);
            a_max    = max(a_max, n.a);
        }
    }

    m1_ycc  *= (1.0 / 9.0);
    m2_ycc  *= (1.0 / 9.0);
    m1_luma *= (1.0 / 9.0);
    float3 sigma_ycc = sqrt(max(m2_ycc - m1_ycc * m1_ycc, 0.0));
    float  gamma     = clamp(g_clamp_sigma, 0.5, 4.0);
    float3 box_min   = m1_ycc - gamma * sigma_ycc;
    float3 box_max   = m1_ycc + gamma * sigma_ycc;

    float4 hist_c = au2_sanitize_hdr_color(g_hist_color.SampleLevel(g_samp_lin, prev_uv, 0.0));
    float4 hist_m = au2_sanitize_hdr(g_hist_moments.SampleLevel(g_samp_lin, prev_uv, 0.0));

    if (g_deflicker_local > 0.001) {
        // Unified Rec.709 luminance for both history and current neighborhood (zero drift on pure primaries / HDR)
        float h_y = max(au2_luma(hist_c.rgb), 1e-4);
        float c_y = max(m1_luma, 1e-4);
        float ratio = clamp(h_y / c_y, 0.75, 1.35);
        // Only pull small global-like shifts, never kill large motion contrast
        float small_shift = saturate(1.0 - abs(ratio - 1.0) * 2.5);
        float loc_gain = lerp(1.0, ratio, saturate(g_deflicker_local) * small_shift * conf);
        curr.rgb *= loc_gain;
        luma_c = au2_luma(curr.rgb);
    }

    float3 hist_ycc   = rgb_to_ycocg(hist_c.rgb);
    float3 clamped_yc = clamp(hist_ycc, box_min, box_max);
    float  clamp_dist = length(hist_ycc - clamped_yc);
    float4 hist_clean = float4(ycocg_to_rgb(clamped_yc), clamp(hist_c.a, a_min, a_max));

    float disocc_keep = exp(-clamp_dist * 4.0) * conf;
    float prev_len    = clamp(hist_m.z, 0.0, max(g_max_history, 1.0));
    float new_len     = min(prev_len * disocc_keep + 1.0, max(g_max_history, 1.0));

    float alpha_min   = lerp(0.85, 0.05, saturate(g_temporal_strength));
    float alpha       = max(alpha_min, 1.0 / max(new_len, 1.0));

    float4 out_c      = lerp(hist_clean, curr, alpha);
    float  m1_new     = lerp(hist_m.x, luma_c, alpha);
    float  m2_new     = lerp(hist_m.y, luma_c * luma_c, alpha);
    float  var_temp   = max(m2_new - m1_new * m1_new, 0.0);

    float  var_spat   = sigma_ycc.x * sigma_ycc.x;
    float  var_blend  = (new_len < 4.0) ? max(var_temp, var_spat) : var_temp;

    g_out_color[gid.xy]   = au2_sanitize_hdr_color(out_c);
    g_out_moments[gid.xy] = au2_sanitize_hdr(float4(m1_new, m2_new, new_len, var_blend));
}

[numthreads(16, 16, 1)]
void cs_svgf_atrous(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    int maxx = max((int)g_width  - 1, 0);
    int maxy = max((int)g_height - 1, 0);
    int cx   = (int)gid.x;
    int cy   = (int)gid.y;
    int step = max((int)g_step_size, 1);

    float4 c_center = au2_sanitize_hdr_color(g_curr_color.Load(int3(cx, cy, 0)));
    float4 m_center = au2_sanitize_hdr(g_hist_moments.Load(int3(cx, cy, 0)));

    if (g_spatial_strength <= 0.001) {
        g_out_color[gid.xy]   = c_center;
        g_out_moments[gid.xy] = m_center;
        return;
    }

    float var_filt = 0.0;
    static const float kGauss3[9] = {
        1.0 / 16.0, 2.0 / 16.0, 1.0 / 16.0,
        2.0 / 16.0, 4.0 / 16.0, 2.0 / 16.0,
        1.0 / 16.0, 2.0 / 16.0, 1.0 / 16.0
    };
    uint gi = 0u;
    [unroll]
    for (int gy = -1; gy <= 1; ++gy) {
        [unroll]
        for (int gx = -1; gx <= 1; ++gx) {
            float vn = max(au2_sanitize_scalar(g_hist_moments.Load(int3(clamp(cx + gx, 0, maxx), clamp(cy + gy, 0, maxy), 0)).w), 0.0);
            var_filt += vn * kGauss3[gi];
            gi += 1u;
        }
    }

    float luma_c   = au2_luma(c_center.rgb);
    float3 ycc_c   = rgb_to_ycocg(c_center.rgb);
    float phi_luma = max(g_sigma_luma, 0.05) * sqrt(max(var_filt, 1e-5)) + 0.015;
    float phi_chrm = max(g_sigma_chroma, 0.02);

    static const float kB3[5] = { 1.0 / 16.0, 1.0 / 4.0, 3.0 / 8.0, 1.0 / 4.0, 1.0 / 16.0 };

    float4 sum_c   = c_center;
    float  sum_v   = var_filt;
    float  sum_w   = 1.0;

    [unroll]
    for (int dy = -2; dy <= 2; ++dy) {
        float ky = kB3[dy + 2];
        [unroll]
        for (int dx = -2; dx <= 2; ++dx) {
            if (dx == 0 && dy == 0) continue;
            float kx = kB3[dx + 2];

            int sx = clamp(cx + dx * step, 0, maxx);
            int sy = clamp(cy + dy * step, 0, maxy);

            float4 c_q = au2_sanitize_hdr_color(g_curr_color.Load(int3(sx, sy, 0)));
            float  v_q = max(au2_sanitize_scalar(g_hist_moments.Load(int3(sx, sy, 0)).w), 0.0);

            float  luma_q = au2_luma(c_q.rgb);
            float3 ycc_q  = rgb_to_ycocg(c_q.rgb);
            float  d_luma = abs(luma_c - luma_q) / phi_luma;
            float2 d_chrm = (ycc_c.yz - ycc_q.yz) / phi_chrm;
            float  d_alph = abs(c_center.a - c_q.a) * 8.0;

            float w_edge  = exp(-d_luma - dot(d_chrm, d_chrm) - d_alph);
            float w       = (kx * ky) * w_edge;

            sum_c += c_q * w;
            sum_v += v_q * (w * w);
            sum_w += w;
        }
    }

    float  inv_w   = 1.0 / max(sum_w, 1e-5);
    float4 filt_c  = sum_c * inv_w;
    float  filt_v  = sum_v * (inv_w * inv_w);
    float4 blended = lerp(c_center, filt_c, saturate(g_spatial_strength));

    g_out_color[gid.xy]   = au2_sanitize_hdr_color(blended);
    g_out_moments[gid.xy] = au2_sanitize_hdr(float4(m_center.x, m_center.y, m_center.z, filt_v));
}
