// TextVec.aux2 - Resolution-Independent 4-Channel MTSDF Typography Pixel Shader (ps_5_0)
// Features:
//  - Crisp fwidth()-adaptive AA from 0.1x to 100x zoom (zero staircasing!)
//  - Sharp corners via median(R, G, B)
//  - Smooth round outer glow & soft drop shadow via true Euclidean SDF (A channel)
//  - Dual-color gradient outline, subtle top-lit bevel shading, HDR emission, COLR emoji tint
#include "vec_common.hlsli"

cbuffer CBMtsdfDraw : register(b0) {
    float4 g_screen_info;
    float4 g_fill_color;
    float4 g_outline_color1;
    float4 g_outline_color2;
    float4 g_glow_color;
    float4 g_shadow_color;
    float4 g_style_params;
    float4 g_pass_params;
};

Texture2D<float4> g_atlas : register(t0);
SamplerState      g_samp  : register(s0);

struct GlyphVSOut {
    float4 clip_pos : SV_Position;
    float2 uv       : TEXCOORD0;
    float2 glyph_uv : TEXCOORD1;
    float4 tint     : COLOR0;
    float  use_tint : TEXCOORD2;
};

float4 psmain(GlyphVSOut pin) : SV_Target {
    float4 mtsdf = g_atlas.Sample(g_samp, pin.uv);
    if (!all(sv_isfinite4(mtsdf))) discard;

    float2 unit_range = float2(max(g_screen_info.w, 1.0), max(g_screen_info.w, 1.0)) / max(g_screen_info.z, 64.0);
    float2 fw = fwidth(pin.uv);
    fw = sv_isfinite2(fw) ? max(fw, float2(1e-6, 1e-6)) : float2(1e-3, 1e-3);
    float2 screen_tex_size = 1.0 / fw;
    float  screen_px_range = clamp(0.5 * dot(unit_range, screen_tex_size), 1.0, 2048.0);

    float bias    = g_style_params.w;
    float sd_med  = sv_median3(mtsdf.r, mtsdf.g, mtsdf.b) - 0.5 + bias;
    float sd_true = mtsdf.a - 0.5 + bias;

    uint pass_mode = (uint)(max(g_pass_params.x, 0.0) + 0.5);
    float char_alpha = saturate(pin.tint.a);
    if (char_alpha < 1e-4) discard;

    if (pass_mode == 0u) {
        // PASS 0: Soft Drop Shadow (uses true Euclidean SDF A for circular soft blur!)
        float sh_op = saturate(g_shadow_color.a) * char_alpha;
        if (sh_op < 1e-4) discard;
        float soft = max(g_style_params.z, 0.5 / max(screen_px_range, 1.0));
        float sh_a = smoothstep(-soft, soft, sd_true) * sh_op;
        if (sh_a < 1e-4) discard;
        return au2_sanitize_hdr_color(float4(g_shadow_color.rgb * sh_a, sh_a));
    }

    if (pass_mode == 1u) {
        // PASS 1: Smooth HDR Outer Glow (uses true Euclidean SDF A!)
        float glow_r   = g_glow_color.a;
        float glow_int = g_style_params.y;
        if (glow_r < 1e-4 || glow_int < 1e-4) discard;
        float g_dist = max(-sd_true, 0.0);
        float g_fall = exp(-3.2 * (g_dist / max(glow_r, 1e-4))) * smoothstep(glow_r, 0.0, g_dist);
        float ga = saturate(g_fall) * char_alpha;
        if (ga < 1e-4) discard;
        float3 grgb = g_glow_color.rgb * glow_int * ga;
        return au2_sanitize_hdr_color(float4(grgb, ga * saturate(glow_int)));
    }

    float fill_cov = saturate(sd_med * screen_px_range + 0.5);

    float3 base_rgb = (pin.use_tint > 0.5) ? pin.tint.rgb : g_fill_color.rgb;
    float  base_a   = (pin.use_tint > 0.5) ? char_alpha   : (g_fill_color.a * char_alpha);

    // Subtle analytical inner bevel using SDF gradient (enabled for foreground typography)
    float bevel_str = g_outline_color2.a;
    if (bevel_str > 1e-3 && pin.use_tint < 0.5) {
        float2 grad = float2(ddx(sd_true), ddy(sd_true));
        float gl = length(grad);
        if (gl > 1e-5) {
            float2 n2 = grad / gl;
            float lit = dot(n2, normalize(float2(-0.6, -0.8)));
            float rim = smoothstep(0.18, 0.0, abs(sd_true));
            base_rgb *= max(1.0 + bevel_str * 0.45 * lit * rim, 0.0);
        }
    }

    float hdr = max(g_style_params.x, 0.0);
    float4 fill_pm = float4(base_rgb * hdr * (fill_cov * base_a), fill_cov * base_a);

    float out_w = g_outline_color1.a;
    if (out_w > 1e-4 && pin.use_tint < 0.5) {
        float out_sd  = sd_med + out_w;
        float out_cov = saturate(out_sd * screen_px_range + 0.5) * char_alpha;
        float3 out_rgb = lerp(g_outline_color1.rgb, g_outline_color2.rgb, saturate(pin.glyph_uv.y));
        float4 out_pm  = float4(out_rgb * hdr * out_cov, out_cov);

        float4 comp;
        comp.rgb = fill_pm.rgb + out_pm.rgb * (1.0 - fill_pm.a);
        comp.a   = fill_pm.a   + out_pm.a   * (1.0 - fill_pm.a);
        if (comp.a < 1e-4) discard;
        return au2_sanitize_hdr_color(comp);
    }

    if (fill_pm.a < 1e-4) discard;
    return au2_sanitize_hdr_color(fill_pm);
}
