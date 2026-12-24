// GfxCore.aux2 - Exact Signed/Unsigned Distance Field Resolve & HDR SDF Glow/Bevel Composite
#include "gfxcore_common.hlsli"

cbuffer CBJfaSdf : register(b0) {
    uint  g_width;
    uint  g_height;
    uint  g_output_mode;   // 0=Composite HDR Glow+Outline, 1=Raw FP16 (sd, gx, gy, a), 2=Visual SDF Map
    uint  g_write_color;   // 1=write g_out_color, 0=SDF cache only

    float g_max_dist;
    float g_glow_strength;
    float g_outline_width;
    uint  g_has_interior;  // 1=full signed SDF (exterior+interior), 0=exterior unsigned fast path (RC GI)

    float4 g_glow_color;
};

Texture2D<float4>  g_src       : register(t0);
Texture2D<uint>    g_seed_ext  : register(t1);
Texture2D<uint>    g_seed_int  : register(t2);
RWTexture2D<float> g_sdf_cache : register(u0);
RWTexture2D<float4> g_out      : register(u1);

[numthreads(8, 8, 1)]
void csmain(uint3 tid : SV_DispatchThreadID) {
    if (tid.x >= g_width || tid.y >= g_height) {
        return;
    }

    float2 p = float2(tid.xy);
    uint s_ext = g_seed_ext.Load(int3(tid.xy, 0));

    float max_d = max(g_max_dist, 1.0f);
    float d_ext = max_d * 2.0f;
    float2 g_ext = float2(0.0f, 0.0f);
    if (s_ext != AU2_INVALID_SEED) {
        float2 sp = float2(au2_unpack_seed(s_ext));
        float2 diff = p - sp;
        d_ext = length(diff);
        if (d_ext > AU2_EPS) {
            g_ext = diff / d_ext;
        }
    }

    float sd = d_ext;
    float2 grad = g_ext;

    if (g_has_interior != 0u) {
        uint s_int = g_seed_int.Load(int3(tid.xy, 0));
        float d_int = max_d * 2.0f;
        float2 g_int = float2(0.0f, 0.0f);
        if (s_int != AU2_INVALID_SEED) {
            float2 sp = float2(au2_unpack_seed(s_int));
            float2 diff = sp - p;
            d_int = length(diff);
            if (d_int > AU2_EPS) {
                g_int = diff / d_int;
            }
        }
        sd   = (d_ext > 0.0f) ? d_ext : -d_int;
        grad = (d_ext > 0.0f) ? g_ext : g_int;
    }

    g_sdf_cache[tid.xy] = au2_sanitize_scalar(sd);

    if (g_write_color == 0u) {
        return;
    }

    float4 src = au2_sanitize_hdr_color(g_src.Load(int3(tid.xy, 0)));
    float4 result = src;

    if (g_output_mode == 1u) {
        result = au2_sanitize_hdr(float4(clamp(sd / max_d, -1.0f, 1.0f), grad.x, grad.y, src.a));
        g_out[tid.xy] = result;
        return;
    } else if (g_output_mode == 2u) {
        // High-contrast SDF contour & signed heatmap visualization
        float nd = clamp(sd / max_d, -1.0f, 1.0f);
        float3 col_in  = float3(0.15f, 0.55f, 0.95f) * (1.0f - 0.5f * saturate(-nd));
        float3 col_out = float3(0.95f, 0.42f, 0.14f) * exp(-max(sd, 0.0f) / (max_d * 0.45f));
        float3 col = (sd <= 0.0f) ? col_in : col_out;
        float rings = 0.82f + 0.18f * cos(sd * 0.85f);
        float edge = 1.0f - smoothstep(0.0f, 1.5f, abs(sd));
        col = lerp(col * rings, float3(1.0f, 1.0f, 1.0f), edge);
        result = float4(col, 1.0f);
    } else {
        // Mode 0: Physically smooth HDR SDF Neon Glow + Crisp Edge Contour
        float d_pos = max(sd, 0.0f);
        float falloff = exp(-d_pos / max(max_d * 0.35f, 1.0f)) * saturate(1.0f - d_pos / max_d);
        float outline = (g_outline_width > 0.0f) ? (1.0f - smoothstep(0.0f, g_outline_width, abs(sd))) : 0.0f;
        float glow_a = saturate(falloff * 0.65f + outline);
        float3 glow_rgb = g_glow_color.rgb * (falloff * g_glow_strength + outline * g_glow_strength * 1.4f);

        float out_a = saturate(src.a + glow_a * (1.0f - src.a));
        float3 out_rgb = src.rgb + glow_rgb * (1.0f - src.a * 0.75f);
        result = float4(out_rgb, out_a);
    }

    g_out[tid.xy] = au2_sanitize_hdr_color(result);
}
