#ifndef AUL2_FRONTIER_COMMON_HLSLI
#define AUL2_FRONTIER_COMMON_HLSLI

// Shared SM5.0 (fxc /WX /Ges /O3) Frontier Graphics Library for Aul2Box .aux2 Plugins
//  - IEEE-754 binary32 finite sanitizers
//  - Jimenez Temporal IGN (5.588238 scroll), Roberts R2, NVIDIA 64x64x16 STBN sampling, Triangular-PDF dither
//  - Official Khronos PBR Neutral (2024) + exact non-transposed AgX (Linear & sRGB, premul-safe)
//  - Turquin (2019) + Fdez-Aguera (2019) Multi-Scattering GGX direct & IBL energy conservation
//  - Wave-free 32-bank conflict-free LDS indexing macro

static const float AU2F_PI     = 3.14159265358979323846f;
static const float AU2F_INV_PI = 0.31830988618379067154f;
static const float AU2F_TWO_PI = 6.28318530717958647692f;
static const float AU2F_R2_A1  = 0.7548776662466928f;
static const float AU2F_R2_A2  = 0.5698402909980533f;

#define AU2_BANK_PAD(idx) ((idx) + ((idx) >> 5u))

bool au2f_isfinite1(float v) {
    return (asuint(v) & 0x7F800000u) != 0x7F800000u;
}

bool2 au2f_isfinite2(float2 v) {
    return (asuint(v) & 0x7F800000u) != 0x7F800000u;
}

bool3 au2f_isfinite3(float3 v) {
    return (asuint(v) & 0x7F800000u) != 0x7F800000u;
}

bool4 au2f_isfinite4(float4 v) {
    return (asuint(v) & 0x7F800000u) != 0x7F800000u;
}

float au2f_sanitize_f32(float v, float fallback) {
    return au2f_isfinite1(v) ? clamp(v, -65000.0f, 65000.0f) : fallback;
}

float2 au2f_sanitize_vec2(float2 v) {
    v = au2f_isfinite2(v) ? v : float2(0.0f, 0.0f);
    return clamp(v, -65000.0f, 65000.0f);
}

float3 au2f_sanitize_rgb(float3 c) {
    c = au2f_isfinite3(c) ? c : float3(0.0f, 0.0f, 0.0f);
    return clamp(c, 0.0f, 65000.0f);
}

float4 au2f_sanitize_hdr_color(float4 c) {
    c = au2f_isfinite4(c) ? c : float4(0.0f, 0.0f, 0.0f, 0.0f);
    c.rgb = clamp(c.rgb, 0.0f, 65000.0f);
    c.a   = saturate(c.a);
    return c;
}

float au2f_luma(float3 rgb) {
    return dot(max(rgb, 0.0f), float3(0.2126f, 0.7152f, 0.0722f));
}

float3 au2f_linear_to_srgb(float3 c) {
    c = max(c, 0.0f);
    float3 lo = c * 12.92f;
    float3 hi = 1.055f * pow(max(c, 1e-6f), 1.0f / 2.4f) - 0.055f;
    return (c <= 0.0031308f) ? lo : hi;
}

float3 au2f_srgb_to_linear(float3 c) {
    c = max(c, 0.0f);
    float3 lo = c / 12.92f;
    float3 hi = pow(max((c + 0.055f) / 1.055f, 0.0f), 2.4f);
    return (c <= 0.04045f) ? lo : hi;
}

// Jimenez Temporal Interleaved Gradient Noise (SIGGRAPH 2014 + 5.588238 scroll)
float au2_ign_temporal(float2 px, uint frame_idx) {
    float  f = (float)(frame_idx & 63u);
    float2 p = px + 5.588238f * f;
    return frac(52.9829189f * frac(0.06711056f * p.x + 0.00583715f * p.y));
}

// Martin Roberts R2 low-discrepancy 2D sequence with Cranley-Patterson blue-noise shift
float2 au2_r2_sample(uint sample_idx, float2 blue_seed) {
    float n = (float)(sample_idx + 1u);
    return frac(blue_seed + float2(AU2F_R2_A1 * n, AU2F_R2_A2 * n));
}

// Compact 64x64x16 R8_UNORM STBN Texture3D sampling (64 KB L1-resident)
float au2_stbn_sample_r8(Texture3D<float> stbn_tex, uint2 px, uint frame_idx) {
    int4 tc = int4((int)(px.x & 63u), (int)(px.y & 63u), (int)(frame_idx & 15u), 0);
    return stbn_tex.Load(tc);
}

float2 au2_stbn_sample_vec2(Texture3D<float> stbn_tex, uint2 px, uint frame_idx) {
    float u = au2_stbn_sample_r8(stbn_tex, px, frame_idx);
    float v = au2_stbn_sample_r8(stbn_tex, px + uint2(37u, 17u), frame_idx + 7u);
    return float2(u, v);
}

float au2_stbn_or_ign(Texture3D<float> stbn_tex, uint has_stbn, uint2 px, uint frame_idx) {
    float res = au2_ign_temporal(float2(px), frame_idx);
    if (has_stbn != 0u) {
        res = au2_stbn_sample_r8(stbn_tex, px, frame_idx);
    }
    return res;
}

// Triangular-PDF dither remap in [-1, 1] (zero noise floor bias)
float au2_tri_pdf(float u) {
    float o = saturate(u) * 2.0f - 1.0f;
    float s = (o >= 0.0f) ? 1.0f : -1.0f;
    return s * (1.0f - sqrt(max(1.0f - abs(o), 0.0f)));
}

// Official Khronos PBR Neutral (May 2024): Linear HDR -> Linear [0, 1]
float3 au2_tonemap_pbr_neutral_linear(float3 color) {
    color = au2f_sanitize_rgb(color);
    const float startCompression = 0.8f - 0.04f;
    const float desaturation     = 0.15f;

    float x = min(color.r, min(color.g, color.b));
    float offset = (x < 0.08f) ? (x - 6.25f * x * x) : 0.04f;
    color -= offset;

    float peak = max(color.r, max(color.g, color.b));
    if (peak < startCompression) {
        return saturate(color);
    }

    const float d = 1.0f - startCompression;
    float newPeak = 1.0f - d * d / (peak + d - startCompression);
    color *= newPeak / max(peak, 1e-6f);

    float g = 1.0f - 1.0f / (desaturation * (peak - newPeak) + 1.0f);
    return saturate(lerp(color, float3(newPeak, newPeak, newPeak), g));
}

float3 au2_tonemap_pbr_neutral_srgb(float3 color) {
    return au2f_linear_to_srgb(au2_tonemap_pbr_neutral_linear(color));
}

float3 au2f_agx_contrast_poly(float3 x) {
    float3 x2 = x * x;
    float3 x4 = x2 * x2;
    return + 15.5f    * x4 * x2
           - 40.14f   * x4 * x
           + 31.96f   * x4
           - 6.868f   * x2 * x
           + 0.4298f  * x2
           + 0.1191f  * x
           - 0.00232f;
}

// Exact non-transposed AgX: Linear HDR -> display sRGB [0, 1]
float3 au2_tonemap_agx_srgb(float3 rgb, bool punchy) {
    rgb = au2f_sanitize_rgb(rgb);

    static const float3x3 AGX_INSET = float3x3(
        0.842479062253094f,  0.0784335999999992f, 0.0792237451477643f,
        0.0423282422610123f, 0.878468636469772f,  0.0791661274605434f,
        0.0423756549057051f, 0.0784336f,          0.879142973793104f
    );
    static const float3x3 AGX_OUTSET = float3x3(
         1.19687900512017f,   -0.0980208811401368f, -0.0990297440797205f,
        -0.0528968517574562f,  1.15190312990417f,   -0.0989611768448433f,
        -0.0529716355144438f, -0.0980434501171241f,  1.15107367264116f
    );
    static const float min_ev = -12.47393f;
    static const float max_ev =   4.026069f;

    float3 val = mul(AGX_INSET, rgb);
    val = clamp(log2(max(val, 1e-10f)), min_ev, max_ev);
    val = (val - min_ev) / (max_ev - min_ev);
    val = au2f_agx_contrast_poly(val);

    if (punchy) {
        float lum = au2f_luma(val);
        val = pow(max(val, 0.0f), float3(1.35f, 1.35f, 1.35f));
        val = max(lum + 1.35f * (val - lum), 0.0f);
    }

    val = mul(AGX_OUTSET, val);
    return saturate(val);
}

// Exact non-transposed AgX: Linear HDR -> Linear [0, 1]
float3 au2_tonemap_agx_linear(float3 rgb, bool punchy) {
    float3 srgb_val = au2_tonemap_agx_srgb(rgb, punchy);
    return saturate(pow(max(srgb_val, 0.0f), float3(2.2f, 2.2f, 2.2f)));
}

// Premultiplied-alpha safe tone map: mode 0=Pass, 1=AgX, 2=AgX Punchy, 3=Khronos PBR Neutral
float3 au2_tonemap_premul_linear(float3 premul_rgb, float alpha, uint mode) {
    float3 out_c = au2f_sanitize_rgb(premul_rgb);
    if (mode != 0u) {
        float a = saturate(alpha);
        if (a <= 1e-5f) {
            out_c = float3(0.0f, 0.0f, 0.0f);
        } else {
            float3 straight = out_c / a;
            if (mode == 1u)      out_c = au2_tonemap_agx_linear(straight, false) * a;
            else if (mode == 2u) out_c = au2_tonemap_agx_linear(straight, true)  * a;
            else if (mode == 3u) out_c = au2_tonemap_pbr_neutral_linear(straight) * a;
        }
    }
    return out_c;
}

float3 au2_tonemap_premul_srgb(float3 premul_rgb, float alpha, uint mode) {
    float3 out_c = au2f_sanitize_rgb(premul_rgb);
    if (mode != 0u) {
        float a = saturate(alpha);
        if (a <= 1e-5f) {
            out_c = float3(0.0f, 0.0f, 0.0f);
        } else {
            float3 straight = out_c / a;
            if (mode == 1u)      out_c = au2_tonemap_agx_srgb(straight, false) * a;
            else if (mode == 2u) out_c = au2_tonemap_agx_srgb(straight, true)  * a;
            else if (mode == 3u) out_c = au2_tonemap_pbr_neutral_srgb(straight) * a;
        }
    }
    return out_c;
}

// Fresnel Schlick
float3 au2_fresnel_schlick(float cos_theta, float3 f0) {
    float x  = saturate(1.0f - cos_theta);
    float x2 = x * x;
    return f0 + (1.0f - f0) * (x2 * x2 * x);
}

// Zero-LUT Analytical Karis / Lazarov GGX Directional Albedo (scale, bias)
float2 au2_env_brdf_approx(float roughness, float NdotV) {
    const float4 c0 = float4(-1.0f, -0.0275f, -0.572f,  0.022f);
    const float4 c1 = float4( 1.0f,  0.0425f,  1.040f, -0.040f);
    float4 r = roughness * c0 + c1;
    float a004 = min(r.x * r.x, exp2(-9.28f * NdotV)) * r.x + r.y;
    return float2(-1.04f, 1.04f) * a004 + r.zw;
}

// Turquin (2019) + Fdez-Aguera (2019) Energy-Conserving Multi-Scattering GGX IBL & Direct Multiplier
void au2_multiscatter_ibl(
    float3 F0, float3 diff_albedo, float roughness, float NdotV,
    float3 env_spec, float3 env_irrad,
    out float3 out_spec, out float3 out_diff, out float3 out_direct_ms)
{
    float2 dfg  = au2_env_brdf_approx(roughness, NdotV);
    float  Ess  = clamp(dfg.x + dfg.y, 0.05f, 1.0f);
    float  Ems  = 1.0f - Ess;
    float3 Favg = F0 + (1.0f - F0) * (1.0f / 21.0f);

    float3 FssEss = F0 * dfg.x + dfg.y;
    float3 Fms    = (FssEss * Favg) / max(1.0f - Ems * Favg, 1e-4f);
    float3 Edss   = max(1.0f - (FssEss + Fms * Ems), 0.0f);

    out_direct_ms = 1.0f + F0 * (1.0f / Ess - 1.0f);
    out_spec      = FssEss * env_spec + (Fms * Ems) * env_irrad;
    out_diff      = diff_albedo * Edss * env_irrad;
}

// Isotropic GGX NDF & Height-Correlated Smith Visibility
float au2_ggx_d(float NdotH, float alpha_r) {
    float a2 = max(alpha_r * alpha_r, 1e-4f);
    float d  = (NdotH * a2 - NdotH) * NdotH + 1.0f;
    return a2 / max(AU2F_PI * d * d, 1e-7f);
}

float au2_ggx_v_correlated(float NdotV, float NdotL, float alpha_r) {
    float a2 = max(alpha_r * alpha_r, 1e-4f);
    float gv = NdotL * sqrt(NdotV * (NdotV - NdotV * a2) + a2);
    float gl = NdotV * sqrt(NdotL * (NdotL - NdotL * a2) + a2);
    return 0.5f / max(gv + gl, 1e-5f);
}

// Direct Multi-Scattering GGX BRDF evaluation (returns f_r * NdotL)
float3 au2_eval_ms_ggx_direct(
    float3 N, float3 V, float3 L,
    float3 diff_albedo, float3 F0, float roughness, float3 direct_ms)
{
    float NdotL = saturate(dot(N, L));
    if (NdotL <= 1e-5f) return float3(0.0f, 0.0f, 0.0f);
    float NdotV = max(dot(N, V), 1e-4f);
    float3 H    = normalize(V + L);
    float NdotH = saturate(dot(N, H));
    float LdotH = saturate(dot(L, H));

    float alpha_r = max(roughness * roughness, 0.002f);
    float  D = au2_ggx_d(NdotH, alpha_r);
    float  G = au2_ggx_v_correlated(NdotV, NdotL, alpha_r);
    float3 F = au2_fresnel_schlick(LdotH, F0);

    float3 spec = (D * G) * F * direct_ms;
    float3 diff = diff_albedo * AU2F_INV_PI * max(1.0f - F, 0.0f);
    return (diff + spec) * NdotL;
}

#endif
