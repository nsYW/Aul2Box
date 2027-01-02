// TextVec.aux2 - 2D Vector Fill & Stroke HDR Pixel Shader (ps_5_0)
// Supports Solid, Linear Gradient (up to 8 stops), Radial Gradient (up to 8 stops),
// and premultiplied HDR FP16 output with IEEE-754 finiteness sanitization.
#include "vec_common.hlsli"

struct VecVSOut {
    float4 clip_pos : SV_Position;
    float2 local    : TEXCOORD0;
    float4 color    : COLOR0;
};

float sv_get_stop_offset(uint idx) {
    uint v = idx >> 2u;
    uint c = idx & 3u;
    float4 pack = (v == 0u) ? g_stop_offsets[0] : g_stop_offsets[1];
    if (c == 0u) return pack.x;
    if (c == 1u) return pack.y;
    if (c == 2u) return pack.z;
    return pack.w;
}

float sv_apply_spread(float t, uint spread_mode) {
    if (!sv_isfinite1(t)) t = 0.0;
    if (spread_mode == 1u) {
        float m = abs(fmod(t, 2.0));
        return (m > 1.0) ? (2.0 - m) : m;
    } else if (spread_mode == 2u) {
        return frac(t);
    }
    return saturate(t);
}

float4 sv_eval_gradient(float t, uint count) {
    uint n = clamp(count, 1u, 8u);
    if (n == 1u) return g_stop_colors[0];

    float prev_off = sv_get_stop_offset(0u);
    float4 prev_col = g_stop_colors[0];
    if (t <= prev_off) return prev_col;

    [unroll]
    for (uint i = 1u; i < 8u; ++i) {
        if (i >= n) break;
        float cur_off = sv_get_stop_offset(i);
        float4 cur_col = g_stop_colors[i];
        if (t <= cur_off) {
            float span = max(cur_off - prev_off, 1e-6);
            float f = saturate((t - prev_off) / span);
            return lerp(prev_col, cur_col, f);
        }
        prev_off = cur_off;
        prev_col = cur_col;
    }
    return prev_col;
}

float4 psmain(VecVSOut pin) : SV_Target {
    uint paint_mode  = (uint)(max(g_paint_params.x, 0.0) + 0.5);
    uint stop_count  = (uint)(max(g_paint_params.y, 0.0) + 0.5);
    uint spread_mode = (uint)(max(g_paint_params.z, 0.0) + 0.5);

    float4 paint = g_solid_color;

    if (paint_mode == 1u && stop_count > 0u) {
        float2 a = g_grad_geom.xy;
        float2 b = g_grad_geom.zw;
        float2 d = b - a;
        float len2 = max(dot(d, d), 1e-8);
        float t = dot(pin.local - a, d) / len2;
        paint = sv_eval_gradient(sv_apply_spread(t, spread_mode), stop_count);
    } else if (paint_mode == 2u && stop_count > 0u) {
        float2 c = g_grad_geom.xy;
        float r = max(g_grad_extra.x, 1e-5);
        float t = length(pin.local - c) / r;
        paint = sv_eval_gradient(sv_apply_spread(t, spread_mode), stop_count);
    }

    float4 rgba = paint * pin.color;
    float alpha = saturate(rgba.a * g_canvas_params.w);
    float hdr   = max(g_canvas_params.z, 0.0);

    // Output premultiplied linear HDR FP16
    float4 out_col = float4(rgba.rgb * hdr * alpha, alpha);
    return au2_sanitize_hdr_color(out_col);
}
