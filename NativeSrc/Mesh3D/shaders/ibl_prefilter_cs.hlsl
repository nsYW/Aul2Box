// Mesh3D.aux2 - GPU HDRI / Nishita Sky Cubemap Prefilter & Split-Sum BRDF LUT Pipeline (cs_5_0)
// Entry points:
//   1. cs_equirect_to_cube   : Equirectangular HDRI (.hdr/.exr) -> CubeMap OR Analytical Nishita Physical HDR Sky
//   2. cs_irradiance_cube    : Cosine-weighted diffuse irradiance convolution (normalized by 1/pi for white-furnace conservation)
//   3. cs_prefilter_specular : GGX filtered importance sampling across roughness mip chain
//   4. cs_brdf_lut           : 2D Epic Split-Sum GGX BRDF Integration LUT (scale, bias)

#include "../../PublicSDK/aul2_frontier_common.hlsli"

cbuffer CBIblGen : register(b0) {
    uint4  g_ibl_dim;       // x=width, y=height, z=has_hdri_or_src_dim, w=reserved
    float4 g_ibl_sun_rough; // xyz=sun_dir, w=roughness
};

Texture2D<float4>        g_equirect     : register(t0);
TextureCube<float4>      g_env_cube     : register(t0);
SamplerState             g_samp_linear  : register(s0);

RWTexture2DArray<float4> g_cube_out     : register(u0);
RWTexture2D<float2>      g_brdf_out     : register(u0);

float3 ibl_cube_dir(uint face, float2 uv) {
    float u = uv.x * 2.0f - 1.0f;
    float v = uv.y * 2.0f - 1.0f;
    if (face == 0u) return normalize(float3( 1.0f, -v, -u));
    if (face == 1u) return normalize(float3(-1.0f, -v,  u));
    if (face == 2u) return normalize(float3( u,  1.0f,  v));
    if (face == 3u) return normalize(float3( u, -1.0f, -v));
    if (face == 4u) return normalize(float3( u, -v,  1.0f));
    return                 normalize(float3(-u, -v, -1.0f));
}

// Analytical Nishita Physical HDR Sky (Rayleigh + Mie + Solar Disk + Ground Bounce)
float3 eval_nishita_hdr_sky(float3 dir, float3 sun_dir) {
    float3 d = normalize(dir);
    float3 s = normalize(sun_dir);
    float  cos_theta = dot(d, s);
    float  sun_elev  = saturate(s.y * 0.85f + 0.15f);

    // Wavelength-dependent Rayleigh scattering (680nm, 550nm, 440nm)
    static const float3 beta_r = float3(0.058f, 0.135f, 0.331f);
    static const float  beta_m = 0.021f;

    float y_up = max(d.y, 0.0f);
    float opt_depth_r = 1.0f / (y_up + 0.14f);
    float opt_depth_m = 1.0f / (y_up + 0.08f);
    float sun_opt     = 1.0f / (max(s.y, 0.04f) + 0.18f);

    float3 trans_sun  = exp(-(beta_r * 1.15f + beta_m * 1.5f) * sun_opt);
    float3 trans_view = exp(-(beta_r * opt_depth_r * 0.55f + beta_m * opt_depth_m * 0.45f));

    // Rayleigh phase function
    float phase_r = (3.0f / (16.0f * AU2F_PI)) * (1.0f + cos_theta * cos_theta);

    // Henyey-Greenstein Mie phase function (g = 0.76)
    const float g  = 0.76f;
    const float g2 = g * g;
    float phase_m = (1.0f / (4.0f * AU2F_PI)) * ((1.0f - g2) / pow(max(1.0f + g2 - 2.0f * g * cos_theta, 1e-4f), 1.5f));

    float3 sky_scatter = (beta_r * phase_r * opt_depth_r * 2.2f + beta_m * phase_m * opt_depth_m * 0.9f) *
                         (1.0f - trans_view * 0.65f) * (1.2f + 2.4f * sun_elev);
    float3 zenith_fill = float3(0.14f, 0.28f, 0.58f) * (0.35f + 0.65f * sun_elev) * pow(saturate(1.0f - y_up), 0.35f);
    float3 sky = (sky_scatter + zenith_fill) * (0.45f + 0.55f * trans_sun);

    // Crisp HDR solar disk + Mie aureole
    float sun_disk = smoothstep(0.9982f, 0.9996f, cos_theta);
    float sun_halo = pow(saturate(cos_theta), 48.0f) * 0.85f;
    sky += trans_sun * (sun_disk * 14.0f + sun_halo * 1.8f) * (0.4f + 0.6f * sun_elev);

    // Ground hemisphere: realistic warm-neutral earth albedo receiving sky + sun light
    if (d.y < 0.0f) {
        float  g_t    = saturate(-d.y * 2.5f);
        float3 horizon = lerp(float3(0.32f, 0.36f, 0.42f), float3(0.55f, 0.48f, 0.40f), 1.0f - sun_elev);
        float3 ground  = float3(0.11f, 0.115f, 0.125f) * (0.45f + 0.75f * sun_elev);
        sky = lerp(horizon * (0.5f + 0.5f * sun_elev), ground, g_t);
    }

    return clamp(au2f_sanitize_rgb(sky), 0.0f, 64.0f);
}

[numthreads(8, 8, 1)]
void cs_equirect_to_cube(uint3 tid : SV_DispatchThreadID) {
    uint dim = g_ibl_dim.x;
    if (tid.x >= dim || tid.y >= dim || tid.z >= 6u) return;

    float2 uv  = (float2(tid.xy) + 0.5f) / float(dim);
    float3 dir = ibl_cube_dir(tid.z, uv);

    float3 rad;
    if (g_ibl_dim.z != 0u) {
        float eq_u = atan2(dir.z, dir.x) * (1.0f / AU2F_TWO_PI) + 0.5f;
        float eq_v = acos(clamp(dir.y, -1.0f, 1.0f)) * AU2F_INV_PI;
        rad = g_equirect.SampleLevel(g_samp_linear, float2(eq_u, eq_v), 0.0f).rgb;
        rad = clamp(au2f_sanitize_rgb(rad), 0.0f, 4096.0f);
    } else {
        rad = eval_nishita_hdr_sky(dir, g_ibl_sun_rough.xyz);
    }

    g_cube_out[tid] = float4(rad, 1.0f);
}

[numthreads(8, 8, 1)]
void cs_irradiance_cube(uint3 tid : SV_DispatchThreadID) {
    uint dim = g_ibl_dim.x;
    if (tid.x >= dim || tid.y >= dim || tid.z >= 6u) return;

    float2 uv = (float2(tid.xy) + 0.5f) / float(dim);
    float3 N  = ibl_cube_dir(tid.z, uv);
    float3 up = (abs(N.y) < 0.99f) ? float3(0.0f, 1.0f, 0.0f) : float3(1.0f, 0.0f, 0.0f);
    float3 T  = normalize(cross(up, N));
    float3 B  = cross(N, T);

    // Cosine-weighted hemisphere integration -> stores E/pi (1.0 for unit white environment)
    float3 acc_rad = float3(0.0f, 0.0f, 0.0f);
    float  acc_w   = 0.0f;
    static const uint kPhiSteps   = 32u;
    static const uint kThetaSteps = 12u;
    for (uint ip = 0u; ip < kPhiSteps; ++ip) {
        float phi = (float(ip) + 0.5f) * (AU2F_TWO_PI / float(kPhiSteps));
        float cp  = cos(phi);
        float sp  = sin(phi);
        for (uint it = 0u; it < kThetaSteps; ++it) {
            float theta = (float(it) + 0.5f) * (0.5f * AU2F_PI / float(kThetaSteps));
            float ct    = cos(theta);
            float st    = sin(theta);
            float3 L = T * (st * cp) + B * (st * sp) + N * ct;
            float  w = ct * st;
            float3 s = max(g_env_cube.SampleLevel(g_samp_linear, L, 2.0f).rgb, 0.0f);
            acc_rad += s * w;
            acc_w   += w;
        }
    }

    float3 irrad = acc_rad / max(acc_w, 1e-5f);
    g_cube_out[tid] = float4(au2f_sanitize_rgb(irrad), 1.0f);
}

float radical_inverse_vdc(uint bits) {
    bits = (bits << 16u) | (bits >> 16u);
    bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
    bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
    bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
    bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
    return float(bits) * 2.3283064365386963e-10f;
}

float2 hammersley(uint i, uint n) {
    return float2(float(i) / float(n), radical_inverse_vdc(i));
}

float3 importance_sample_ggx(float2 xi, float3 N, float roughness) {
    float a = max(roughness * roughness, 0.002f);
    float phi = AU2F_TWO_PI * xi.x;
    float cos_theta = sqrt(max((1.0f - xi.y) / max(1.0f + (a * a - 1.0f) * xi.y, 1e-5f), 0.0f));
    float sin_theta = sqrt(max(1.0f - cos_theta * cos_theta, 0.0f));

    float3 H_ts = float3(cos(phi) * sin_theta, sin(phi) * sin_theta, cos_theta);
    float3 up   = (abs(N.y) < 0.99f) ? float3(0.0f, 1.0f, 0.0f) : float3(1.0f, 0.0f, 0.0f);
    float3 T    = normalize(cross(up, N));
    float3 B    = cross(N, T);
    return normalize(T * H_ts.x + B * H_ts.y + N * H_ts.z);
}

[numthreads(8, 8, 1)]
void cs_prefilter_specular(uint3 tid : SV_DispatchThreadID) {
    uint dim = g_ibl_dim.x;
    if (tid.x >= dim || tid.y >= dim || tid.z >= 6u) return;

    float2 uv = (float2(tid.xy) + 0.5f) / float(dim);
    float3 N  = ibl_cube_dir(tid.z, uv);
    float3 R  = N;
    float3 V  = R;

    float roughness = clamp(g_ibl_sun_rough.w, 0.0f, 1.0f);
    if (roughness < 0.01f) {
        float3 sharp = max(g_env_cube.SampleLevel(g_samp_linear, R, 0.0f).rgb, 0.0f);
        g_cube_out[tid] = float4(au2f_sanitize_rgb(sharp), 1.0f);
        return;
    }

    float src_res   = max(float(g_ibl_dim.z), 64.0f);
    float sa_texel  = (4.0f * AU2F_PI) / (6.0f * src_res * src_res);
    float a         = max(roughness * roughness, 0.002f);

    static const uint kSamples = 64u;
    float3 pref_col  = float3(0.0f, 0.0f, 0.0f);
    float  total_w   = 0.0f;

    for (uint i = 0u; i < kSamples; ++i) {
        float2 xi = hammersley(i, kSamples);
        float3 H  = importance_sample_ggx(xi, N, roughness);
        float3 L  = normalize(2.0f * dot(V, H) * H - V);

        float NdotL = max(dot(N, L), 0.0f);
        if (NdotL > 0.0f) {
            float NdotH = max(dot(N, H), 1e-4f);
            float HdotV = max(dot(H, V), 1e-4f);
            float D     = au2_ggx_d(NdotH, a);
            float pdf   = max((D * NdotH) / (4.0f * HdotV), 1e-5f);
            float sa_s  = 1.0f / (float(kSamples) * pdf);
            float mip   = max(0.5f * log2(max(sa_s / sa_texel, 1.0f)), 0.0f);

            pref_col += max(g_env_cube.SampleLevel(g_samp_linear, L, mip).rgb, 0.0f) * NdotL;
            total_w  += NdotL;
        }
    }

    float3 out_c = (total_w > 1e-5f) ? (pref_col / total_w) : float3(0.0f, 0.0f, 0.0f);
    g_cube_out[tid] = float4(au2f_sanitize_rgb(out_c), 1.0f);
}

float geometry_schlick_ggx_ibl(float NdotV, float roughness) {
    float k = (roughness * roughness) * 0.5f;
    return NdotV / max(NdotV * (1.0f - k) + k, 1e-5f);
}

float geometry_smith_ibl(float NdotV, float NdotL, float roughness) {
    return geometry_schlick_ggx_ibl(NdotV, roughness) * geometry_schlick_ggx_ibl(NdotL, roughness);
}

[numthreads(8, 8, 1)]
void cs_brdf_lut(uint3 tid : SV_DispatchThreadID) {
    uint w = g_ibl_dim.x;
    uint h = g_ibl_dim.y;
    if (tid.x >= w || tid.y >= h) return;

    float NdotV     = max((float(tid.x) + 0.5f) / float(w), 1e-3f);
    float roughness = clamp((float(tid.y) + 0.5f) / float(h), 0.02f, 1.0f);

    float3 V = float3(sqrt(max(1.0f - NdotV * NdotV, 0.0f)), 0.0f, NdotV);
    float3 N = float3(0.0f, 0.0f, 1.0f);

    float A = 0.0f;
    float B = 0.0f;
    static const uint kSamples = 128u;
    for (uint i = 0u; i < kSamples; ++i) {
        float2 xi = hammersley(i, kSamples);
        float3 H  = importance_sample_ggx(xi, N, roughness);
        float3 L  = normalize(2.0f * dot(V, H) * H - V);

        float NdotL = max(L.z, 0.0f);
        float NdotH = max(H.z, 0.0f);
        float VdotH = max(dot(V, H), 0.0f);

        if (NdotL > 0.0f) {
            float G     = geometry_smith_ibl(NdotV, NdotL, roughness);
            float G_vis = (G * VdotH) / max(NdotH * NdotV, 1e-5f);
            float Fc    = pow(saturate(1.0f - VdotH), 5.0f);
            A += (1.0f - Fc) * G_vis;
            B += Fc * G_vis;
        }
    }

    A /= float(kSamples);
    B /= float(kSamples);
    g_brdf_out[tid.xy] = saturate(float2(A, B));
}
