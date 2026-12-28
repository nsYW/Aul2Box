#include "layer_blend.hlsli"
#include "layer_sample.hlsli"
// Media pixels are already premultiplied by the host. Keep linear HDR and alpha.
cbuffer Layer : register(b0) {
    row_major float4x4 localToView;
    row_major float4x4 projection;
    float2 imageSize;
    float opacity;
    uint blendMode;
    float4 maskX, maskY;
};
struct Varyings {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float viewZ : TEXCOORD1;
};
Varyings layer_vs(uint id : SV_VertexID) {
    static const uint corners[6]={0,1,2,2,1,3};
    Varyings o;
    uint v=corners[id];
    o.uv=float2(v&1,v>>1);
    float4 view=mul(float4((o.uv-.5)*imageSize,0,1),localToView);
    o.position=mul(view,projection);
    o.viewZ=view.z;
    return o;
}
Texture2D<float4> source : register(t0);
SamplerState filtering : register(s0);
Texture2D<float4> backdrop : register(t1);
Texture2D<float4> clipSource : register(t2);
float4 layer_pixel(Varyings i) {
    float4 p=source.SampleLevel(filtering,i.uv,0);
    if (!all(isfinite(p))) return 0;
    p.a=saturate(p.a);
    return p*opacity;
}

float4 layer_direct(Varyings i) : SV_Target {
    float4 p;
    // Match the host's four quarter-pixel positions on transformed media.
    // A transparent sampler border keeps the last texel from leaking out.
    // Aligned pixels retain the cheaper single fetch and their original detail.
    // A pixel projects to a parallelogram in source space. Tiny rotations
    // and nearly unit scales stay sharp until either span exceeds 1.05 texels.
    // Evaluate locally so the two ends of a tilted sprite can differ.
    float2 dx=ddx(i.uv), dy=ddy(i.uv);
    float2 span=(abs(dx)+abs(dy))*imageSize;
    [branch] if ((blendMode&0x80000000u)!=0 && any(span>1.05)) {
        dx*=0.25;
        dy*=0.25;
        float2 a=dx+dy, b=dx-dy;
        p=(source.SampleLevel(filtering,i.uv+a,0)+source.SampleLevel(filtering,i.uv-a,0)+
           source.SampleLevel(filtering,i.uv+b,0)+source.SampleLevel(filtering,i.uv-b,0))*0.25;
        if (!all(isfinite(p))) p=0;
        p.a=saturate(p.a);
        p*=opacity;
    } else p=layer_pixel(i);
    return p;
}

float4 layer_ps(Varyings i) : SV_Target {
    float4 p=layer_direct(i);
    [branch] if (maskY.w!=0) {
        float3 xy=float3(i.position.xy,1);
        float2 uv=float2(dot(xy,maskX.xyz),dot(xy,maskY.xyz));
        if (any(uv<0) || any(uv>=1)) discard;
        float coverage=clipSource.SampleLevel(filtering,uv,0).a;
        p*=isfinite(coverage) ? saturate(coverage)*maskX.w : 0;
    }
    uint mode=blendMode&0xff;
    [branch] if (mode!=0) {
        float4 dst=backdrop.Load(int3(i.position.xy,0));
        if ((blendMode&0x40000000u)!=0) return host_layer_blend(p,dst,mode);
        return layer_blend(p,dst,mode);
    }
    return p;
}

// Share the per-sample fragment list with the live Mesh3D camera and ParticleFX.
struct Node {float4 rgba; float depth; uint next;};
cbuffer Gather : register(b1) {
    float4 gatherU : packoffset(c11);
    float4 gatherV : packoffset(c12);
    float4 gatherZ : packoffset(c13);
};
cbuffer Tile : register(b5) {
    uint2 origin, extent;
    uint samples, capacity;
    uint2 flags;
};
RWStructuredBuffer<uint> heads : register(u0);
RWStructuredBuffer<Node> nodes : register(u1);
[earlydepthstencil]
void layer_collect(Varyings i, uint coverage : SV_Coverage, uint tri : SV_PrimitiveID) {
    float2 dx=ddx(i.uv), dy=ddy(i.uv);
    bool direct=(flags.x&8u)!=0;
    uint2 px=uint2(i.position.xy)-(direct ? uint2(0,0) : origin);
    if (any(px>=extent) || !isfinite(i.viewZ) || i.viewZ>=0) return;
    coverage &= (1u<<samples)-1u;
    float z=i.viewZ;
    float4 p;
    [branch] if (maskX.z!=0)
        p=projected_sample(source,filtering,i.position.xy-float2(gatherU.w,gatherV.w),
            gatherU.xyz,gatherV.xyz,gatherZ.xyz,imageSize,opacity,maskX.z==2,z);
    else p=media_sample(source,filtering,i.uv,dx,dy,imageSize,opacity);
    if (p.a<=0 || coverage==0) return;
    // Full coverage allocates consecutive identical samples. A single
    // split edge invalidates that invariant for the rest of this run.
    if (direct && coverage!=((1u<<samples)-1)) {
        uint pixel=px.y*extent.x+px.x;
        InterlockedOr(heads[1+extent.x*extent.y*samples+(pixel>>5)],1u<<(pixel&31));
    }
    // The media shader interpolates the texture and depth at the pixel
    // center. Allocate one contiguous run for all covered MSAA samples.
    uint slot;
    if (direct) {
        // The scissor bounds and the two-triangle draw bound all writes.
        // A dense patch no longer serializes on one global atomic counter.
        uint2 size=uint2(maskX.xy);
        uint2 q=px-origin;
        if (tri>=2 || any(q>=size)) return;
        uint area=size.x*size.y;
        slot=flags.y-((2-tri)*area-q.y*size.x-q.x)*samples;
    } else {
        InterlockedAdd(heads[0],countbits(coverage),slot);
    }
    Node node;
    node.rgba=p;
    if (maskY.w!=0) {
        float q=dot(maskY.xyz,float3(i.position.xy,1));
        if (abs(q)>1e-6) {
            float hit=maskY.w/q;
            if (isfinite(hit) && hit<0) z=hit;
        }
    }
    node.depth=-max(1e-5,-z);
    uint base=1+(px.y*extent.x+px.x)*samples;
    [loop] while (coverage && slot<capacity) {
        uint head=base+firstbitlow(coverage);
        InterlockedExchange(heads[head],slot+1,node.next);
        nodes[slot++]=node;
        coverage &= coverage-1;
    }
}
