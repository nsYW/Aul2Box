#include "vol_common.hlsli"

Texture2D<float4>   g_src_tex  : register(t0);
Texture3D<float>    g_stbn_tex : register(t1);
RWTexture2D<float4> g_dst_tex  : register(u0);

Texture2D<float> g_scene_depth : register(t4);
cbuffer CBVolFireSmoke : register(b0) {
    uint  width;
    uint  height;
    uint  sub_mode;
    uint  march_steps;

    float temp_kelvin;
    float curl_turb;
    float density_scale;
    float emission_boost;

    float rise_speed;
    float plume_scale;
    float smoke_extinct;
    float sim_time;

    uint  tonemap_mode;
    uint  composite_src;
    float frame_index;
    uint  has_stbn;
    uint  source_mode;
    uint  depth_kind;
    float depth_near;
    float depth_far;
};
#include "volume_input.hlsli"


SamplerState g_linear : register(s0);
float2 sample_fire_volume(float3 p, float drive) {
    float sc = max(plume_scale, 0.2);
    float3 q = p / sc;

    float env = 0.0;
    float temp_bias = 0.0;
    if (sub_mode == 0u) {
        float h = saturate((q.y + 1.15) * 0.44);
        float cone_r = lerp(0.85, 0.18, pow(max(h, 1e-4), 0.85));
        float radial = length(q.xz) / max(cone_r, 0.05);
        float vert = smoothstep(0.0, 0.12, h) * (1.0 - smoothstep(0.72, 1.0, h));
        env = saturate(1.0 - radial * radial) * vert;
        temp_bias = saturate(1.18 - h * 1.15 - radial * 0.45);
    } else if (sub_mode == 1u) {
        float r = length(q);
        float expand = 0.65 + 0.45 * sin(sim_time * 0.8) * 0.25 + 0.35;
        float sphere = saturate(1.0 - (r / max(expand * 1.15, 0.3)));
        env = sphere * sphere;
        temp_bias = saturate(1.25 - r * 0.92);
    } else {
        float h = saturate((q.y + 1.2) * 0.42);
        float col_r = lerp(0.45, 1.15, h);
        float radial = length(q.xz) / max(col_r, 0.05);
        float vert = smoothstep(0.0, 0.14, h) * (1.0 - smoothstep(0.75, 1.0, h));
        env = saturate(1.0 - radial * radial) * vert;
        temp_bias = saturate(0.28 - h * 0.45);
    }

    if (source_mode!=0u) {
        float falloff=saturate(1.0-q.z*q.z);
        env=falloff*drive;
        temp_bias=sub_mode==2u ? 0.18 : (sub_mode==1u ? 1.2 : 0.95)*sqrt(falloff);
    }
    if (env <= 0.001) return float2(0.0, 0.0);

    float3 adv = q * 1.85 - float3(0.0, sim_time * rise_speed, 0.0);
    float3 curl = sv_curl_noise3d(adv * 0.72);
    float3 warped = adv + curl * (0.42 * max(curl_turb, 0.0));

    float n0 = sv_opensimplex2s_grad(warped).x * 0.5 + 0.5;
    float n1 = sv_opensimplex2s_grad(warped * 2.15 + float3(5.2, -3.1, 7.4)).x * 0.5 + 0.5;
    float n2 = sv_worley3d(warped * 3.10);
    float fbm = saturate(n0 * 0.52 + n1 * 0.30 + n2 * 0.18);

    float dens = saturate((env * 1.25 + (fbm - 0.42) * 0.85)) * env;
    dens = max(dens - 0.06, 0.0) * density_scale;

    float temp01 = saturate(temp_bias * (0.55 + 0.75 * fbm) - (1.0 - env) * 0.35);
    return float2(dens, temp01);
}

[numthreads(8, 8, 1)]
void csmain(uint3 dtid : SV_DispatchThreadID) {
    if (dtid.x >= width || dtid.y >= height) return;

    float2 uv = (float2(dtid.xy) + 0.5) / float2((float)width, (float)height);
    float aspect = (float)width / max((float)height, 1.0);
    float2 ndc = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);

    float3 ro = float3(0.0, 0.0, -3.6);
    float3 rd = normalize(float3(ndc.x * aspect * 0.52, ndc.y * 0.52, 1.0));

    float bound_r = 1.95 * max(plume_scale, 0.2);
    float b = dot(ro, rd);
    float c = dot(ro, ro) - bound_r * bound_r;
    float disc = b * b - c;

    float3 accum_rgb = float3(0.0, 0.0, 0.0);
    float  transmittance = 1.0;

    if (source_mode!=0u) disc=1.0;
    float scene_z = volume_depth(g_scene_depth, depth_kind, uv, depth_near, depth_far);
    float3 tint=1.0;
    if (disc > 0.0) {
        float sq = sqrt(disc);
        float t0 = max(-b - sq, 0.05);
        float t1 = max(-b + sq, t0);
        if (source_mode!=0u) {
            t0=max(0.05,(3.6-plume_scale)/rd.z);
            t1=(3.6+plume_scale)/rd.z;
        }
        float stop=min(t1,scene_z/rd.z);
        uint steps = clamp(march_steps, 16u, 80u);
        float dt = (t1 - t0) / (float)steps;

        uint  frame_u = (uint)max(frame_index, 0.0f);
        float jitter = au2_stbn_or_ign(g_stbn_tex, has_stbn, dtid.xy, frame_u);
        float t = t0 + dt * jitter;

        float3 key_dir = normalize(float3(0.55, 0.75, -0.35));
        float  peak_T  = clamp(temp_kelvin, 1000.0, 6500.0);

        [loop]
        for (uint s = 0u; s < steps && t<stop; ++s) {
            if (transmittance < 0.01) break;

            float3 p = ro + rd * t;
            float drive=1;
            if (source_mode!=0u) {
                float age=saturate(0.5+0.5*p.z/plume_scale);
                float2 offset=float2(sin(uv.y*24+sim_time*rise_speed+age*5)*curl_turb*0.009,
                                     rise_speed*0.09)*age;
                if (sub_mode==1u) offset=(0.5-uv)*(0.12+0.08*sin(sim_time*2))*age;
                float2 st=uv+offset;
                float4 ink=volume_input(g_src_tex.SampleLevel(g_linear,st,0),source_mode);
                drive=all(saturate(st)==st) ? ink.a : 0;
                tint=ink.rgb;
            }
            float2 vol = sample_fire_volume(p,drive);
            float dens = vol.x;
            float t01  = vol.y;

            if (dens > 0.002) {
                float sh_od = 0.0;
                [loop]
                for (uint ls = 1u; ls <= 3u; ++ls) {
                    float3 sp = p + key_dir * (0.28 * (float)ls * max(plume_scale, 0.2));
                    sh_od += sample_fire_volume(sp,drive).x * 0.28;
                }
                float shadow = exp(-sh_od * max(smoke_extinct, 0.2));

                float3 smoke_albedo = (sub_mode == 2u) ? float3(0.55, 0.58, 0.62) : float3(0.16, 0.14, 0.13);
                float3 smoke_lit = smoke_albedo * (0.14 + 0.86 * shadow);

                float local_T = lerp(750.0, peak_T, pow(max(t01, 1e-4), 1.15));
                float3 bb_emit = sv_blackbody_hdr(local_T) * max(emission_boost, 0.0);
                float emit_w = (sub_mode == 2u) ? (smoothstep(0.65, 0.98, t01) * 0.25) : smoothstep(0.18, 0.85, t01);
                float3 emission = bb_emit * emit_w * (0.65 + 1.45 * dens);

                float sigma_t = dens * (1.2 + max(smoke_extinct, 0.0) * 1.1);
                float ds = min(dt,stop-t+dt*jitter);
                float step_tr = exp(-sigma_t * ds);
                float3 step_rad = smoke_lit * (1.0 - step_tr) + emission * ds * 1.65;

                accum_rgb     += transmittance * step_rad * tint;
                transmittance *= step_tr;
            }
            t += dt;
        }
    }

    float vol_a = saturate(1.0 - transmittance);
    float3 out_rgb = accum_rgb;
    float  out_a   = vol_a;

    if (composite_src != 0u) {
        // Strict IEEE-754 sanitization of input layer (eradicating any NaN/±Inf poison pixels!)
        float4 src = au2_sanitize_hdr_color(g_src_tex.Load(int3(dtid.xy, 0)));
        out_rgb = accum_rgb + src.rgb * transmittance;
        out_a   = saturate(vol_a + src.a * transmittance);
    }

    out_rgb = sv_agx_tonemap_premul(out_rgb, out_a, tonemap_mode);
    g_dst_tex[dtid.xy] = au2_sanitize_hdr_color(float4(out_rgb, out_a));
}
