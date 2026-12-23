// CompKit.aux2 - Physically-Based Multi-Element Optical Flares (cs_5_0)
// Features:
//  - Core HDR inverse-square + exponential scattering glow
//  - N-blade iris diffraction starburst with spectral fringes
//  - 8 chromatic multi-element aperture ghosts distributed along optical axis through screen center
//  - CinemaScope anamorphic horizontal streak
//  - Spectral chromatic hoop / halo ring
//  - Procedural sensor lens dirt illuminated realistically by local flare irradiance
//  - HDR additive composite (zero NaN/Inf, unbounded >1.5 HDR peak support)

#include "compkit_common.hlsli"

cbuffer CBOpticalFlares : register(b0) {
    uint  g_width;
    uint  g_height;
    float g_light_u;
    float g_light_v;
    float g_intensity;
    float g_scale;
    float g_chroma_disp;
    float g_anamorphic;
    float g_starburst;
    float g_blades;
    float g_ghost_str;
    float g_hoop_str;
    float g_dirt_str;
    float g_tint_r;
    float g_tint_g;
    float g_tint_b;
    uint  g_flare_only;
    float g_blade_rot;
    float g_pad0;
    float g_pad1;
};

Texture2D<float4>   g_src_color : register(t0);
RWTexture2D<float4> g_dst_color : register(u0);

float iris_polygon_dist(float2 d, float blades, float rot) {
    float r = length(d);
    if (blades < 3.0 || r < 1e-6) return r;
    float ang = atan2(d.y, d.x) + rot;
    float sec = SCOMP_TWO_PI / blades;
    float k   = floor(ang / sec);
    float loc = ang - k * sec - 0.5 * sec;
    float poly = cos(0.5 * sec) / max(cos(loc), 0.15);
    return r / max(poly, 0.25);
}

float eval_lens_dirt(float2 uv_asp) {
    float dirt = 0.0;

    float2 g1   = uv_asp * 14.0;
    int2   c1   = (int2)floor(g1);
    float2 f1   = frac(g1);
    [unroll]
    for (int dy = -1; dy <= 1; ++dy) {
        [unroll]
        for (int dx = -1; dx <= 1; ++dx) {
            int2 cell = c1 + int2(dx, dy);
            uint h = au2_pcg_hash((uint)(cell.x + 4096) * 1973u ^ (uint)(cell.y + 4096) * 9277u ^ 0x51A7u);
            float2 jitter = float2(au2_pcg_float(h), au2_pcg_float(h ^ 0x9E3779B9u));
            float  rad    = 0.12 + 0.28 * au2_pcg_float(h ^ 0xA5A5u);
            float  bri    = au2_pcg_float(h ^ 0x3C6EF372u);
            if (bri > 0.42) {
                float2 d  = (float2((float)dx, (float)dy) + jitter) - f1;
                float  rn = length(d) / max(rad, 0.05);
                float  disc = saturate(1.0 - rn * rn);
                float  rim  = exp(-pow(abs(rn - 0.82) * 5.0, 2.0)) * 0.45;
                dirt += (disc * disc * 0.55 + rim) * (bri - 0.42) * 1.4;
            }
        }
    }

    float2 g2 = uv_asp * 4.5;
    int2   c2 = (int2)floor(g2);
    float2 f2 = frac(g2);
    [unroll]
    for (int dy2 = -1; dy2 <= 1; ++dy2) {
        [unroll]
        for (int dx2 = -1; dx2 <= 1; ++dx2) {
            int2 cell2 = c2 + int2(dx2, dy2);
            uint h2 = au2_pcg_hash((uint)(cell2.x + 2048) * 3571u ^ (uint)(cell2.y + 2048) * 6133u ^ 0xB4D1u);
            float2 jitter2 = float2(au2_pcg_float(h2), au2_pcg_float(h2 ^ 0x7F4A7C15u));
            float2 d2  = (float2((float)dx2, (float)dy2) + jitter2) - f2;
            float  w2  = exp(-dot(d2, d2) * 3.8);
            dirt += w2 * 0.35 * au2_pcg_float(h2 ^ 0x12345u);
        }
    }

    return saturate(dirt);
}

[numthreads(16, 16, 1)]
void cs_optical_flares(uint3 gid : SV_DispatchThreadID) {
    if (gid.x >= g_width || gid.y >= g_height) return;

    float2 dims   = max(float2((float)g_width, (float)g_height), float2(1.0, 1.0));
    float  aspect = dims.x / dims.y;
    float2 uv     = (float2(gid.xy) + 0.5) / dims;
    float2 ctr    = float2(0.5, 0.5);
    float2 light  = float2(g_light_u, g_light_v);

    float2 p_asp = (uv    - ctr) * float2(aspect, 1.0);
    float2 l_asp = (light - ctr) * float2(aspect, 1.0);
    float2 d_l   = p_asp - l_asp;

    float  sc    = max(g_scale, 0.1);
    float  r_l   = length(d_l) / sc;
    float3 tint  = max(float3(g_tint_r, g_tint_g, g_tint_b), 0.0);
    float  blades = clamp(round(g_blades), 4.0, 12.0);
    float  disp   = clamp(g_chroma_disp, 0.0, 1.0);

    float3 flare = float3(0.0, 0.0, 0.0);

    float core_hot  = 1.0 / (1.0 + r_l * r_l * 280.0);
    float core_halo = exp(-r_l * 7.5) * 0.95 + exp(-r_l * 2.4) * 0.25;
    flare += tint * (core_hot * 3.2 + core_halo * 1.15);

    if (g_starburst > 0.001) {
        float ang   = ((abs(d_l.x) + abs(d_l.y) > 1e-7f) ? atan2(d_l.y, d_l.x) : 0.0f) + g_blade_rot;
        uint  b_u   = (uint)blades;
        float n_spk = ((b_u & 1u) != 0u) ? (blades * 2.0) : blades;
        float spike_base = abs(cos(ang * (n_spk * 0.5)));
        float spike_sharp = pow(max(spike_base, 1e-5), 26.0);
        float radial_fall = exp(-r_l * 4.2) / (1.0 + r_l * 6.0);

        float3 spec_mod = float3(
            0.85 + 0.30 * cos(r_l * 24.0 + 0.0),
            0.85 + 0.30 * cos(r_l * 24.0 + 2.094),
            0.85 + 0.30 * cos(r_l * 24.0 + 4.188)
        );
        float3 sb_col = lerp(tint, tint * spec_mod, disp * 0.65);
        flare += sb_col * (spike_sharp * radial_fall * 2.6 * g_starburst);
    }

    if (g_anamorphic > 0.001) {
        float dx_a = abs(d_l.x) / sc;
        float dy_a = abs(d_l.y) / sc;
        float streak_core = exp(-dy_a * 95.0) * exp(-dx_a * 2.1);
        float streak_wing = exp(-dy_a * 24.0) * exp(-dx_a * 0.95) * 0.35;
        float3 anamo_col  = lerp(tint, float3(0.32, 0.62, 1.35) * max(au2_luma(tint), 0.35), 0.65);
        flare += anamo_col * ((streak_core * 1.8 + streak_wing) * g_anamorphic);
    }

    float ghost_irrad = 0.0;
    if (g_ghost_str > 0.001) {
        static const float kGhostPos[8]   = { -1.65, -1.15, -0.78, -0.42, -0.16,  0.34,  0.68,  1.35 };
        static const float kGhostRad[8]   = {  0.22,  0.11,  0.16,  0.075, 0.055, 0.09,  0.14,  0.19 };
        static const float kGhostRing[8]  = {  0.75,  0.20,  0.55,  0.10,  0.30,  0.40,  0.65,  0.85 };
        static const float kGhostGain[8]  = {  0.28,  0.42,  0.35,  0.55,  0.48,  0.38,  0.32,  0.24 };
        static const float3 kGhostTint[8] = {
            float3(0.45, 0.75, 1.20),
            float3(1.10, 0.65, 0.35),
            float3(0.40, 1.05, 0.85),
            float3(0.95, 0.45, 1.15),
            float3(1.15, 0.95, 0.45),
            float3(0.35, 0.85, 1.10),
            float3(1.05, 0.55, 0.75),
            float3(0.55, 0.95, 1.15)
        };

        float2 axis = l_asp;
        float  axis_len = length(axis);
        float2 axis_dir = (axis_len > 1e-4) ? (axis / axis_len) : float2(1.0, 0.0);

        [unroll]
        for (uint g = 0u; g < 8u; ++g) {
            float  tk  = kGhostPos[g];
            float  rk  = kGhostRad[g] * sc;
            float2 gp  = axis * tk;
            float  ca  = disp * 0.032 * sc * (0.4 + abs(tk));

            float d_r = iris_polygon_dist(p_asp - (gp + axis_dir * ca), blades, g_blade_rot) / max(rk, 0.01);
            float d_g = iris_polygon_dist(p_asp - gp,                   blades, g_blade_rot) / max(rk, 0.01);
            float d_b = iris_polygon_dist(p_asp - (gp - axis_dir * ca), blades, g_blade_rot) / max(rk, 0.01);

            float3 dn = float3(d_r, d_g, d_b);
            float3 fill = saturate(1.0 - dn * dn);
            fill = fill * fill;
            float3 ring = exp(-pow(abs(dn - 0.86) * 7.5, 2.0));
            float3 g_shape = lerp(fill, ring, kGhostRing[g]);

            float vig = saturate(1.25 - 0.25 * length(gp));
            float3 g_rgb = g_shape * kGhostTint[g] * (kGhostGain[g] * vig * g_ghost_str);
            flare += g_rgb * lerp(float3(1.0, 1.0, 1.0), tint, 0.35);
            ghost_irrad += au2_luma(g_rgb);
        }
    }

    if (g_hoop_str > 0.001) {
        float hoop_rad = 0.42 * sc;
        float hoop_w   = 0.045 * sc;
        float r_r = abs(length(d_l) - hoop_rad * (1.0 + 0.045 * disp)) / max(hoop_w, 0.005);
        float r_g = abs(length(d_l) - hoop_rad)                        / max(hoop_w, 0.005);
        float r_b = abs(length(d_l) - hoop_rad * (1.0 - 0.045 * disp)) / max(hoop_w, 0.005);
        float3 hoop = float3(exp(-r_r * r_r * 2.5), exp(-r_g * r_g * 2.5), exp(-r_b * r_b * 2.5));
        float ang_dl = (abs(d_l.x) + abs(d_l.y) > 1e-7f) ? atan2(d_l.y, d_l.x) : 0.0f;
        float ang_la = (abs(l_asp.x) + abs(l_asp.y) > 1e-7f) ? atan2(l_asp.y, l_asp.x) : 0.0f;
        float az_mod = 0.65 + 0.35 * cos(ang_dl * 2.0 - ang_la * 2.0);
        flare += hoop * tint * (0.45 * az_mod * g_hoop_str);
    }

    if (g_dirt_str > 0.001) {
        float dirt_mask = eval_lens_dirt(uv * float2(aspect, 1.0));
        float irrad = saturate(exp(-r_l * 1.45) * 1.35 + ghost_irrad * 1.5 + 0.12 * g_anamorphic * exp(-abs(d_l.y) * 8.0));
        flare += tint * (dirt_mask * irrad * 0.95 * g_dirt_str);
    }

    flare = max(flare * max(g_intensity, 0.0), 0.0);

    float4 src = au2_sanitize_hdr_color(g_src_color.Load(int3((int)gid.x, (int)gid.y, 0)));
    if (g_flare_only != 0u) {
        float out_a = saturate(max(flare.r, max(flare.g, flare.b)));
        g_dst_color[gid.xy] = au2_sanitize_hdr_color(float4(flare, out_a));
        return;
    }

    float3 comp_rgb = src.rgb + flare;
    float  comp_a   = saturate(src.a + saturate(au2_luma(flare) * 0.35));
    g_dst_color[gid.xy] = au2_sanitize_hdr_color(float4(comp_rgb, comp_a));
}
