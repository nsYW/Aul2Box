#include "../../Mesh3D/shaders/layer_blend.hlsli"
cbuffer Projection : register(b0) {
    float2 scale;
    float2 imageSize;
    uint blendMode;
};
Texture2D<float4> source : register(t0);
Texture2D<float4> backdrop : register(t1);
SamplerState linear_clamp : register(s0);

struct Varying {
    float4 position : SV_Position;
    float4 attributes : TEXCOORD0;
};

Varying sprite_vs(float3 pos : POSITION, float4 attributes : TEXCOORD0) {
    Varying o;
    // Offscreen coordinates are target-centred, positive Y down. Keep W
    // homogeneous so sampling remains perspective-correct for tilted quads.
    o.position=float4(pos.xy*scale,0,1+pos.z*(1.0/1024.0));
    // A color batch has no texture. Script2 and the 2.1.24 resource
    // callback multiply straight RGB by vertex alpha before interpolation.
    if (imageSize.x==0) attributes.rgb*=attributes.a;
    o.attributes=attributes;
    return o;
}

// One backdrop snapshot per call. For ordinary modes each fragment
// contributes to the ordered source-over batch. Virtual-buffer alpha
// modes instead replace the pixel with a result against the snapshot.
float4 composite(float4 src,float2 pixel) {
    float4 result=src;
    [branch] if (blendMode!=0) {
        float4 dst=backdrop.Load(int3(pixel,0));
        if (blendMode<13) {
            result.rgb=host_layer_blend(src,dst,blendMode).rgb-dst.rgb*(1-saturate(src.a));
        } else {
            float a=src.a,b=dst.a;
            float sum=a+b;
            float opacity=saturate(sum);
            if (blendMode==16) {
                float diff=saturate(b-a);
                result=float4(dst.rgb*(diff/max(b,1e-7)),diff);
            } else if (blendMode==17) {
                float over=a+b*(1-a);
                result=float4((src.rgb+dst.rgb*(1-a))*(opacity/max(over,1e-7)),opacity);
            } else {
                if (blendMode==15) opacity=max(a,b);
                result=float4((src.rgb+dst.rgb)*(opacity/max(sum,1e-7)),opacity);
            }
        }
    }
    return result;
}

float4 sprite_ps(Varying i) : SV_Target {
    // Both the borrowed object and the destination use premultiplied RGBA.
    float2 uv=i.attributes.xy, dx=ddx(uv), dy=ddy(uv);
    float4 p;
    float2 span=(abs(dx)+abs(dy))*imageSize;
    // Select X and Y sample counts independently. The projected U and V
    // spans change across a tilted quad, even within the same triangle.
    [branch] if (any(span>1.05)) {
        int2 grid=clamp(1+(int2)((min(span,64.0)+1.0)*.5),int2(1,1),int2(16,16));
        p=0;
        float2 step=rcp(float2(grid));
        [loop] for(int y=0;y<grid.y;++y) {
            [loop] for(int x=0;x<grid.x;++x) {
                float2 offset=(float2(x,y)+.5)*step-.5;
                p+=source.SampleLevel(linear_clamp,uv+offset.x*dx+offset.y*dy,0);
            }
        }
        p*=step.x*step.y;
    } else p=source.SampleLevel(linear_clamp,uv,0);
    return composite(p*i.attributes.z,i.position.xy);
}

float4 sprite_color_ps(Varying i) : SV_Target {
    // VERTEX_COLOR contains premultiplied RGBA, with no texture input.
    return composite(i.attributes,i.position.xy);
}
