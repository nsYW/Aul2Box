#include "sopt_common.hlsli"

cbuffer CBNoiseGrain : register(b0) {
    uint  g_width;
    uint  g_height;
    uint  g_mode;
    uint  g_octaves;
    float g_strength;
    float g_scale;
    float g_time_phase;
    float g_chroma;
    uint  g_seed;
    uint  g_frame;
    float g_pad0;
    float g_pad1;
};

Texture2D<float4>   g_src : register(t0);
RWTexture2D<float4> g_dst : register(u0);

float2 hash22_grad(int2 p, uint seed) {
    uint ux = asuint(p.x);
    uint uy = asuint(p.y);
    uint h  = au2_pcg_hash(ux ^ au2_pcg_hash(uy ^ au2_pcg_hash(seed)));
    float ang = (float)(h & 0xFFFFu) * (SOPT_TWO_PI / 65536.0);
    return float2(cos(ang), sin(ang));
}

float2 hash22_pt(int2 p, uint seed) {
    uint h1 = au2_pcg_hash(asuint(p.x) ^ au2_pcg_hash(asuint(p.y) ^ seed));
    uint h2 = au2_pcg_hash(h1 ^ 0x9E3779B9u);
    return float2((float)(h1 & 0xFFFFu) / 65536.0, (float)(h2 & 0xFFFFu) / 65536.0);
}

float simplex2d(float2 v, uint seed) {
    static const float F2 = 0.3660254037844386;
    static const float G2 = 0.2113248654051871;

    float  s  = (v.x + v.y) * F2;
    int2   i  = (int2)floor(v + s);
    float  t  = (float)(i.x + i.y) * G2;
    float2 x0 = v - (float2(i) - t);

    int2 i1 = (x0.x > x0.y) ? int2(1, 0) : int2(0, 1);
    float2 x1 = x0 - float2(i1) + G2;
    float2 x2 = x0 - 1.0 + 2.0 * G2;

    float t0 = max(0.5 - dot(x0, x0), 0.0);
    float t1 = max(0.5 - dot(x1, x1), 0.0);
    float t2 = max(0.5 - dot(x2, x2), 0.0);

    float t0_4 = t0 * t0 * t0 * t0;
    float t1_4 = t1 * t1 * t1 * t1;
    float t2_4 = t2 * t2 * t2 * t2;

    float n0 = t0_4 * dot(hash22_grad(i, seed), x0);
    float n1 = t1_4 * dot(hash22_grad(i + i1, seed), x1);
    float n2 = t2_4 * dot(hash22_grad(i + int2(1, 1), seed), x2);

    return clamp(70.0 * (n0 + n1 + n2), -1.0, 1.0);
}

float fbm_simplex(float2 p, uint octaves, uint seed) {
    float sum  = 0.0;
    float amp  = 0.5;
    float norm = 0.0;
    float2 cur = p;
    uint oct = clamp(octaves, 1u, 6u);
    [loop]
    for (uint i = 0u; i < oct; ++i) {
        sum  += simplex2d(cur, seed + i * 1013u) * amp;
        norm += amp;
        cur = float2(cur.x * 1.6 - cur.y * 1.2, cur.x * 1.2 + cur.y * 1.6);
        amp *= 0.5;
    }
    return sum / max(norm, SOPT_EPS);
}

float worley2d(float2 p, uint seed) {
    int2   cell = (int2)floor(p);
    float2 frac_p = p - float2(cell);
    float  best_d2 = 8.0;
    [unroll]
    for (int dy = -1; dy <= 1; ++dy) {
        [unroll]
        for (int dx = -1; dx <= 1; ++dx) {
            int2 nb = cell + int2(dx, dy);
            float2 fp = float2(dx, dy) + hash22_pt(nb, seed);
            float2 dv = fp - frac_p;
            best_d2 = min(best_d2, dot(dv, dv));
        }
    }
    return saturate(sqrt(best_d2));
}

[numthreads(16, 16, 1)]
void cs_noise_grain(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    float4 src = au2_sanitize_hdr_color(g_src.Load(int3(gid.xy, 0)));
    float2 inv_scale = 1.0 / max(g_scale, 1.0);
    float2 uv_noise  = float2(gid.xy) * inv_scale + float2(g_time_phase * 0.73, g_time_phase * 0.41);

    if (g_mode == 0u) {
        uint base_h = gid.x + gid.y * 4099u + g_frame * 2654435761u + g_seed * 7919u;
        float ign_v = au2_ign(float2(gid.xy) + float2((float)(g_frame & 1023u) * 5.588238, (float)(g_seed & 1023u) * 3.14159));
        float r0 = au2_pcg_float(base_h);
        float r1 = au2_pcg_float(base_h ^ 0x517CC1B7u);
        float r2 = au2_pcg_float(base_h ^ 0xA5A5A5A5u);

        float mono = ((r0 + ign_v) - 1.0);
        float3 col_n = float3(
            (r0 + ign_v) - 1.0,
            (r1 + ign_v) - 1.0,
            (r2 + ign_v) - 1.0
        );
        float3 grain_vec = lerp(float3(mono, mono, mono), col_n, saturate(g_chroma));

        float3 rgb  = au2_unpremul(src);
        float  luma = au2_luma(rgb);
        float  env  = 0.25 + 0.75 * saturate(4.0 * saturate(luma) * (1.0 - saturate(luma)));
        float3 out_rgb = max(rgb + grain_vec * (g_strength * env), 0.0);
        g_dst[gid.xy] = au2_sanitize_hdr_color(float4(out_rgb * src.a, src.a));
        return;
    }

    if (g_mode == 3u) {
        float w = worley2d(uv_noise, g_seed);
        float3 rgb = au2_unpremul(src);
        float3 out_rgb = lerp(rgb, float3(w, w, w), saturate(g_strength));
        g_dst[gid.xy] = au2_sanitize_hdr_color(float4(out_rgb * src.a, src.a));
        return;
    }

    float n_m = fbm_simplex(uv_noise, g_octaves, g_seed);
    float3 n_rgb;
    if (g_chroma > 1e-4) {
        float n_g = fbm_simplex(uv_noise + float2(17.3, -9.1), g_octaves, g_seed + 37u);
        float n_b = fbm_simplex(uv_noise + float2(-11.7, 23.4), g_octaves, g_seed + 97u);
        n_rgb = lerp(float3(n_m, n_m, n_m), float3(n_m, n_g, n_b), saturate(g_chroma));
    } else {
        n_rgb = float3(n_m, n_m, n_m);
    }

    if (g_mode == 2u) {
        float3 val = saturate(n_rgb * 0.5 + 0.5) * max(g_strength, 0.01);
        g_dst[gid.xy] = au2_sanitize_hdr_color(float4(val, 1.0));
    } else {
        float3 rgb = au2_unpremul(src);
        float3 out_rgb = max(rgb + n_rgb * (g_strength * 0.5), 0.0);
        g_dst[gid.xy] = au2_sanitize_hdr_color(float4(out_rgb * src.a, src.a));
    }
}
