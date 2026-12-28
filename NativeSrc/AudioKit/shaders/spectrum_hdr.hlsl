Texture2D<float4> source : register(t0);
RWTexture2D<float4> destination : register(u0);
cbuffer Spectrum : register(b0) {
    float boost;
    float pulse;
    uint mode;
    uint padding;
};

float sane(float value, float upper) {
    return (asuint(value) & 0x7F800000u) == 0x7F800000u ? 0.0f : clamp(value, 0.0f, upper);
}

[numthreads(16,16,1)]
void csmain(uint3 tid : SV_DispatchThreadID) {
    uint w, h;
    destination.GetDimensions(w, h);
    if (tid.x >= w || tid.y >= h) return;
    float4 s = source.Load(int3(tid.xy, 0));
    float a = sane(s.a, 1.0f);
    if (a < 1e-5f) {
        destination[tid.xy] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }
    float3 rgb = max(s.rgb / a, 0.0f);
    float lum = dot(rgb, float3(0.2126f, 0.7152f, 0.0722f));
    float hot = smoothstep(0.55f, 1.35f, lum);
    float3 tint = mode == 1u ? float3(0.32f, 0.34f, 0.42f) : float3(0.35f, 0.35f, 0.42f);
    float gain = mode == 1u ? 0.22f : 0.25f;
    float3 c = (rgb * max(boost, 0.1f) + tint * hot * (0.4f + pulse)) * (1.0f + pulse * gain);
    c = float3(sane(c.x, 65000.0f), sane(c.y, 65000.0f), sane(c.z, 65000.0f));
    destination[tid.xy] = float4(c * a, a);
}
