#include "mesh3d_common.hlsli"

Texture2D<float4> accum : register(t0);
Texture2D<float> reveal : register(t1);
Texture2DMS<float4> accum_ms : register(t2);
Texture2DMS<float> reveal_ms : register(t3);

float4 composite(float4 weighted, float transmittance) {
    float a = saturate(1.0 - transmittance);
    if (weighted.a <= 0 || a == 0) return 0;
    float3 rgb = weighted.rgb * (a / max(weighted.a, 1e-8));
    return s3d_sanitize_hdr_color(float4(rgb, a));
}

float4 ps_resolve(float4 pos : SV_Position) : SV_Target {
    int3 p = int3(pos.xy,0);
    return composite(accum.Load(p), reveal.Load(p));
}

// Resolve each covered MSAA sample before averaging the final premultiplied color.
float4 ps_resolve_ms(float4 pos : SV_Position, uint sample_id : SV_SampleIndex) : SV_Target {
    int2 p = int2(pos.xy);
    return composite(accum_ms.Load(p,sample_id), reveal_ms.Load(p,sample_id));
}
