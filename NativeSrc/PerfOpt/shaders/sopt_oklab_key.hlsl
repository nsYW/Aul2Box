// PerfOpt.aux2 - Fast Perceptual Oklab Chroma Keyer + Luminance-Preserving Edge Despill + LDS Matte Refine
// Entry points: cs_oklab_key, cs_matte_refine

#include "sopt_common.hlsli"

cbuffer CBOklabKey : register(b0) {
    uint   g_width;
    uint   g_height;
    uint   g_view_matte;
    float  g_tolerance;
    float  g_softness;
    float  g_despill;
    float  g_feather;
    float  g_choke;
    float4 g_key_rgb;
};

Texture2D<float4>   g_src : register(t0);
RWTexture2D<float4> g_dst : register(u0);

// Bjorn Ottosson exact linear sRGB -> Oklab conversion (safe cbrt, zero negative pow!)
float3 linear_srgb_to_oklab(float3 c) {
    float l = 0.4122214708 * c.r + 0.5363325363 * c.g + 0.0514459929 * c.b;
    float m = 0.2119034982 * c.r + 0.6806995451 * c.g + 0.1073969566 * c.b;
    float s = 0.0883024619 * c.r + 0.2817188376 * c.g + 0.6299787005 * c.b;

    float l_ = au2_cbrt_safe(l);
    float m_ = au2_cbrt_safe(m);
    float s_ = au2_cbrt_safe(s);

    return float3(
        0.2104542553 * l_ + 0.7936177850 * m_ - 0.0040720468 * s_,
        1.9779984951 * l_ - 2.4285922050 * m_ + 0.4505937099 * s_,
        0.0259040371 * l_ + 0.7827717662 * m_ - 0.8086757660 * s_
    );
}

float3 oklab_to_linear_srgb(float3 lab) {
    float l_ = lab.x + 0.3963377774 * lab.y + 0.2158037573 * lab.z;
    float m_ = lab.x - 0.1055613458 * lab.y - 0.0638541728 * lab.z;
    float s_ = lab.x - 0.0894841775 * lab.y - 1.2914855480 * lab.z;

    float l = l_ * l_ * l_;
    float m = m_ * m_ * m_;
    float s = s_ * s_ * s_;

    return float3(
         4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s,
        -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s,
        -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s
    );
}

[numthreads(16, 16, 1)]
void cs_oklab_key(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    float4 src_pm = au2_sanitize_hdr_color(g_src.Load(int3(gid.xy, 0)));
    if (src_pm.a <= 1e-5) {
        g_dst[gid.xy] = (g_view_matte != 0u) ? float4(0.0, 0.0, 0.0, 1.0) : float4(0.0, 0.0, 0.0, 0.0);
        return;
    }

    float3 rgb     = au2_unpremul(src_pm);
    float3 lab_px  = linear_srgb_to_oklab(rgb);
    float3 lab_key = linear_srgb_to_oklab(max(g_key_rgb.rgb, 0.0));

    // Perceptual Oklab chroma-weighted distance (insensitive to moderate uneven lighting!)
    float2 dab = lab_px.yz - lab_key.yz;
    float  dL  = lab_px.x  - lab_key.x;
    float  dist = sqrt(dot(dab, dab) + 0.12 * dL * dL);

    float tol  = max(g_tolerance, 0.001);
    float soft = max(g_softness,  0.001);
    float matte = smoothstep(tol, tol + soft, dist);
    float out_a = src_pm.a * matte;

    // Luminance-preserving Oklab edge despill: suppress projection along key chroma direction!
    float3 out_rgb = rgb;
    if (g_despill > 1e-4) {
        float key_c2 = dot(lab_key.yz, lab_key.yz);
        if (key_c2 > 1e-6) {
            float2 key_dir = lab_key.yz * rsqrt(key_c2);
            float  proj    = dot(lab_px.yz, key_dir);
            if (proj > 0.0) {
                float spill_weight = g_despill * saturate(1.25 - dist / max(tol + soft * 2.0, 0.05));
                float3 despilled_lab = float3(lab_px.x, lab_px.yz - key_dir * (proj * spill_weight));
                out_rgb = max(oklab_to_linear_srgb(despilled_lab), 0.0);
            }
        }
    }

    if (g_view_matte != 0u) {
        g_dst[gid.xy] = float4(out_a, out_a, out_a, 1.0);
    } else {
        g_dst[gid.xy] = au2_sanitize_hdr_color(float4(out_rgb * out_a, out_a));
    }
}

groupshared float4 s_key_tile[20][20];

[numthreads(16, 16, 1)]
void cs_matte_refine(uint3 gid : SV_DispatchThreadID, uint3 gtid : SV_GroupThreadID, uint3 grp : SV_GroupID) {
    uint tid    = gtid.y * 16u + gtid.x;
    int  base_x = (int)(grp.x * 16u) - 2;
    int  base_y = (int)(grp.y * 16u) - 2;
    int  maxx   = max((int)g_width - 1, 0);
    int  maxy   = max((int)g_height - 1, 0);

    for (uint idx = tid; idx < 400u; idx += 256u) {
        uint ly = idx / 20u;
        uint lx = idx - ly * 20u;
        int  sx = clamp(base_x + (int)lx, 0, maxx);
        int  sy = clamp(base_y + (int)ly, 0, maxy);
        s_key_tile[ly][lx] = au2_sanitize_hdr_color(g_src.Load(int3(sx, sy, 0)));
    }

    GroupMemoryBarrierWithGroupSync();

    if (gid.x >= g_width || gid.y >= g_height) return;

    uint cx = gtid.x + 2u;
    uint cy = gtid.y + 2u;
    float4 center = s_key_tile[cy][cx];

    float a_min1 = 1.0;
    float a_max1 = 0.0;
    float a_min2 = 1.0;
    float a_max2 = 0.0;
    float a_sum  = 0.0;
    float w_sum  = 0.0;
    float3 fg_rgb_sum = float3(0.0, 0.0, 0.0);
    float  fg_w_sum   = 0.0;

    float sig = clamp(g_feather * 0.45, 0.35, 3.0);
    float inv_2s2 = 0.5 / (sig * sig);

    [unroll]
    for (int dy = -2; dy <= 2; ++dy) {
        [unroll]
        for (int dx = -2; dx <= 2; ++dx) {
            float4 s = s_key_tile[(uint)((int)cy + dy)][(uint)((int)cx + dx)];
            float a = s.a;
            a_min2 = min(a_min2, a);
            a_max2 = max(a_max2, a);
            if (abs(dx) <= 1 && abs(dy) <= 1) {
                a_min1 = min(a_min1, a);
                a_max1 = max(a_max1, a);
            }
            float d2 = (float)(dx * dx + dy * dy);
            float w = exp(-d2 * inv_2s2);
            a_sum += a * w;
            w_sum += w;
            // Alpha-weighted foreground RGB extension (s.rgb is premultiplied -> s.rgb / s.a is straight RGB)
            float cw = exp(-d2 * 0.5);
            fg_rgb_sum += max(s.rgb, 0.0) * cw;
            fg_w_sum   += a * cw;
        }
    }

    float a_blur = a_sum / max(w_sum, SOPT_EPS);
    float a_base = (g_feather > 1e-4) ? lerp(center.a, a_blur, saturate(g_feather * 0.25)) : center.a;

    // Progressive choke across 3x3 (|choke| in [0..2]) and 5x5 (|choke| in [2..5]),
    // applied on top of feathered alpha so feather>=4 never overrides choke.
    float abs_c = abs(g_choke);
    float t1    = saturate(abs_c * 0.5);
    float t2    = saturate((abs_c - 2.0) / 3.0);
    float c_w   = saturate(t1 + t2 * 0.5);

    float new_a = a_base;
    if (g_choke > 1e-4) {
        float m_tgt = lerp(a_min1, a_min2, t2);
        new_a = lerp(a_base, min(a_base, m_tgt), c_w);
    } else if (g_choke < -1e-4) {
        float m_tgt = lerp(a_max1, a_max2, t2);
        new_a = lerp(a_base, max(a_base, m_tgt), c_w);
    }

    if (g_view_matte != 0u) {
        g_dst[gid.xy] = float4(new_a, new_a, new_a, 1.0);
    } else {
        float3 center_rgb = au2_unpremul(center);
        float3 rgb = center_rgb;
        if ((new_a > center.a + 1e-4 || center.a < 0.05) && fg_w_sum > SOPT_EPS) {
            float3 fg_rgb = fg_rgb_sum / max(fg_w_sum, SOPT_EPS);
            float ext_w = (center.a < 1e-4) ? 1.0 : saturate((new_a - center.a) / max(new_a, 1e-4));
            rgb = lerp(center_rgb, fg_rgb, ext_w);
        }
        g_dst[gid.xy] = au2_sanitize_hdr_color(float4(rgb * new_a, new_a));
    }
}
