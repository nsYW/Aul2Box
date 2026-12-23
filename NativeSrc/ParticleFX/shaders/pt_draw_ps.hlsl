#include "vol_common.hlsli"

struct PSIn {
    float4 clip_pos  : SV_Position;
    float2 quad_uv   : TEXCOORD0;
    float4 hdr_color : TEXCOORD1;
    float2 meta      : TEXCOORD2;
};

float4 psmain(PSIn inp) : SV_Target {
    float2 q = inp.quad_uv;
    float r2 = dot(q, q);
    if (r2 > 1.0) {
        discard;
    }
    float r = sqrt(r2);
    uint shape = (uint)(inp.meta.y + 0.5);

    float mask = 0.0;
    float core_hot = 0.0;

    if (shape == 0u) {
        float falloff = exp(-3.4 * r2) * smoothstep(1.0, 0.12, r);
        core_hot = exp(-14.0 * r2) * 0.85;
        mask = saturate(falloff);
    } else if (shape == 1u) {
        float disc = 1.0 - smoothstep(0.80, 0.98, r);
        float rim  = exp(-45.0 * (r - 0.78) * (r - 0.78)) * 0.45;
        mask = saturate(disc * (0.55 + rim));
        core_hot = rim * 0.35;
    } else if (shape == 2u) {
        float ax = abs(q.x);
        float ay = abs(q.y);
        float sx = 1.0 - smoothstep(0.15, 1.0, ax);
        float sy = exp(-6.5 * ay * ay) * (1.0 - smoothstep(0.65, 1.0, ay));
        mask = saturate(sx * sy * 1.25);
        core_hot = exp(-12.0 * (ax * ax * 0.35 + ay * ay)) * 0.65;
    } else {
        float twinkle = 0.70 + 0.30 * sin(inp.meta.x);
        float sp_h = exp(-18.0 * q.y * q.y) * (1.0 - smoothstep(0.0, 1.0, abs(q.x)));
        float sp_v = exp(-18.0 * q.x * q.x) * (1.0 - smoothstep(0.0, 1.0, abs(q.y)));
        float diam = saturate(1.0 - (abs(q.x) + abs(q.y)) * 1.35);
        mask = saturate((diam * 0.85 + (sp_h + sp_v) * 0.65) * twinkle);
        core_hot = exp(-18.0 * r2) * twinkle * 1.1;
    }

    float out_a = saturate(mask * inp.hdr_color.a);
    if (out_a < 1e-4) {
        discard;
    }

    float3 rgb = inp.hdr_color.rgb * out_a + (inp.hdr_color.rgb * 0.4 + 0.6) * core_hot * out_a;
    return au2_sanitize_hdr_color(float4(rgb, out_a));
}
