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
    uint  g_kind;
    uint  g_output;
    float2 g_phase;
    float g_roughness;
    float g_stretch;
    float2 g_offset;
    float g_contrast;
    float g_threshold;
    float g_softness;
    uint  g_invert;
    float2 g_pad;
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

float2 rotate2(float2 v, float2 phase) {
    return float2(v.x * phase.x - v.y * phase.y, v.y * phase.x + v.x * phase.y);
}

// Return value and analytic gradient in one lattice traversal. Legacy callers
// use only x, so the compiler can eliminate the derivative and rotation.
float3 simplex_sample(float2 v, uint seed, float2 phase) {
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

    float2 a = rotate2(hash22_grad(i, seed), phase);
    float2 b = rotate2(hash22_grad(i + i1, seed), phase);
    float2 c = rotate2(hash22_grad(i + int2(1, 1), seed), phase);
    float n0 = dot(a, x0);
    float n1 = dot(b, x1);
    float n2 = dot(c, x2);
    float n = t0_4 * n0 + t1_4 * n1 + t2_4 * n2;
    float2 grad = t0_4 * a + t1_4 * b + t2_4 * c
        - 8.0 * (t0*t0*t0*n0*x0 + t1*t1*t1*n1*x1 + t2*t2*t2*n2*x2);
    return float3(clamp(70.0 * n, -1.0, 1.0), 70.0 * grad);
}

float simplex2d(float2 v, uint seed) {
    return simplex_sample(v, seed, float2(1.0, 0.0)).x;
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

// The lattice itself stays fixed. Rotation of gradients, cell sites and
// octave phases changes the structure without a frame-to-frame random jump.
float lattice_noise(float2 p, uint seed, float2 phase, bool value_noise) {
    int2 i = (int2)floor(p);
    float2 f = frac(p);
    float2 w = f*f*f * (f*(6.0*f - 15.0) + 10.0);
    float2 a = rotate2(hash22_grad(i, seed), phase);
    float2 b = rotate2(hash22_grad(i + int2(1, 0), seed), phase);
    float2 c = rotate2(hash22_grad(i + int2(0, 1), seed), phase);
    float2 d = rotate2(hash22_grad(i + int2(1, 1), seed), phase);
    float4 v = value_noise ? float4(a.x, b.x, c.x, d.x)
        : 1.41 * float4(dot(a, f), dot(b, f - float2(1, 0)), dot(c, f - float2(0, 1)), dot(d, f - 1.0));
    return lerp(lerp(v.x, v.y, w.x), lerp(v.z, v.w, w.x), w.y);
}

float cell_noise(float2 p, uint seed, float2 phase, bool edges) {
    int2 i = (int2)floor(p);
    float2 f = frac(p);
    float2 best = 8.0;
    [unroll]
    for (int dy = -1; dy <= 1; ++dy) {
        [unroll]
        for (int dx = -1; dx <= 1; ++dx) {
            int2 delta = int2(dx, dy);
            // Limit displacement so the nearest two points stay in this 3x3 neighborhood.
            float2 site = 0.5 + 0.22 * rotate2(hash22_grad(i + delta, seed), phase);
            float2 dv = float2(delta) + site - f;
            float d2 = dot(dv, dv);
            best = float2(min(d2, best.x), min(best.y, max(d2, best.x)));
        }
    }
    float2 d = sqrt(best);
    return edges ? (1.0 - saturate(3.0 * (d.y - d.x))) : saturate(d.x * 1.25);
}

float noise_layer(float2 p, uint seed, float2 phase) {
    float value = 0.5;
    [branch]
    if (g_kind == 1u || g_kind == 2u) {
        value += 0.5 * lattice_noise(p, seed, phase, g_kind == 2u);
    } else if (g_kind == 5u || g_kind == 6u) {
        value = cell_noise(p, seed, phase, g_kind == 6u);
    } else {
        [branch]
        if (g_kind == 7u) {
            float2 q = float2(simplex_sample(p * 0.6, seed + 11u, phase).x,
                              simplex_sample(p * 0.6, seed + 23u, phase).x);
            p += q * 0.85;
        }
        float3 s = simplex_sample(p, seed, phase);
        value += 0.5 * s.x;
        if (g_kind == 3u) value = (1.0 - abs(s.x)) * (1.0 - abs(s.x));
        if (g_kind == 4u) value = abs(s.x);
        [branch]
        if (g_kind == 8u) {
            float2 curl = float2(s.z, -s.y);
            value = 0.5 + 0.5 * simplex_sample(p + 0.13 * curl, seed + 17u, phase).x;
        }
    }
    return value;
}

float fractal_field(float2 pixel) {
    float2 p = (pixel + 0.5 - 0.5 * float2(g_width, g_height) - g_offset)
        / (g_scale * float2(g_stretch, 1.0));
    float2 phase = g_phase;
    float period = g_scale * min(g_stretch, 1.0);
    float sum = 0.0, norm = 0.0, amp = 1.0;
    [loop]
    for (uint i = 0u; i < g_octaves; ++i) {
        // Gradually drop unresolved harmonics before they alias in motion.
        float weight = (i == 0u) ? 1.0 : amp * saturate(period - 1.0);
        if (weight <= 0.0) break;
        sum += noise_layer(p + 0.125 * phase, g_seed + i * 1013u, phase) * weight;
        norm += weight;
        p = rotate2(p, float2(1.6, 1.2));
        phase = rotate2(phase, g_phase);
        period *= 0.5;
        amp *= g_roughness;
    }
    return saturate(0.5 + (sum / max(norm, SOPT_EPS) - 0.5) * g_contrast);
}

float4 fractal_output(float4 src, float n) {
    if (g_output == 3u) {
        float half_width = 0.5 * g_softness;
        n = (half_width > 0.0)
            ? smoothstep(g_threshold - half_width, g_threshold + half_width, n)
            : step(g_threshold, n);
    }
    if (g_invert != 0u) n = 1.0 - n;
    float mix = saturate(g_strength);
    if (g_output == 0u) {
        // The generated texture must be independent of the source at full mix,
        // including when one channel of the input is many stops above white.
        float4 gray = float4(n, n, n, 1.0);
        return (mix >= 1.0) ? gray : lerp(src, gray, mix);
    }
    if (g_output == 1u) return float4(src.rgb + (n - 0.5) * src.a * mix, src.a);
    // Both masks are coverage operations on premultiplied RGB and alpha.
    return src * lerp(1.0, n, mix);
}

[numthreads(16, 16, 1)]
void cs_noise_grain(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    float4 src = au2_sanitize_hdr_color(g_src.Load(int3(gid.xy, 0)));
    [branch]
    if (g_mode == 4u) {
        float n = fractal_field(float2(gid.xy));
        g_dst[gid.xy] = au2_sanitize_hdr_color(fractal_output(src, n));
        return;
    }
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
