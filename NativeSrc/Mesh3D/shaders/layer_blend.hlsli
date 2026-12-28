#ifndef MESH3D_LAYER_BLEND_HLSLI
#define MESH3D_LAYER_BLEND_HLSLI

// Premultiplied, foreground first. Opacity and coverage are already in src.
// Only the overlap uses the blend function. Multiplying each term through by
// the overlap area removes all unpremultiply divisions, even for tiny alpha.
float4 layer_blend(float4 src, float4 dst, uint mode) {
    float a = saturate(src.a), b = saturate(dst.a);
    // Particle light carries RGB with zero alpha. It has no blend overlap,
    // but light behind a foreground layer is still attenuated by that layer.
    if (mode == 0 || a <= 0 || b <= 0) return src + dst * (1 - a);
    float ab = a * b;
    float3 s = src.rgb * b, d = dst.rgb * a;
    float3 m;
    switch (mode) {
        case 1: m = s + d; break;
        case 2: m = d - s; break;
        case 3: m = src.rgb * dst.rgb; break;
        case 4: m = s + d - src.rgb * dst.rgb; break;
        case 5: {
            float3 doubled = 2 * src.rgb * dst.rgb;
            m = d < 0.5 * ab ? doubled : 2 * (s + d) - ab - doubled;
            break;
        }
        case 6: m = max(s, d); break;
        case 7: m = min(s, d); break;
        case 8:
        case 9: {
            float delta = dot(s - d, float3(0.299, 0.587, 0.114));
            m = mode == 8 ? d + delta : s - delta;
            break;
        }
        case 10: m = max(max(s, 0) + max(d, 0) - ab, 0); break;
        case 11: m = clamp(d + 2 * s - ab, 0, 2 * ab); break;
        case 12: m = abs(d - s); break;
        default: m = s; break;
    }
    float3 rgb = src.rgb * (1 - b) + dst.rgb * (1 - a) + m;
    return float4(clamp(rgb, -65504, 65504), a + (1 - a) * b);
}

// AviUtl2 evaluates the blend against the current framebuffer color even
// when the backdrop is partially covered. The independent texture API
// above keeps its isolated, premultiplied Porter-Duff overlap semantics.
float4 host_layer_blend(float4 src, float4 dst, uint mode) {
    float a=saturate(src.a);
    float3 rgb;
    if (mode==11)
        rgb=dst.rgb*(1-a)+clamp((dst.rgb-1)*a+2*src.rgb,0,a);
    else
        rgb=layer_blend(src,float4(dst.rgb,1),mode).rgb;
    return float4(rgb,a+dst.a*(1-a));
}
#endif
