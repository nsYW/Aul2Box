// Framebuffer pixels use premultiplied alpha. Separate chromaticity and optical density.
float4 volume_input(float4 pixel, uint mode) {
    if (mode==0u) return 1;
    float4 c=au2_sanitize_hdr_color(pixel);
    float a=saturate(c.a);
    float3 rgb=clamp(c.rgb/max(a,1e-5),0,16);
    if (mode==2u) a*=saturate(dot(rgb,float3(0.2126,0.7152,0.0722)));
    return float4(mode==3u ? rgb : float3(1,1,1),a);
}

float volume_decode_depth(float d_raw, uint kind, float z_near, float z_far) {
    float d = au2_sanitize_scalar(d_raw);
    if (kind == 1u) {
        return (d > 1e-4f && d < 1000.0f) ? d : 1.0e6f;
    }
    if (kind == 2u) {
        if (d <= 1e-4f) return 1.0e6f;
        float zn = max(z_near, 1e-3f);
        float zf = max(z_far, zn + 1e-3f);
        return lerp(zf, zn, saturate(d));
    }
    return 1.0e6f;
}

float volume_depth(Texture2D<float> depth, uint kind, float2 uv, float z_near, float z_far) {
    if (kind == 0u) return 1.0e6f;
    uint w, h;
    depth.GetDimensions(w, h);
    uint2 xy = min(uint2(uv * float2(w, h)), uint2(w - 1u, h - 1u));
    return volume_decode_depth(depth.Load(int3(xy, 0)), kind, z_near, z_far);
}
