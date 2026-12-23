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
    float g_pad0;
    float g_pad1;
    float g_pad2;
};

Texture2D<float4>   g_curr_color : register(t0);
Texture2D<float4>   g_prev_color : register(t1);
Texture2D<float2>   g_flow_tex   : register(t2);
Texture2D<float>    g_conf_tex   : register(t3);
SamplerState        g_samp_lin   : register(s0);

RWTexture2D<float4> g_dst_color  : register(u0);

[numthreads(16, 16, 1)]
void cs_flow_retime_mosh(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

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
        float  t    = saturate(g_blend_t);
        float2 v    = au2_sanitize_vec2(g_flow_tex.Load(int3(cx, cy, 0)));
        float  conf = saturate(au2_sanitize_scalar(g_conf_tex.Load(int3(cx, cy, 0))));

        float2 uv0  = (p_c - t * v) * inv_dim;
        float2 uv1  = (p_c + (1.0 - t) * v) * inv_dim;

        float4 c0   = au2_sanitize_hdr_color(g_prev_color.SampleLevel(g_samp_lin, uv0, 0.0));
        float4 c1   = au2_sanitize_hdr_color(g_curr_color.SampleLevel(g_samp_lin, uv1, 0.0));

        float in0   = step(0.0, uv0.x) * step(uv0.x, 1.0) * step(0.0, uv0.y) * step(uv0.y, 1.0);
        float in1   = step(0.0, uv1.x) * step(uv1.x, 1.0) * step(0.0, uv1.y) * step(uv1.y, 1.0);

        float w0    = (1.0 - t) * lerp(0.05, 1.0, in0);
        float w1    = t         * lerp(0.05, 1.0, in1);

        float4 flow_interp = (w0 + w1 > 1e-5) ? ((c0 * w0 + c1 * w1) / (w0 + w1)) : lerp(c0, c1, t);
        float4 c_prev_raw  = au2_sanitize_hdr_color(g_prev_color.Load(int3(cx, cy, 0)));
        float4 dissolve    = lerp(c_prev_raw, c_curr, t);

        float4 out_c = lerp(dissolve, flow_interp, saturate(conf * 1.35 + 0.15));
        g_dst_color[gid.xy] = au2_sanitize_hdr_color(out_c);
        return;
    }

    uint blk = (uint)clamp(round(g_block_size), 1.0, 64.0);
    int  fx  = cx;
    int  fy  = cy;
    if (blk > 1u) {
        uint bx = (gid.x / blk) * blk + (blk >> 1u);
        uint by = (gid.y / blk) * blk + (blk >> 1u);
        fx = min((int)bx, max((int)g_width  - 1, 0));
        fy = min((int)by, max((int)g_height - 1, 0));
    }

    float2 v_mosh = au2_sanitize_vec2(g_flow_tex.Load(int3(fx, fy, 0)));
    float  v_mag  = length(v_mosh);
    if (v_mag < g_motion_thresh) {
        v_mosh = float2(0.0, 0.0);
    }

    float2 adv_uv = (p_c - v_mosh * g_advect_scale) * inv_dim;
    float4 c_adv  = au2_sanitize_hdr_color(g_prev_color.SampleLevel(g_samp_lin, adv_uv, 0.0));

    float refresh = saturate(g_refresh_rate);
    float4 out_m  = lerp(c_adv, c_curr, refresh);
    g_dst_color[gid.xy] = au2_sanitize_hdr_color(out_m);
}
