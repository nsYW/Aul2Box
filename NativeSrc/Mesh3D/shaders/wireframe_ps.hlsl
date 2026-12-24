#include "mesh3d_common.hlsli"

Texture2D<float>       g_tex_shadow  : register(t4);
SamplerComparisonState g_samp_shadow : register(s1);

PixelOutMRT psmain(MainVSOut pin, bool is_front_face : SV_IsFrontFace) {
    PixelOutMRT pout;
    uint mode = (uint)(g_render_params.x + 0.5);

    float3 N = normalize(pin.world_normal);
    if (!is_front_face) N = -N;

    float3 rgb   = g_wire_color.rgb;
    float  alpha = saturate(g_base_color.a);

    if (mode == 2u) {
        rgb = N * 0.5 + 0.5;
    } else if (mode == 3u) {
        float d = saturate(1.0 - pin.view_depth_p.x / max(g_viewport_params.w * 0.25, 1.0));
        rgb = float3(d * d, d, sqrt(d));
    } else if (mode == 4u) {
        float2 cell = floor(pin.uv * 16.0);
        float chk = frac((cell.x + cell.y) * 0.5) * 2.0;
        rgb = lerp(float3(pin.uv.x, pin.uv.y, 0.2), float3(0.9, 0.9, 0.95), chk * 0.35);
    } else if (mode == 5u) {
        float sh = 1.0;
        if (abs(pin.light_pos.w) > 1e-6) {
            float3 proj = pin.light_pos.xyz / pin.light_pos.w;
            float2 uv   = float2(proj.x * 0.5 + 0.5, -proj.y * 0.5 + 0.5);
            if (uv.x > 0.001 && uv.x < 0.999 && uv.y > 0.001 && uv.y < 0.999 && proj.z > 0.0 && proj.z < 1.0) {
                sh = g_tex_shadow.SampleCmpLevelZero(g_samp_shadow, uv, saturate(proj.z - g_shadow_params.y));
            }
        }
        rgb = float3(sh, sh * 0.95, sh * 0.85);
    } else {
        float3 V = normalize(g_camera_pos.xyz - pin.world_pos);
        float fres = pow(saturate(1.0 - abs(dot(N, V))), 2.0);
        rgb = g_wire_color.rgb * (0.85 + 0.65 * fres);
    }

    pout.color        = s3d_sanitize_hdr_color(float4(rgb * alpha, alpha));
    pout.linear_depth = s3d_sanitize_depth(pin.view_depth_p.x);
    pout.world_normal = float4(N, 1.0);
    return pout;
}
