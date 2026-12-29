#include "mesh3d_common.hlsli"

Texture2D<float4> g_src  : register(t0);
SamplerState      g_samp : register(s0);

struct FullscreenVSOut {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

float4 psmain(FullscreenVSOut pin) : SV_Target {
    return s3d_sanitize_hdr_color(g_src.SampleLevel(g_samp, pin.uv, 0.0));
}

#include "plane_blend.hlsli"
Texture2D<float4> g_backdrop : register(t1);

// Subtractive blends carry a signed contribution until backdrop composition.
float4 media_contribution(float4 v) {
    v=s3d_sanitize_hdr(v);
    v.a=saturate(v.a);
    return v;
}

float4 ps_scene_blit(FullscreenVSOut pin) : SV_Target {
    int3 pixel=int3(pin.pos.xy,0);
    return plane_blend(media_contribution(g_src.Load(pixel)),g_backdrop.Load(pixel));
}

Texture2DMS<float4> g_scene_ms : register(t0);

float4 ps_scene_resolve(FullscreenVSOut pin) : SV_Target {
    int2 pixel=int2(pin.pos.xy);
    uint w,h,n;
    g_scene_ms.GetDimensions(w,h,n);
    // Hardware resolves may round halfway cases away from zero. Use
    // exactly the same sample order and tie-to-even rounding as ps_planes.
    precise float4 sum=0;
    [loop] for (uint i=0;i<n;++i) sum+=g_scene_ms.Load(pixel,i);
    float4 fg=media_contribution(plane_average(sum,n));
    return plane_blend(fg,g_backdrop.Load(int3(pixel,0)));
}

Texture2D<float>  g_model_z   : register(t1);
Texture2D<float>  g_field_z   : register(t2);
Texture2D<float4> g_field_rgb : register(t3);
cbuffer ParticleOverlay : register(b3) {
    float zScale, zOffset, feather, sameSize;
};

float4 visible_particle(int2 px,float meshZ) {
    float rz=g_field_z.Load(int3(px,0));
    if (rz<=0) return 0;
    float gap=meshZ-(1e-4/rz*zScale+zOffset);
    float coverage=feather>0 ? smoothstep(-feather,feather,gap) : step(0,gap);
    return g_field_rgb.Load(int3(px,0))*coverage;
}

float4 ps_particle_overlay(FullscreenVSOut pin) : SV_Target {
    int2 px=int2(pin.pos.xy);
    float4 m=s3d_sanitize_hdr_color(g_src.Load(int3(px,0)));
    if (m.a<=0) return m;
    float z=g_model_z.Load(int3(px,0));
    if (z<=0 || z>=9.9e5) return m;
    float4 p;
    [branch] if (sameSize>0) {
        p=visible_particle(px,z);
    } else {
        uint w,h;
        g_field_z.GetDimensions(w,h);
        float2 q=pin.uv*float2(w,h)-.5;
        int2 base=int2(floor(q));
        float2 t=frac(q);
        p=0;
        [unroll] for (int k=0;k<4;++k) {
            int2 off=int2(k&1,k>>1);
            float2 weight=lerp(1-t,t,float2(off));
            int2 tap=clamp(base+off,int2(0,0),int2(w,h)-1);
            p+=visible_particle(tap,z)*(weight.x*weight.y);
        }
    }
    // The host already contains P over B. Keep the mesh alpha for the
    // hardware blend and correct just its RGB to obtain P over (M over B).
    m.rgb=m.rgb*(1-saturate(p.a))+p.rgb*m.a;
    return s3d_sanitize_hdr_color(m);
}
