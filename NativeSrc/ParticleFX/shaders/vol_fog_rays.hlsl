#include "vol_common.hlsli"

Texture2D<float4>   g_src_tex   : register(t0);
Texture2D<float>    g_depth_tex : register(t1);
Texture3D<float>    g_stbn_tex  : register(t2);
SamplerState        g_samp_lin  : register(s0);
RWTexture2D<float4> g_dst_tex   : register(u0);

cbuffer CBVolFogRays : register(b0) {
    uint  width;
    uint  height;
    uint  march_steps;
    uint  depth_source_type; // 0 = none, 1 = Mesh3D linear meters, 2 = SmartFX normalized (near=1..far=0)

    float fog_density;
    float height_falloff;
    float godray_intensity;
    float cone_angle;

    float light_x;
    float light_y;
    float light_z;
    float sim_time;

    float4 light_color_tm;
    float4 misc_params;
    uint4  stbn_params; // x = has_stbn, y = frame_idx
};
#include "volume_input.hlsli"


[numthreads(8, 8, 1)]
void csmain(uint3 dtid : SV_DispatchThreadID) {
    if (dtid.x >= width || dtid.y >= height) return;

    float2 inv_sz = float2(1.0 / max((float)width, 1.0), 1.0 / max((float)height, 1.0));
    float2 uv = (float2(dtid.xy) + 0.5) * inv_sz;
    float aspect = (float)width / max((float)height, 1.0);
    float2 ndc = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);

    float4 src = au2_sanitize_hdr_color(g_src_tex.Load(int3(dtid.xy, 0)));

    float4 driver=volume_input(src,stbn_params.z);
    float scene_depth = 8.0;
    if (depth_source_type == 1u) {
        // Mesh3D linear view-space depth in meters
        float d_raw = au2_sanitize_scalar(g_depth_tex.SampleLevel(g_samp_lin, uv, 0.0));
        scene_depth = (d_raw > 1e-4) ? clamp(d_raw, 0.5, 24.0) : 16.0;
    } else if (depth_source_type == 2u) {
        // SmartFX normalized inverse depth (near = 1.0 .. far = 0.0)
        float d_raw = au2_sanitize_scalar(g_depth_tex.SampleLevel(g_samp_lin, uv, 0.0));
        scene_depth = lerp(16.0, 0.5, saturate(d_raw));
    } else {
        scene_depth = lerp(12.0, 3.2, src.a);
    }

    float3 ro = float3(0.0, 0.0, 0.0);
    float3 rd = normalize(float3(ndc.x * aspect * 0.55, ndc.y * 0.55, 1.0));

    float3 light_pos = float3(light_x * aspect * 2.2, light_y * 2.2, clamp(light_z, 0.8, 14.0));
    float3 spot_aim  = normalize(float3(-light_x * 0.35, -1.0, 0.25));
    float  cos_outer = cos(clamp(cone_angle, 0.15, 1.45));
    float  cos_inner = cos(clamp(cone_angle * 0.55, 0.08, 1.2));

    uint steps = clamp(march_steps, 16u, 64u);
    float max_dist = min(scene_depth, 16.0);
    float dt = max_dist / (float)steps;
    float jitter = au2_stbn_or_ign(g_stbn_tex, stbn_params.x, dtid.xy, stbn_params.y);
    float t = dt * jitter;

    float3 light_col = max(light_color_tm.rgb, 0.0);
    float  g_aniso   = clamp(misc_params.z, -0.5, 0.92);
    float  turb      = max(misc_params.x, 0.0);

    float3 vol_scatter = float3(0.0, 0.0, 0.0);
    float  transmittance = 1.0;

    [loop]
    for (uint s = 0u; s < steps; ++s) {
        if (transmittance < 0.02) break;
        float3 p = ro + rd * t;

        float h_fac = exp(-max(p.y + 1.2, 0.0) * max(height_falloff, 0.05));
        float wisp = 1.0;
        if (turb > 0.01) {
            float n = sv_opensimplex2s_grad(p * 0.45 + float3(sim_time * 0.15, -sim_time * 0.08, 0.0)).x * 0.5 + 0.5;
            wisp = lerp(1.0, 0.35 + 1.35 * n, saturate(turb));
        }
        float local_fog = max(fog_density, 0.0) * h_fac * wisp;

        float3 l_to_p = p - light_pos;
        float  l_dist = max(length(l_to_p), 0.15);
        float3 l_dir  = l_to_p / l_dist;
        float  spot_cos = dot(l_dir, spot_aim);
        float  cone_mask = smoothstep(cos_outer, cos_inner, spot_cos);
        float  atten = 1.0 / (1.0 + 0.18 * l_dist * l_dist);
        float  phase = sv_hg_phase(dot(rd, -l_dir), g_aniso);

        float3 cone_rad = light_col * (cone_mask * atten * phase * max(godray_intensity, 0.0) * 4.5);
        float3 amb_fog  = light_col * (0.18 * local_fog);

        float sigma_t = (local_fog * 0.35 + 0.02)*driver.a;
        float step_tr = exp(-sigma_t * dt);
        vol_scatter   += transmittance * (amb_fog + cone_rad * (0.25 + local_fog)) * dt;
        transmittance *= step_tr;
        t += dt;
    }

    float2 light_uv = float2(light_x * 0.5 + 0.5, 0.5 - light_y * 0.5);
    float2 ray_delta = (light_uv - uv) / 16.0;
    float2 cur_uv = uv;
    float  ray_decay = 1.0;
    float3 radial_shaft = float3(0.0, 0.0, 0.0);

    [loop]
    for (uint rs = 0u; rs < 16u; ++rs) {
        cur_uv += ray_delta;
        if (cur_uv.x >= 0.0 && cur_uv.x <= 1.0 && cur_uv.y >= 0.0 && cur_uv.y <= 1.0) {
            float4 s_px = au2_sanitize_hdr_color(g_src_tex.SampleLevel(g_samp_lin, cur_uv, 0.0));
            float lum = dot(s_px.rgb, float3(0.2126, 0.7152, 0.0722));
            float open_sky = saturate(1.0 - s_px.a * 0.85) + lum * 0.55;
            radial_shaft += light_col * open_sky * ray_decay;
        }
        ray_decay *= 0.90;
    }
    radial_shaft *= (max(godray_intensity, 0.0) * 0.045);

    float3 total_vol = (vol_scatter + radial_shaft * (0.35 + 0.65 * transmittance))*driver.rgb*driver.a;
    float3 out_rgb;
    float  out_a;
    if (misc_params.w > 0.5) {
        out_rgb = src.rgb * transmittance + total_vol;
        float vol_lum = dot(total_vol, float3(0.2126, 0.7152, 0.0722));
        out_a = saturate(max(src.a, saturate((1.0 - transmittance) + vol_lum * 0.5)));
    } else {
        out_rgb = total_vol;
        out_a = saturate(1.0 - transmittance + dot(total_vol, float3(0.3333, 0.3333, 0.3333)));
    }

    uint tm_mode = (uint)(light_color_tm.w + 0.5);
    out_rgb = sv_agx_tonemap_premul(out_rgb, out_a, tm_mode);
    g_dst_tex[dtid.xy] = au2_sanitize_hdr_color(float4(out_rgb, out_a));
}
