// Framebuffer pixels use premultiplied alpha. Separate chromaticity and optical density.
float4 volume_input(float4 pixel, uint mode) {
    if (mode==0u) return 1;
    float4 c=au2_sanitize_hdr_color(pixel);
    float a=saturate(c.a);
    float3 rgb=clamp(c.rgb/max(a,1e-5),0,16);
    if (mode==2u) a*=saturate(dot(rgb,float3(0.2126,0.7152,0.0722)));
    return float4(mode==3u ? rgb : float3(1,1,1),a);
}

float volume_depth(Texture2D<float> depth, uint kind, float2 uv) {
    if (!kind) return 1e6;
    uint w,h;
    depth.GetDimensions(w,h);
    uint2 xy=min(uint2(uv*float2(w,h)),uint2(w-1,h-1));
    float d=au2_sanitize_scalar(depth.Load(int3(xy,0)));
    if (kind==2u) return d>0 ? lerp(16.0,0.5,saturate(d)) : 1e6;
    return d>1e-4 ? d : 1e6;
}
