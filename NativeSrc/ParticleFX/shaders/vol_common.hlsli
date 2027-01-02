// ParticleFX.aux2 - Shared HLSL 5.0 Volumetric & 1M-Particle Math Library
// Strict fxc /WX /Ges /O3 compliant:
//  - Bit-exact Philox4x32-10 PRNG (zero float rounding)
//  - True 3D OpenSimplex2S (BCC dual-lattice) with exact analytical derivatives
//  - Divergence-free 3D Analytical Curl Noise
//  - Exact IEEE-754 finiteness checks & HDR sanitization ([-65000, 65000])
//  - Perceptual Oklab color interpolation
//  - Planckian Blackbody HDR emission (1000K..6500K)
//  - Troy Sobotka AgX HDR tone mapping

#ifndef PARTICLEFX_COMMON_HLSLI
#define PARTICLEFX_COMMON_HLSLI

#include "../../PublicSDK/aul2_frontier_common.hlsli"

static const float SV_PI     = 3.14159265358979323846;
static const float SV_TWO_PI = 6.28318530717958647692;
static const float SV_INV_PI = 0.31830988618379067154;
static const float SV_EPS    = 1e-6;

struct GpuParticle {
    float3 pos;
    float  age;
    float3 vel;
    float  life;
    float3 color_rgb;
    float  col_seed;
    float  size;
    float  mass;
    float  flags;     // < 0.5 dead, >= 0.5 alive gradient, >= 1.5 alive layer RGB
    float  alpha_wt;
};

struct PackedSnapParticle {
    float3 pos;
    float  age;
    float3 vel;
    float  life;
    uint4  meta_h;    // packed FP16: (color.rg, color.b+col_seed, size+mass, flags+alpha_wt)
};

struct SortEntry {
    uint key;         // 16-bit descending order-preserving bfloat16 depth key (0 = farthest, 65535 = nearest/dead)
    uint idx;
};

struct LayerEmitSample {
    float2 uv;
    uint   rg_h;
    uint   ba_h;
};

uint sv_pack_half2(float a, float b) {
    return (f32tof16(a) & 0xFFFFu) | ((f32tof16(b) & 0xFFFFu) << 16u);
}

float2 sv_unpack_half2(uint p) {
    return float2(f16tof32(p & 0xFFFFu), f16tof32((p >> 16u) & 0xFFFFu));
}

float sv_quantize_f16(float v) {
    return f16tof32(f32tof16(v));
}

float3 sv_quantize_f16_3(float3 v) {
    return float3(sv_quantize_f16(v.x), sv_quantize_f16(v.y), sv_quantize_f16(v.z));
}

// Order-preserving IEEE-754 float -> 16-bit descending radix key (back-to-front: largest depth -> smallest key)
uint sv_depth_to_sort_key16(float depth) {
    uint u = asuint(clamp(depth, -65000.0f, 65000.0f));
    uint mask = ((u & 0x80000000u) != 0u) ? 0xFFFFFFFFu : 0x80000000u;
    uint asc32 = u ^ mask;
    uint desc32 = ~asc32;
    return (desc32 >> 16u) & 0xFFFFu;
}

bool sv_isfinite1(float v) {
    return (asuint(v) & 0x7F800000u) != 0x7F800000u;
}

bool2 sv_isfinite2(float2 v) {
    return (asuint(v) & 0x7F800000u) != 0x7F800000u;
}

bool3 sv_isfinite3(float3 v) {
    return (asuint(v) & 0x7F800000u) != 0x7F800000u;
}

bool4 sv_isfinite4(float4 v) {
    return (asuint(v) & 0x7F800000u) != 0x7F800000u;
}

float au2_sanitize_scalar(float v) {
    return sv_isfinite1(v) ? clamp(v, -65000.0, 65000.0) : 0.0;
}

float3 au2_sanitize_vec3(float3 v) {
    bool3 ok = sv_isfinite3(v);
    v = ok ? v : float3(0.0, 0.0, 0.0);
    return clamp(v, -65000.0, 65000.0);
}

float4 au2_sanitize_hdr(float4 c) {
    bool4 ok = sv_isfinite4(c);
    c = ok ? c : float4(0.0, 0.0, 0.0, 0.0);
    return clamp(c, -65000.0, 65000.0);
}

float4 au2_sanitize_hdr_color(float4 c) {
    c = au2_sanitize_hdr(c);
    c.rgb = max(c.rgb, 0.0);
    c.a = saturate(c.a);
    return c;
}

void sv_mulhilo32(uint a, uint b, out uint hi, out uint lo) {
    uint a_lo = a & 0xFFFFu;
    uint a_hi = a >> 16u;
    uint b_lo = b & 0xFFFFu;
    uint b_hi = b >> 16u;

    uint p0 = a_lo * b_lo;
    uint p1 = a_lo * b_hi;
    uint p2 = a_hi * b_lo;
    uint p3 = a_hi * b_hi;

    uint mid = (p0 >> 16u) + (p1 & 0xFFFFu) + (p2 & 0xFFFFu);
    lo = (p0 & 0xFFFFu) | ((mid & 0xFFFFu) << 16u);
    hi = p3 + (p1 >> 16u) + (p2 >> 16u) + (mid >> 16u);
}

uint4 sv_philox4x32_10(uint4 ctr, uint2 key) {
    const uint M0 = 0xD2511F53u;
    const uint M1 = 0xCD9E8D57u;
    const uint W0 = 0x9E3779B9u;
    const uint W1 = 0xBB67AE85u;

    [unroll]
    for (uint r = 0u; r < 10u; ++r) {
        uint hi0, lo0, hi1, lo1;
        sv_mulhilo32(M0, ctr.x, hi0, lo0);
        sv_mulhilo32(M1, ctr.z, hi1, lo1);
        ctr = uint4(hi1 ^ ctr.y ^ key.x, lo1, hi0 ^ ctr.w ^ key.y, lo0);
        key.x += W0;
        key.y += W1;
    }
    return ctr;
}

float4 sv_philox_u01(uint4 ctr, uint2 key) {
    uint4 bits = sv_philox4x32_10(ctr, key);
    return float4(bits >> 8u) * (1.0 / 16777216.0);
}

float sv_ign(float2 p) {
    float3 magic = float3(0.06711056, 0.00583715, 52.9829189);
    return frac(magic.z * frac(dot(p, magic.xy)));
}

uint sv_hash3u(int3 p) {
    uint3 u = asuint(p);
    uint h = u.x * 0x27D4EB2Du ^ u.y * 0x165667B1u ^ u.z * 0x9E3779B9u;
    h ^= h >> 15u;
    h *= 0x85EBCA6Bu;
    h ^= h >> 13u;
    h *= 0xC2B2AE35u;
    h ^= h >> 16u;
    return h;
}

float3 sv_bcc_grad(int3 p) {
    uint h = sv_hash3u(p) & 15u;
    float s0 = ((h & 1u) != 0u) ? 1.0 : -1.0;
    float s1 = ((h & 2u) != 0u) ? 1.0 : -1.0;
    float s2 = ((h & 4u) != 0u) ? 1.0 : -1.0;
    uint axis = (h >> 2u) & 3u;
    float3 g = float3(s0, s1, s2);
    if (axis == 0u)      g.x = 0.0;
    else if (axis == 1u) g.y = 0.0;
    else if (axis == 2u) g.z = 0.0;
    return g * 0.70710678;
}

float4 sv_os2s_lattice(float3 x) {
    int3 i0 = int3(floor(x));
    float3 f0 = x - float3(i0);
    float4 acc = float4(0.0, 0.0, 0.0, 0.0);

    [loop]
    for (uint corner = 0u; corner < 8u; ++corner) {
        int3 c = int3((int)(corner & 1u), (int)((corner >> 1u) & 1u), (int)((corner >> 2u) & 1u));
        float3 d = f0 - float3(c);
        float attn = 0.75 - dot(d, d);
        if (attn > 0.0) {
            float3 g = sv_bcc_grad(i0 + c);
            float attn2 = attn * attn;
            float attn3 = attn2 * attn;
            float attn4 = attn2 * attn2;
            float ext = dot(g, d);
            acc.x   += attn4 * ext;
            acc.yzw += attn4 * g - (8.0 * attn3 * ext) * d;
        }
    }
    return acc;
}

float4 sv_opensimplex2s_grad(float3 p) {
    float s = (p.x + p.y + p.z) * (2.0 / 3.0);
    float3 xr = s - p;

    float4 a = sv_os2s_lattice(xr);
    float4 b = sv_os2s_lattice(xr + float3(0.5, 0.5, 0.5));
    float4 sum = (a + b) * 8.5;

    float3 gr = sum.yzw;
    float gsum = (gr.x + gr.y + gr.z) * (2.0 / 3.0);
    float3 gp = gsum - gr;
    return float4(sum.x, gp.x, gp.y, gp.z);
}

float3 sv_curl_noise3d(float3 p) {
    float4 n1 = sv_opensimplex2s_grad(p);
    float4 n2 = sv_opensimplex2s_grad(p + float3(31.4159, 17.3205, 53.7192));
    float4 n3 = sv_opensimplex2s_grad(p + float3(-47.123, 61.8034, -23.456));

    float cx = n3.z - n2.w;
    float cy = n1.w - n3.y;
    float cz = n2.y - n1.z;
    return float3(cx, cy, cz);
}

float3 sv_hash33(int3 p) {
    uint3 u = asuint(p);
    u = u * uint3(0x27D4EB2Du, 0x165667B1u, 0x9E3779B9u);
    u = (u ^ (u >> 15u)) * 0x85EBCA6Bu;
    u = u ^ (u >> 13u);
    uint h0 = u.x ^ (u.y * 0x45D9F3Bu) ^ (u.z * 0x119DE1F3u);
    uint h1 = h0 * 0x27D4EB2Du + 0x165667B1u;
    uint h2 = h1 * 0x27D4EB2Du + 0x9E3779B9u;
    return float3((h0 >> 8u), (h1 >> 8u), (h2 >> 8u)) * (1.0 / 16777216.0);
}

float sv_worley3d(float3 p) {
    int3 ip = int3(floor(p));
    float3 fp = p - float3(ip);
    float min_d2 = 4.0;

    [loop]
    for (int z = -1; z <= 1; ++z) {
        [loop]
        for (int y = -1; y <= 1; ++y) {
            [unroll]
            for (int x = -1; x <= 1; ++x) {
                int3 cell = ip + int3(x, y, z);
                float3 jitter = sv_hash33(cell);
                float3 diff = float3(x, y, z) + jitter - fp;
                min_d2 = min(min_d2, dot(diff, diff));
            }
        }
    }
    return saturate(1.0 - sqrt(min_d2));
}

float sv_remap(float v, float lo0, float hi0, float lo1, float hi1) {
    float denom = max(abs(hi0 - lo0), 1e-6);
    float t = (v - lo0) / denom;
    return lo1 + t * (hi1 - lo1);
}

float sv_cbrt_pos(float x) {
    return pow(max(x, 1e-10), 1.0 / 3.0);
}

float3 sv_linrgb_to_oklab(float3 c) {
    c = max(c, 0.0);
    float l = 0.4122214708 * c.r + 0.5363325363 * c.g + 0.0514459929 * c.b;
    float m = 0.2119034982 * c.r + 0.6806995451 * c.g + 0.1073969566 * c.b;
    float s = 0.0883024619 * c.r + 0.2817188376 * c.g + 0.6299787005 * c.b;

    float l_ = sv_cbrt_pos(l);
    float m_ = sv_cbrt_pos(m);
    float s_ = sv_cbrt_pos(s);

    return float3(
        0.2104542553 * l_ + 0.7936177850 * m_ - 0.0040720468 * s_,
        1.9779984951 * l_ - 2.4285922050 * m_ + 0.4505937099 * s_,
        0.0259040371 * l_ + 0.7827717662 * m_ - 0.8086757660 * s_
    );
}

float3 sv_oklab_to_linrgb(float3 lab) {
    float l_ = lab.x + 0.3963377774 * lab.y + 0.2158037573 * lab.z;
    float m_ = lab.x - 0.1055613458 * lab.y - 0.0638541728 * lab.z;
    float s_ = lab.x - 0.0894841775 * lab.y - 1.2914855480 * lab.z;

    float l = l_ * l_ * l_;
    float m = m_ * m_ * m_;
    float s = s_ * s_ * s_;

    return max(float3(
         4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s,
        -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s,
        -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s
    ), 0.0);
}

float3 sv_lerp_oklab(float3 rgb_a, float3 rgb_b, float t) {
    float3 la = sv_linrgb_to_oklab(rgb_a);
    float3 lb = sv_linrgb_to_oklab(rgb_b);
    return sv_oklab_to_linrgb(lerp(la, lb, saturate(t)));
}

// 3-wavelength (650/532/460 nm) Planckian spectral radiance approximation normalized at 3200 K.
// Includes the physical lambda^-5 factor so 6500 K has neutral/bluish B/R (~1.34).
float3 sv_blackbody_hdr(float tempK) {
    float T = clamp(tempK, 800.0, 7500.0);
    float3 lambda_um = float3(0.650, 0.532, 0.460);
    float3 l2 = lambda_um * lambda_um;
    float3 inv_l5 = 1.0 / (l2 * l2 * lambda_um);
    float3 x = 14387.7688 / (lambda_um * T);
    float3 rad = inv_l5 / (exp(min(x, 40.0)) - 1.0);
    float3 ref_x = 14387.7688 / (lambda_um * 3200.0);
    float3 ref_rad = inv_l5 / (exp(ref_x) - 1.0);
    float ref_max = max(ref_rad.r, max(ref_rad.g, ref_rad.b));
    float3 col = rad / max(ref_max, 1e-6);
    float ember_gate = smoothstep(900.0, 1450.0, tempK);
    return max(col * ember_gate, 0.0);
}

float3 sv_agx_tonemap(float3 rgb, uint mode) {
    float3 res = max(rgb, 0.0f);
    if (mode == 1u)      res = au2_tonemap_agx_srgb(res, false);
    else if (mode == 2u) res = au2_tonemap_agx_srgb(res, true);
    else if (mode == 3u) res = au2_tonemap_pbr_neutral_srgb(res);
    return res;
}

float3 sv_agx_tonemap_premul(float3 premul_rgb, float alpha, uint mode) {
    return au2_tonemap_premul_srgb(premul_rgb, alpha, mode);
}

float sv_hg_phase(float cos_theta, float g) {
    float g2 = g * g;
    float denom = max(1.0 + g2 - 2.0 * g * cos_theta, 1e-4);
    return (1.0 - g2) / (4.0 * SV_PI * pow(denom, 1.5));
}

#endif
