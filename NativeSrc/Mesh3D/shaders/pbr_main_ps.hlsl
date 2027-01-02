// Mesh3D.aux2 - Hardware Physically-Based Pixel Shader (ps_5_0)
// Features:
//  - Real GPU HDRI / Nishita Sky Cubemap IBL (Diffuse Irradiance + GGX Specular Prefilter + 2D Split-Sum BRDF LUT)
//  - PCSS Blocker Search + Variable-Radius 16-Tap Vogel-Disk PCF Soft Shadows
//  - Shadow Catcher Ground Plane (premultiplied-alpha contact shadow compositing over live video)
//  - Cook-Torrance Anisotropic GGX + Heitz Height-Correlated Smith Visibility
//  - Turquin (2019) + Fdez-Aguera (2019) Multi-Scattering GGX Direct & IBL Energy Conservation
//  - Burley Diffuse + Dual-Lobe Clearcoat + Belcour-Barla (SIGGRAPH 2017) Thin-Film Iridescence
//  - Linear FP16 HDR Output (AgX / AgX Punchy / Khronos PBR Neutral / ACES Filmic / Unclamped Linear HDR)
//  - 3-MRT Output: Premultiplied Linear FP16 Color + View Linear Depth (R32F) + World Normal (FP16)

#include "mesh3d_common.hlsli"
#include "../../PublicSDK/aul2_frontier_common.hlsli"

Texture2D<float4>        g_tex_albedo    : register(t0);
Texture2D<float4>        g_tex_normal    : register(t1);
Texture2D<float4>        g_tex_mr        : register(t2);
Texture2D<float4>        g_tex_emissive  : register(t3);
Texture2D<float>         g_tex_shadow    : register(t4);
TextureCube<float4>      g_tex_ibl_irrad : register(t5);
TextureCube<float4>      g_tex_ibl_spec  : register(t6);
Texture2D<float2>        g_tex_brdf_lut  : register(t7);
Texture2D<float4>        g_tex_occlusion : register(t8);

SamplerState             g_samp_pbr      : register(s0);
SamplerComparisonState   g_samp_shadow   : register(s1);
SamplerState             g_samp_clamp    : register(s2);

float3 eval_sensitivity(float opd, float shift) {
    float phase = S3D_TWO_PI * opd * 1.0e-9;
    float3 val  = float3(5.4856e-13, 4.4201e-13, 5.2481e-13);
    float3 pos  = float3(1.6810e+06, 1.7953e+06, 2.2084e+06);
    float3 var  = float3(4.3278e+09, 9.3046e+09, 6.6121e+09);

    float3 xyz = val * sqrt(S3D_TWO_PI * var) * cos(pos * phase + shift) * exp(-var * phase * phase);
    xyz.x += 9.7470e-14 * sqrt(S3D_TWO_PI * 4.5282e+09) * cos(2.2399e+06 * phase + shift) * exp(-4.5282e+09 * phase * phase);
    return xyz / 1.0685e-7;
}

float3 fresnel_iridescence_belcour_barla(float cos_theta1, float dinc_nm, float ior_film, float3 f0_base) {
    float eta2 = clamp(ior_film, 1.05, 2.5);
    float sin_t2_sq = (1.0 - cos_theta1 * cos_theta1) / (eta2 * eta2);
    float cos_theta2 = sqrt(max(1.0 - sin_t2_sq, 0.001));

    float opd = 2.0 * eta2 * dinc_nm * cos_theta2;

    float r0_12 = (1.0 - eta2) / (1.0 + eta2);
    float R12_0 = r0_12 * r0_12;
    float R12   = R12_0 + (1.0 - R12_0) * pow(saturate(1.0 - cos_theta1), 5.0);
    float T121  = max(1.0 - R12, 0.0);

    float3 R23 = au2_fresnel_schlick(cos_theta2, f0_base);

    float phi21 = S3D_PI;
    float3 r123 = clamp(sqrt(max(R12 * R23, 0.0)), 0.0, 0.999);
    float3 r123_sq = r123 * r123;

    float3 I  = R12 + (T121 * T121 * R23) / max(1.0 - r123_sq, 1e-4);
    float3 Cm = (T121 * T121) * R23 / max(1.0 - r123_sq, 1e-4);

    static const float3x3 kXyzToLinearSrgb = float3x3(
         3.2404542, -1.5371385, -0.4985314,
        -0.9692660,  1.8760108,  0.0415560,
         0.0556434, -0.2040259,  1.0572252
    );

    float3 s1 = eval_sensitivity(opd, phi21);
    float3 s2 = eval_sensitivity(2.0 * opd, 2.0 * phi21);

    float3 rgb1 = mul(kXyzToLinearSrgb, s1);
    float3 rgb2 = mul(kXyzToLinearSrgb, s2);

    I += 2.0 * Cm * (r123 * rgb1 + r123_sq * rgb2);
    return saturate(I);
}

float D_GGX_Aniso(float NdotH, float TdotH, float BdotH, float at, float ab) {
    float3 v = float3(ab * TdotH, at * BdotH, at * ab * NdotH);
    float v2 = dot(v, v);
    float w2 = (at * ab) / max(v2, 1e-7);
    return at * ab * w2 * w2 * S3D_INV_PI;
}

float V_SmithGGXCorrelated_Aniso(float at, float ab, float TdotV, float BdotV, float TdotL, float BdotL, float NdotV, float NdotL) {
    float lambda_v = NdotL * length(float3(at * TdotV, ab * BdotV, NdotV));
    float lambda_l = NdotV * length(float3(at * TdotL, ab * BdotL, NdotL));
    return 0.5 / max(lambda_v + lambda_l, 1e-6);
}

float D_GGX_Iso(float NdotH, float a) {
    float a2 = a * a;
    float d = (NdotH * a2 - NdotH) * NdotH + 1.0;
    return a2 / max(S3D_PI * d * d, 1e-7);
}

float V_Kelemen(float LdotH) {
    return 0.25 / max(LdotH * LdotH, 1e-4);
}

float Fd_Burley(float NdotV, float NdotL, float LdotH, float roughness) {
    float f90 = 0.5 + 2.0 * roughness * LdotH * LdotH;
    float light_scatter = 1.0 + (f90 - 1.0) * pow(saturate(1.0 - NdotL), 5.0);
    float view_scatter  = 1.0 + (f90 - 1.0) * pow(saturate(1.0 - NdotV), 5.0);
    return light_scatter * view_scatter * S3D_INV_PI;
}

float3 rotate_ibl_dir(float3 d) {
    float s = g_ibl_params.y;
    float c = g_ibl_params.z;
    return float3(d.x * c - d.z * s, d.y, d.x * s + d.z * c);
}

// PCSS: Blocker Search + Contact-Hardening Penumbra + 16-Tap Vogel-Disk PCF
float sample_shadow_pcss(float4 light_clip_pos, float NdotL, float2 screen_pos, uint frame_idx) {
    if (g_shadow_params.x < 0.5 || g_obj_flags.z == 0u) {
        return 1.0;
    }
    if (abs(light_clip_pos.w) < 1e-6) {
        return 1.0;
    }
    float3 proj = light_clip_pos.xyz / light_clip_pos.w;
    float2 uv   = float2(proj.x * 0.5 + 0.5, -proj.y * 0.5 + 0.5);

    if (uv.x <= 0.001 || uv.x >= 0.999 || uv.y <= 0.001 || uv.y >= 0.999 || proj.z <= 0.0 || proj.z >= 1.0) {
        return 1.0;
    }

    float slope_bias = g_shadow_params.y * (1.0 + 2.5 * (1.0 - saturate(NdotL)));
    float cmp_depth  = saturate(proj.z - slope_bias);
    float inv_res    = g_shadow_params.z;
    float light_uv   = clamp(g_pcss_ao_params.x, 0.001, 0.08);

    float rot          = au2_ign_temporal(screen_pos, frame_idx) * S3D_TWO_PI;
    float golden_angle = 2.399963229728653;

    // Pass 1: 16-tap Vogel-disk blocker search
    float search_rad   = max(light_uv * 1.4, 4.0 * inv_res);
    float blocker_sum  = 0.0;
    float blocker_cnt  = 0.0;
    [unroll]
    for (uint b = 0u; b < 16u; ++b) {
        float r     = sqrt((float(b) + 0.5) / 16.0);
        float theta = float(b) * golden_angle + rot;
        float2 off  = float2(cos(theta), sin(theta)) * (r * search_rad);
        float z_map = g_tex_shadow.SampleLevel(g_samp_clamp, uv + off, 0.0);
        if (z_map < cmp_depth) {
            blocker_sum += z_map;
            blocker_cnt += 1.0;
        }
    }

    if (blocker_cnt < 0.5) {
        return 1.0;
    }

    // Pass 2: Contact-hardening penumbra radius estimation
    float avg_blocker   = blocker_sum / blocker_cnt;
    float receiver_dist = max(cmp_depth - avg_blocker, 0.0);
    float penumbra_uv   = clamp(receiver_dist * light_uv * 14.0, 1.5 * inv_res, light_uv * 2.5);

    // Pass 3: Variable-radius 16-tap Vogel-disk PCF
    float lit_sum = 0.0;
    [unroll]
    for (uint i = 0u; i < 16u; ++i) {
        float r     = sqrt((float(i) + 0.5) / 16.0);
        float theta = float(i) * golden_angle + rot + 0.78539816;
        float2 off  = float2(cos(theta), sin(theta)) * (r * penumbra_uv);
        lit_sum += g_tex_shadow.SampleCmpLevelZero(g_samp_shadow, uv + off, cmp_depth);
    }
    return lit_sum * (1.0 / 16.0);
}

// ACES Filmic (Narkowicz fitted curve) -> LINEAR [0, 1] (no double-sRGB!)
float3 tonemap_aces_linear(float3 x) {
    x = max(x, 0.0) * 0.6;
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return saturate((x * (a * x + b)) / max(x * (c * x + d) + e, 1e-6));
}

// Linear FP16 HDR Output Tone Mapping (AviUtl2 FP16 pipeline expects Linear RGB!)
float3 apply_tonemap_linear(float3 hdr_rgb, uint mode) {
    if (mode == 1u) return au2_tonemap_agx_linear(hdr_rgb, false);
    if (mode == 2u) return au2_tonemap_agx_linear(hdr_rgb, true);
    if (mode == 3u) return au2_tonemap_pbr_neutral_linear(hdr_rgb);
    if (mode == 4u) return tonemap_aces_linear(hdr_rgb);
    return max(hdr_rgb, 0.0);
}

#ifdef MESH3D_SCENE
#include "scene_trace.hlsli"
#endif

float3 pbr_unit(float3 v,float3 fallback) {
    float len2=dot(v,v);
    return len2>1e-16 && s3d_isfinite1(len2) ? v*rsqrt(len2) : fallback;
}

float3 pbr_tangent(float3 t,float3 n) {
    float3 orthogonal=t-n*dot(t,n);
    float len2=dot(orthogonal,orthogonal);
    if (len2>1e-16 && s3d_isfinite1(len2)) return orthogonal*rsqrt(len2);
    float3 axis=abs(n.z)<.95 ? float3(0,0,1) : float3(0,1,0);
    return normalize(cross(axis,n));
}

// Charlie cloth distribution with the same fixed 0.5 sheen roughness
// as the software material. The visibility fit is evaluated symmetrically.
float cloth_visibility_log(float x) {
    return 22.4916 / (1.0 + 3.70349 * pow(max(x,1e-4),.190675)) - 1.80168*x - 4.45532;
}
float cloth_lambda(float mu) {
    float f=cloth_visibility_log(min(mu,1.0-mu));
    return exp(mu<0.5 ? f : 2.0*cloth_visibility_log(.5)-f);
}

// Smooth 3D value noise has no UV seams. Surface gradients lock bumps to
// the mesh even when non-uniformly scaled, posed or viewed from behind.
float weave_value(float3 p) {
    float3 cell=floor(p);
    float3 f=frac(p);
    f=f*f*(3-2*f);
    float n=dot(cell,float3(1,157,113));
    float4 a=frac(sin(n+float4(0,1,157,158))*43758.5453);
    float4 b=frac(sin(n+float4(113,114,270,271))*43758.5453);
    float4 v=lerp(a,b,f.z);
    float2 u=lerp(v.xz,v.yw,f.x);
    return lerp(u.x,u.y,f.y);
}

PixelOutMRT shade_model(MainVSOut pin, bool is_front_face, float3 N_geom, uint frame_idx) {
    PixelOutMRT pout = (PixelOutMRT)0;
    float4 albedo_sample = g_tex_albedo.Sample(g_samp_pbr, pin.uv);
    bool has_albedo=(g_mat_flags.x&1u)!=0;
    float3 albedo_lin = has_albedo ? s3d_srgb_to_linear(albedo_sample.rgb) : float3(1.0, 1.0, 1.0);
    float  alpha      = g_base_color.a * (has_albedo ? albedo_sample.a : 1.0) * pin.color.a;

    if (g_emissive_alpha.w > 0.001 && alpha < g_emissive_alpha.w) {
        discard;
    }

    float3 base_albedo = albedo_lin * g_base_color.rgb * s3d_srgb_to_linear(pin.color.rgb);

    bool has_mr  = (g_mat_flags.z & 1u) != 0u;
    bool has_occ = (g_mat_flags.z & 2u) != 0u;
    float4 mr_sample = g_tex_mr.Sample(g_samp_pbr, pin.uv);
    float ao        = has_occ ? saturate(g_tex_occlusion.Sample(g_samp_pbr, pin.uv).r)
                              : (has_mr ? saturate(mr_sample.r) : 1.0);
    float roughness = clamp(g_pbr_factors.y * (has_mr ? mr_sample.g : 1.0), 0.045, 1.0);
    float metallic  = saturate(g_pbr_factors.x * (has_mr ? mr_sample.b : 1.0));

    float3 emissive_tex = (g_mat_flags.w != 0u) ? s3d_srgb_to_linear(g_tex_emissive.Sample(g_samp_pbr, pin.uv).rgb) : float3(1.0, 1.0, 1.0);
    float3 emissive = g_emissive_alpha.rgb * emissive_tex;

    float3 T = pbr_tangent(pin.world_tangent.xyz,N_geom);
    float handedness=pin.world_tangent.w<0 ? -1 : 1;
    float3 B = cross(N_geom, T) * handedness;

    float3 N = N_geom;
    if (g_mat_flags.y != 0u && g_pbr_factors.w > 1e-4) {
        float3 n_ts = g_tex_normal.Sample(g_samp_pbr, pin.uv).xyz * 2.0 - 1.0;
        n_ts.xy *= g_pbr_factors.w;
        float nz_sq = max(1.0 - dot(n_ts.xy, n_ts.xy), 0.01);
        n_ts.z = sqrt(nz_sq);
        N = pbr_unit(T * n_ts.x + B * n_ts.y + N_geom * n_ts.z,N_geom);
        T = pbr_tangent(T,N);
        B = cross(N, T) * handedness;
    }

    if (g_detail.y>0) {
        float3 p=pin.object_pos*12;
        float footprint=max(length(ddx(p)),length(ddy(p)));
        float fade=1-smoothstep(.35,1.25,footprint);
        float h=weave_value(p);
        float3 dx=ddx(pin.world_pos), dy=ddy(pin.world_pos);
        float3 bx=cross(dy,N), by=cross(N,dx);
        float det=dot(dx,bx);
        float3 grad=ddx(h)*bx+ddy(h)*by;
        float pxScale=sqrt(max(length(dx)*length(dy),1e-16));
        float gain=fade*g_detail.y*pxScale/max(footprint,1e-5);
        if (abs(det)>1e-14) N=pbr_unit(N-grad*(gain/det),N);
        T=pbr_tangent(T,N);
        B=cross(N,T)*handedness;
    }
    float3 V     = pbr_unit(g_camera_pos.xyz - pin.world_pos,N);
    float  NdotV = max(dot(N, V), 1e-4);
    float  TdotV = dot(T, V);
    float  BdotV = dot(B, V);

    float a_iso = roughness * roughness;
    float aniso = clamp(g_pbr_factors.z, -0.95, 0.95);
    float at    = max(a_iso * (1.0 + aniso), 0.002);
    float ab    = max(a_iso * (1.0 - aniso), 0.002);

    float3 f0_dielectric = float3(0.04, 0.04, 0.04);
#ifdef MESH3D_SCENE
    if ((g_mat_flags.x&2u)!=0 && g_wire_color.x>0) {
        float f=(g_wire_color.y-1)/(g_wire_color.y+1);
        f0_dielectric=lerp(f0_dielectric,f*f,saturate(g_wire_color.x));
    }
    float3 envContribution=0;
#endif
    float3 f0            = lerp(f0_dielectric, base_albedo, metallic);
    float3 diff_albedo   = base_albedo * (1.0 - metallic);

    float clearcoat       = saturate(g_coat_irid.x);
    float coat_rough      = clamp(g_coat_irid.y, 0.045, 1.0);
    float coat_a          = coat_rough * coat_rough;
    float irid_weight     = saturate(g_coat_irid.z);
    float irid_thick_nm   = clamp(g_coat_irid.w, 100.0, 1200.0);
    float irid_ior        = clamp(g_wire_color.w, 1.05, 2.5);

    // Real 2D Split-Sum BRDF LUT lookup for Turquin/Fdez-Aguera Multi-Scattering
    float2 dfg_lut = g_tex_brdf_lut.SampleLevel(g_samp_clamp, float2(saturate(NdotV), saturate(roughness)), 0.0);
    float  ess     = clamp(dfg_lut.x + dfg_lut.y, 0.05, 1.0);
    float3 multi_scatter = 1.0 + f0 * (1.0 / ess - 1.0);

    float3 Lo = float3(0.0, 0.0, 0.0);
    uint light_n = min(g_light_count.x, S3D_MAX_LIGHTS);

    for (uint li = 0u; li < light_n; ++li) {
        S3DLight Lgt = g_lights[li];
        uint ltype = (uint)(Lgt.pos_or_dir_type.w + 0.5);
        if (ltype == 0u) {
            continue;
        }

        float3 L = float3(0.0, 1.0, 0.0);
        float  atten = 1.0;

        if (ltype == 1u) {
            L = pbr_unit(Lgt.pos_or_dir_type.xyz, float3(0.0, 1.0, 0.0));
        } else {
            float3 to_light = Lgt.pos_or_dir_type.xyz - pin.world_pos;
            float  dist_sq  = max(dot(to_light, to_light), 1e-4);
            float  dist     = sqrt(dist_sq);
            L = to_light / dist;

            float range = max(Lgt.color_range.w, 0.1);
            float ratio = dist / range;
            float r2    = ratio * ratio;
            float win   = saturate(1.0 - r2 * r2);
            atten = (win * win) / (dist_sq + 0.25);

            if (ltype == 4u) atten *= saturate(dot(-L,Lgt.spot_dir_inner.xyz));
            if (ltype == 3u) {
                float3 spot_fwd = pbr_unit(Lgt.spot_dir_inner.xyz, float3(0.0, -1.0, 0.0));
                float  cos_ang  = dot(-L, spot_fwd);
                float  cos_in   = Lgt.spot_dir_inner.w;
                float  cos_out  = Lgt.spot_outer_flags.x;
                float  cone     = saturate((cos_ang - cos_out) / max(cos_in - cos_out, 1e-4));
                atten *= cone * cone;
            }
        }

        float NdotL = dot(N, L);
        if (NdotL <= 0.0) {
            continue;
        }

        float shadow = 1.0;
        if (Lgt.spot_outer_flags.y > 0.5) {
#ifdef MESH3D_SCENE
            shadow = visibility(pin.world_pos,N_geom,L,Lgt);
#else
            float4 shadow_coord = pin.light_pos;
            if (g_shadow_params.w > 0.0) {
                float3 offset_wp = pin.world_pos + N_geom * (g_shadow_params.w * (1.0 - saturate(dot(N_geom, L))));
                shadow_coord = mul(g_light_view_proj, float4(offset_wp, 1.0));
            }
            shadow = sample_shadow_pcss(shadow_coord, NdotL, pin.clip_pos.xy, frame_idx);
#endif
        }

        float3 H     = pbr_unit(V+L,N);
        float  NdotH = max(dot(N, H), 0.0);
        float  LdotH = max(dot(L, H), 0.0);
        float  TdotH = dot(T, H);
        float  BdotH = dot(B, H);
        float  TdotL = dot(T, L);
        float  BdotL = dot(B, L);

        float3 F_base = au2_fresnel_schlick(LdotH, f0);
        if (irid_weight > 0.001) {
            float3 F_irid = fresnel_iridescence_belcour_barla(LdotH, irid_thick_nm, irid_ior, f0);
            F_base = lerp(F_base, F_irid, irid_weight);
        }

        float  D_spec = D_GGX_Aniso(NdotH, TdotH, BdotH, at, ab);
        float  V_spec = V_SmithGGXCorrelated_Aniso(at, ab, TdotV, BdotV, TdotL, BdotL, NdotV, NdotL);
        float3 Fr     = (D_spec * V_spec) * F_base * multi_scatter;

        float  fd = Fd_Burley(NdotV, NdotL, LdotH, roughness);
        float3 Fd = diff_albedo * fd * (1.0 - F_base);

        float3 brdf = Fd + Fr;
        if (g_detail.x>0) {
            float sin2=max(1-NdotH*NdotH,.0078125);
            float Dcloth=(3.0/3.14159265)*sin2*sin2;
            float Vcloth=rcp(4*NdotV*NdotL*(1+cloth_lambda(NdotV)+cloth_lambda(NdotL))+1e-5);
            brdf+=g_detail.x*Dcloth*Vcloth;
        }

        if (clearcoat > 0.001) {
            float  Dc = D_GGX_Iso(NdotH, coat_a);
            float  Vc = V_Kelemen(LdotH);
            float  Fc = au2_fresnel_schlick(LdotH, float3(0.04, 0.04, 0.04)).x * clearcoat;
            brdf = brdf * (1.0 - Fc) + float3(Dc * Vc * Fc, Dc * Vc * Fc, Dc * Vc * Fc);
        }

        Lo += brdf * Lgt.color_range.rgb * (NdotL * atten * shadow);
    }

    // Real GPU Cubemap IBL (Diffuse Irradiance + GGX Roughness-Mip Specular + 2D Split-Sum BRDF LUT)
    float ibl_str = max(g_ibl_params.x, 0.0);
    if (ibl_str > 1e-4) {
        float3 f0_ibl = f0;
        if (irid_weight > 0.001) {
            float3 F_irid_v = fresnel_iridescence_belcour_barla(NdotV, irid_thick_nm, irid_ior, f0);
            f0_ibl = lerp(f0, F_irid_v, irid_weight * (1.0 - 0.5 * roughness));
        }

        float3 R       = reflect(-V, N);
        float  max_mip = max(g_render_params.w, 1.0);
        float3 irrad    = max(g_tex_ibl_irrad.SampleLevel(g_samp_clamp, rotate_ibl_dir(N), 0.0).rgb, 0.0);
        float3 env_spec = max(g_tex_ibl_spec.SampleLevel(g_samp_clamp, rotate_ibl_dir(R), roughness * max_mip).rgb, 0.0);

        // Turquin + Fdez-Aguera Multi-Scattering GGX IBL using GPU Split-Sum BRDF LUT
        float  Ems    = 1.0 - ess;
        float3 Favg   = f0_ibl + (1.0 - f0_ibl) * (1.0 / 21.0);
        float3 FssEss = f0_ibl * dfg_lut.x + dfg_lut.y;
        float3 Fms    = (FssEss * Favg) / max(1.0 - Ems * Favg, 1e-4);
        float3 Edss   = max(1.0 - (FssEss + Fms * Ems), 0.0);

        float3 spec_ibl  = FssEss * env_spec + (Fms * Ems) * irrad;
        float3 diff_ibl  = diff_albedo * Edss * irrad;
        float3 ibl_total = (diff_ibl + spec_ibl) * ao;

        if (clearcoat > 0.001) {
            float  NdotV_g  = max(dot(N_geom, V), 1e-4);
            float2 coat_dfg = g_tex_brdf_lut.SampleLevel(g_samp_clamp, float2(saturate(NdotV_g), saturate(coat_rough)), 0.0);
            float  Fc_v     = saturate((0.04 * coat_dfg.x + coat_dfg.y) * clearcoat);
            float3 R_coat   = reflect(-V, N_geom);
            float3 env_coat = max(g_tex_ibl_spec.SampleLevel(g_samp_clamp, rotate_ibl_dir(R_coat), coat_rough * max_mip).rgb, 0.0);
            ibl_total = ibl_total * (1.0 - Fc_v) + env_coat * Fc_v * ao;
        }

#ifdef MESH3D_SCENE
        envContribution=FssEss*env_spec*ao*ibl_str;
#endif
        Lo += ibl_total * ibl_str;
    }

#ifdef MESH3D_SCENE
    Lo=shadeTransport(Lo,pin.world_pos,N,N_geom,V,roughness,diff_albedo,f0,base_albedo,dfg_lut,pin.clip_pos.xy,envContribution);
#endif
    Lo += emissive;

    float3 hdr_rgb   = Lo * max(g_camera_pos.w, 0.0);
    uint   tm_mode   = (uint)(g_ibl_params.w + 0.5);
    float3 final_rgb;
    // Fractional AgX looks mix the two scene-linear display transforms.
    if (g_ibl_params.w>1 && g_ibl_params.w<2)
        final_rgb=lerp(au2_tonemap_agx_linear(hdr_rgb,false),au2_tonemap_agx_linear(hdr_rgb,true),g_ibl_params.w-1);
    else
        final_rgb=apply_tonemap_linear(hdr_rgb,tm_mode);
    if (tm_mode != 0u) {
        float dither = au2_tri_pdf(au2_ign_temporal(pin.clip_pos.xy, frame_idx)) * (1.0 / 2048.0);
        final_rgb = saturate(final_rgb + dither);
    }

    float4 premul = float4(final_rgb * alpha, alpha);
    pout.color        = s3d_sanitize_hdr_color(premul);
    pout.linear_depth = s3d_sanitize_depth(pin.view_depth_p.x);
    // Keep the normal validity bit and carry this surface's AO strength
    // through the nearest-sample resolve. Later models can use other settings.
    pout.world_normal = float4(N, 1.0 + (g_light_count.w ? g_pcss_ao_params.z : 0.0));
    return pout;
}

PixelOutMRT psmain(MainVSOut pin, bool is_front_face : SV_IsFrontFace) {
    PixelOutMRT pout;

    float3 N_geom = pbr_unit(pin.world_normal,float3(0,0,1));
    if (!is_front_face) {
        N_geom = -N_geom;
    }

    uint frame_idx = (uint)max(g_render_params.y, 0.0);

    // Shadow Catcher Ground Plane: premultiplied-alpha contact shadow over live AviUtl2 video
    if (g_obj_flags.w != 0u) {
        float shadow = 1.0;
        if (g_light_count.x > 0u && g_lights[0].spot_outer_flags.y > 0.5) {
            float3 L0 = pbr_unit(g_lights[0].pos_or_dir_type.xyz, float3(0.0, 1.0, 0.0));
            float NdotL0 = max(dot(N_geom, L0), 0.1);
#ifdef MESH3D_SCENE
            S3DLight source=g_lights[0];
            if (source.pos_or_dir_type.w>1.5) L0=pbr_unit(source.pos_or_dir_type.xyz-pin.world_pos, float3(0.0, 1.0, 0.0));
            shadow=visibility(pin.world_pos,N_geom,L0,source);
#else
            float4 shadow_coord = pin.light_pos;
            if (g_shadow_params.w > 0.0) {
                float3 offset_wp = pin.world_pos + N_geom * (g_shadow_params.w * (1.0 - saturate(NdotL0)));
                shadow_coord = mul(g_light_view_proj, float4(offset_wp, 1.0));
            }
            shadow = sample_shadow_pcss(shadow_coord, NdotL0, pin.clip_pos.xy, frame_idx);
#endif
        }
        // Smooth radial vignette so ground plane borders dissolve invisibly into live footage
        float2 centered_uv = pin.uv * 0.5 - 1.0;
        float  edge_fade   = 1.0 - smoothstep(0.65, 0.98, length(centered_uv));
        float  shadow_a    = saturate((1.0 - shadow) * saturate(g_pcss_ao_params.y) * edge_fade);
        pout.color        = s3d_sanitize_hdr_color(float4(0.0, 0.0, 0.0, shadow_a));
        pout.linear_depth = (shadow_a > 0.01) ? s3d_sanitize_depth(pin.view_depth_p.x) : 1e6;
        pout.world_normal = (shadow_a > 0.01) ? float4(N_geom, 1.0) : float4(0.0, 0.0, 0.0, 0.0);
        return pout;
    }

    return shade_model(pin, is_front_face, N_geom, frame_idx);
}

// Weighted blended order-independent transparency. Depth affects the color
// estimate only. Transmittance is the product of (1-alpha) at each sample.
struct WeightedOutput {
    float4 accumulation : SV_Target0;
    float opacity : SV_Target1;
};

WeightedOutput ps_weighted(MainVSOut pin, bool front : SV_IsFrontFace) {
    float3 normal = pbr_unit(pin.world_normal,float3(0,0,1)) * (front ? 1.0 : -1.0);
    PixelOutMRT fragment = shade_model(pin, front, normal, (uint)max(g_render_params.y, 0.0));
    float alpha = saturate(fragment.color.a);
    float weight = max(0.001, (0.05 + 0.95*alpha*alpha) / (1.0 + abs(pin.view_depth_p.x)));
    WeightedOutput result;
    result.accumulation = fragment.color * weight;
    result.opacity = alpha;
    return result;
}

#include "oit_lists.hlsli"
RWStructuredBuffer<uint> heads : register(u0);
RWStructuredBuffer<Layer> layers : register(u1);

// The opaque depth buffer stays read-only. Only covered, visible samples
// enter this list; no transparent fragment suppresses a later fragment.
[earlydepthstencil]
void ps_collect(MainVSOut pin, bool front : SV_IsFrontFace, uint sample_id : SV_SampleIndex) {
    uint2 pixel=uint2(pin.clip_pos.xy);
    if (any(pixel-origin>=extent)) return;
    float3 normal=pbr_unit(pin.world_normal,float3(0,0,1))*(front ? 1.0:-1.0);
    PixelOutMRT fragment=shade_model(pin,front,normal,(uint)max(g_render_params.y,0.0));
    if (fragment.color.a<=0.0) return;
    uint slot;
    InterlockedAdd(heads[0],1,slot);
    if (slot>=capacity) return;
    Layer node;
    node.rgba=fragment.color;
    node.depth=pin.view_depth_p.x;
    InterlockedExchange(heads[head_index(pixel,sample_id)],slot+1,node.next);
    layers[slot]=node;
}
