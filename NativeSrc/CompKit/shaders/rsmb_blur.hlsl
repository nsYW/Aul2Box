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
};

Texture2D<float4>   g_src_color : register(t0);
Texture2D<float2>   g_flow_tex  : register(t1);
Texture2D<float>    g_conf_tex  : register(t2);
SamplerState        g_samp_lin  : register(s0);
RWTexture2D<float4> g_dst_color : register(u0);

[numthreads(16, 16, 1)]
void cs_rsmb_blur(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    float2 dims    = max(float2((float)g_width, (float)g_height), float2(1.0, 1.0));
    float2 inv_dim = 1.0 / dims;
    float2 p_c     = float2(gid.xy) + 0.5;
    int    maxx    = max((int)g_width  - 1, 0);
    int    maxy    = max((int)g_height - 1, 0);
    int    cx      = (int)gid.x;
    int    cy      = (int)gid.y;

    float4 c_center = au2_sanitize_hdr_color(g_src_color.Load(int3(cx, cy, 0)));
    float2 v_raw    = au2_sanitize_vec2(g_flow_tex.Load(int3(cx, cy, 0)));
    float  conf_c   = saturate(au2_sanitize_scalar(g_conf_tex.Load(int3(cx, cy, 0))));

    if (g_viz_mode == 1u) {
        float mag = length(v_raw);
        float ang = atan2(v_raw.y, v_raw.x) * (1.0 / SCOMP_TWO_PI) + 0.5;
        float val = saturate(mag / max(g_max_blur_px * 0.25, 4.0));
        float3 rgb = au2_hsv_to_rgb(ang, 0.92, val);
        g_dst_color[gid.xy] = au2_sanitize_hdr_color(float4(rgb, 1.0));
        return;
    }
    if (g_viz_mode == 2u) {
        g_dst_color[gid.xy] = float4(conf_c, conf_c, conf_c, 1.0);
        return;
    }

    float2 v_dom = v_raw;
    float  v_dom_sq = dot(v_raw, v_raw);
    [unroll]
    for (int oy = -2; oy <= 2; oy += 2) {
        [unroll]
        for (int ox = -2; ox <= 2; ox += 2) {
            if (ox == 0 && oy == 0) continue;
            float2 vn = au2_sanitize_vec2(g_flow_tex.Load(int3(clamp(cx + ox, 0, maxx), clamp(cy + oy, 0, maxy), 0)));
            float  nsq = dot(vn, vn);
            if (nsq > v_dom_sq) {
                v_dom_sq = nsq;
                v_dom    = vn;
            }
        }
    }

    float2 vel_c   = v_raw * g_shutter_scale;
    float2 vel_dom = v_dom * g_shutter_scale;

    float len_c   = length(vel_c);
    float len_dom = length(vel_dom);
    if (len_c > g_max_blur_px && len_c > 1e-5)     vel_c   *= (g_max_blur_px / len_c);
    if (len_dom > g_max_blur_px && len_dom > 1e-5) vel_dom *= (g_max_blur_px / len_dom);

    len_c   = length(vel_c);
    len_dom = length(vel_dom);

    if (len_dom < 0.15) {
        g_dst_color[gid.xy] = c_center;
        return;
    }

    float2 vel_eff = (len_c > 0.25 * len_dom) ? vel_c : vel_dom;
    float  len_eff = length(vel_eff);
    uint   half_n  = clamp(g_samples, 2u, 24u);

    float jitter = au2_ign(float2(gid.xy) + float2((float)(g_frame & 63u) * 5.588238, (float)(g_frame & 63u) * 3.14159)) - 0.5;

    float w_center = max(g_center_weight, 0.25) / max(len_c, 1.0) + (1.0 - conf_c) * 0.5;
    float4 acc     = c_center * w_center;
    float  w_sum   = w_center;

    float inv_n = 1.0 / (float)half_n;

    for (uint i = 1u; i <= half_n; ++i) {
        float t_base = ((float)i + jitter * 0.65) * inv_n * 0.5;

        [unroll]
        for (int dir = -1; dir <= 1; dir += 2) {
            float  t      = (float)dir * t_base;
            float2 off_px = vel_eff * t;
            float2 s_uv   = (p_c + off_px) * inv_dim;

            float4 c_s    = au2_sanitize_hdr_color(g_src_color.SampleLevel(g_samp_lin, s_uv, 0.0));
            float2 v_s    = au2_sanitize_vec2(g_flow_tex.SampleLevel(g_samp_lin, s_uv, 0.0)) * g_shutter_scale;
            float  conf_s = saturate(au2_sanitize_scalar(g_conf_tex.SampleLevel(g_samp_lin, s_uv, 0.0)));

            float dist    = abs(t) * len_eff;
            float v_s_len = min(length(v_s), g_max_blur_px);

            float fg_reach = saturate((v_s_len - dist + 1.0) * 0.5);
            float bg_reach = saturate((len_c   - dist + 1.0) * 0.5);
            float w_vel    = max(fg_reach, bg_reach);

            float w_shutter = 1.0 - 0.35 * (t_base * 2.0);
            float w         = w_vel * w_shutter * lerp(0.4, 1.0, conf_s);

            acc   += c_s * w;
            w_sum += w;
        }
    }

    float4 result = (w_sum > 1e-5) ? (acc / w_sum) : c_center;
    g_dst_color[gid.xy] = au2_sanitize_hdr_color(result);
}
