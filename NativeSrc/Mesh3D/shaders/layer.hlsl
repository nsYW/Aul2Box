#include "layer_blend.hlsli"
#include "layer_sample.hlsli"
// Media pixels are already premultiplied by the host. Keep linear HDR and alpha.
cbuffer Layer : register(b0) {
    row_major float4x4 localToView;
    row_major float4x4 projection;
    float2 imageSize;
    float opacity;
    uint blendMode;
    float4 maskX, maskY, depthEquation;
};
struct Varyings {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float viewZ : TEXCOORD1;
};
Varyings layer_vs(uint id : SV_VertexID) {
    static const uint corners[6]={0,1,2,2,1,3};
    Varyings o;
    // An isolated projected card is shaded once in its exact scissor.
    // The gather shares the fused pass's integer pixel-centre edge test.
    // The actual view depth is stored in the list for per-sample resolve.
    if ((blendMode&0x20000000u)!=0) {
        o.uv=float2((id<<1)&2,id&2);
        o.position=float4(o.uv*float2(2,-2)+float2(-1,1),1,1);
        o.viewZ=-1;
        return o;
    }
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

struct Node {float4 rgba; float depth; uint next;};
StructuredBuffer<uint> cameraHeads : register(t3);
StructuredBuffer<Node> cameraNodes : register(t4);
cbuffer Gather : register(b1) {
    int4 gatherEdges[4] : packoffset(c12);
    float4 gatherU : packoffset(c16);
    float4 gatherV : packoffset(c17);
    float4 gatherZ : packoffset(c18);
    float4 gatherU2 : packoffset(c19);
    float4 gatherV2 : packoffset(c20);
    float4 gatherZ2 : packoffset(c21);
};
float cameraVisibility(Varyings i,out float4 front,out float4 back) {
    front=back=0;
    if (any(i.position.xy<maskY.xy) || any(i.position.xy>=maskY.zw)) return 1;
    uint index=uint(i.position.y)*uint(maskX.x)+uint(i.position.x);
    uint id=cameraHeads[1+index*uint(maskX.y)];
    float visibility=1;
    float z=media_view_z(depthEquation,i.position.xy,i.viewZ);
    if (blendMode&0x08000000u) {
        float3 q=float3(i.position.xy-float2(gatherU.w,gatherV.w),1);
        float3 coeff=dot(gatherU.xyz+gatherV.xyz,q)<0 ? gatherZ2.xyz : gatherZ.xyz;
        precise float invZ=dot(coeff,q);
        if (abs(invZ)>1e-12) {
            precise float pz=1.0/invZ;
            if (isfinite(pz)) z=pz;
        }
    }
    [loop] for (uint k=0; id && k<uint(maskX.w); ++k) {
        Node f=cameraNodes[id-1];
        float distance=(z-f.depth)*maskX.z;
        if (f.rgba.a>=.99) return saturate(.5+distance);
        if (distance>=.5) break;
        if (f.rgba.a<0) {
            float4 border=float4(f.rgba.rgb,-f.rgba.a);
            // An analytic card keeps its partial border over the blended
            // background. Only independently projected triangles have
            // reciprocal depths that can be ordered within one ULP.
            if ((blendMode&0x08000000u)==0 || asuint(-z)>asuint(-f.depth)+1u) {
                front+=visibility*border;
                visibility*=1+f.rgba.a;
            } else back+=(1-back.a)*border;
        }
        id=f.next;
    }
    return 1;
}

// Script2 queues non-normal modes against the camera background. A
// translucent ordinary draw contributes its remaining colour in depth
// order, but does not enter the blend function as an opaque backdrop.
// Use the saved FP16 source directly; dividing out almost opaque borders
// from the final framebuffer can amplify quantisation by two orders.
Texture2D<float4> cameraBase : register(t5);
float4 script_layer(float4 p, float4 dst, float2 pos, float z, uint mode) {
    float4 fallback=host_layer_blend(p,dst,mode);
    if (!(blendMode&0x10000000u) || any(pos<maskY.xy) || any(pos>=maskY.zw))
        return fallback;
    uint index=uint(pos.y)*uint(maskX.x)+uint(pos.x);
    uint id=cameraHeads[1+index*uint(maskX.y)];
    if (!id) return fallback;
    float4 base=cameraBase.Load(int3(pos,0)), front=0;
    z=media_view_z(depthEquation,pos,z);
    if (blendMode&0x08000000u) {
        float3 q=float3(pos-float2(gatherU.w,gatherV.w),1);
        precise float invZ=dot(dot(gatherU.xyz+gatherV.xyz,q)<0 ? gatherZ2.xyz : gatherZ.xyz,q);
        if (abs(invZ)>1e-12) {
            precise float pz=1.0/invZ;
            if (isfinite(pz)) z=pz;
        }
    }
    [loop] for (uint k=0; id && k<uint(maskX.w); ++k) {
        Node f=cameraNodes[id-1];
        if (f.rgba.a>=.99) {
            p*=saturate(.5+(z-f.depth)*maskX.z);
            base=f.rgba+(1-f.rgba.a)*base;
            break;
        }
        if (depthEquation.w!=0 ? z<f.depth : asuint(-z)>asuint(-f.depth)+1u)
            front+=(1-front.a)*float4(f.rgba.rgb,abs(f.rgba.a));
        id=f.next;
    }
    float4 blended=host_layer_blend(p,base,mode);
    return (1-p.a)*dst+p.a*front+(1-front.a)*(blended-(1-p.a)*base);
}

float4 layer_direct(Varyings i) : SV_Target {
    // Apply the same source-footprint thresholds as a camera card.
    // The regular media pipeline binds its transparent border at s0.
    float2 dx=ddx(i.uv), dy=ddy(i.uv);
    float4 p=0;
    [branch] if ((blendMode&0x80000000u)==0) p=layer_pixel(i);
    else p=sample_footprint(source,filtering,i.uv,dx,dy,imageSize,opacity);
    [branch] if ((blendMode&0x100000ffu)==0x10000000u) {
        float4 front,back;
        p*=cameraVisibility(i,front,back)*(1-front.a);
    }
    return p;
}

float4 layer_ps(Varyings i) : SV_Target {
    float4 p=layer_direct(i);
    [branch] if (maskY.w!=0 && (blendMode&0x10000000u)==0) {
        float3 xy=float3(i.position.xy,1);
        float2 uv=float2(dot(xy,maskX.xyz),dot(xy,maskY.xyz));
        if (any(uv<0) || any(uv>=1)) discard;
        float coverage=clipSource.SampleLevel(filtering,uv,0).a;
        p*=isfinite(coverage) ? saturate(coverage)*maskX.w : 0;
    }
    uint mode=blendMode&0xff;
    [branch] if (mode!=0) {
        float4 dst=backdrop.Load(int3(i.position.xy,0));
        [branch] if (blendMode&0x02000000u) return script_layer(p,dst,i.position.xy,i.viewZ,mode);
        [branch] if ((blendMode&0x10000000u)!=0) {
            float4 front,back;
            p*=cameraVisibility(i,front,back);
            float visible=1-front.a;
            if (visible<=1e-6) return dst;
            float4 behind=(dst-front)/visible;
            float4 base=(behind-back)/max(1-back.a,1e-6);
            float4 color=host_layer_blend(p,base,mode);
            return front+visible*(color+(1-p.a)*(back-back.a*base));
        }
        if ((blendMode&0x40000000u)!=0) return host_layer_blend(p,dst,mode);
        return layer_blend(p,dst,mode);
    }
    return p;
}

// Share the per-sample fragment list with the live Mesh3D camera and ParticleFX.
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
    [branch] if (maskX.z==3) {
        p=camera_rectangle(source,i.position.xy,gatherU,gatherV,imageSize);
        z=gatherV.z;
    } else if (maskX.z!=0) {
        float2 center=i.position.xy-float2(gatherU.w,gatherV.w);
        if (maskX.z==2) {
            int2 pixel=int2(center);
            [unroll] for (uint j=0;j<4;++j) {
                int4 edge=gatherEdges[j];
                if ((edge.x*pixel.x+edge.y*pixel.y)*16+edge.z<0) return;
            }
        }
        p=projected_sample(source,filtering,center+float2(gatherU2.w,gatherV2.w),i.position.xy,
            gatherU.xyz,gatherV.xyz,gatherZ.xyz,gatherU2.xyz,gatherV2.xyz,gatherZ2.xyz,
            imageSize,opacity,maskX.z==2,z);
    } else p=media_sample(source,filtering,i.uv,dx,dy,imageSize,opacity);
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
    if (maskX.z>=2 && cameraCutout(p.a,opacity)) node.rgba.a=-p.a;
    z=media_view_z(depthEquation,i.position.xy,z);
    node.depth=-max(1e-5,-z);
    uint base=1+(px.y*extent.x+px.x)*samples;
    [loop] while (coverage && slot<capacity) {
        uint head=base+firstbitlow(coverage);
        InterlockedExchange(heads[head],slot+1,node.next);
        nodes[slot++]=node;
        coverage &= coverage-1;
    }
}

// Script2 polygons have arbitrary topology. Never use a rectangle's fixed
// two-triangle allocation for them, even for a single four-corner batch.
struct ScriptVertex {
    float4 position : SV_Position;
    float4 attr : TEXCOORD0;
    float viewZ : TEXCOORD1;
};
ScriptVertex script_camera_vs(float3 pos : POSITION, float4 attr : TEXCOORD0) {
    ScriptVertex o;
    float4 view=mul(float4(pos,1),localToView);
    o.position=mul(view,projection);
    // Quantize relative to the viewport centre. Adding the viewport
    // origin first can wipe out the last bit on a half-subpixel tie.
    if ((blendMode&0x01000000u) && o.position.w>0 && all(maskY.xy>0) && all(abs(o.position.xy)<o.position.w)) {
        float2 scale=maskY.xy*128;
        o.position.xy=round(o.position.xy*scale/o.position.w)*(o.position.w/scale);
    }
    o.viewZ=view.z;
    if (blendMode&0x04000000u) attr.rgb*=attr.a;
    o.attr=attr;
    return o;
}

// Read one immutable backdrop per Script2 call. All triangles in a batch
// contribute their own source-over term even where their projections overlap.
float4 script_camera_blend(ScriptVertex i) : SV_Target {
    float2 dx=ddx(i.attr.xy), dy=ddy(i.attr.xy);
    float4 p;
    [branch] if (blendMode&0x04000000u) p=i.attr*opacity;
    else p=sample_footprint(source,filtering,i.attr.xy,dx,dy,imageSize,opacity*i.attr.z);
    if (p.a<=0 || !all(isfinite(p))) discard;
    float4 dst=backdrop.Load(int3(i.position.xy,0));
    uint mode=blendMode&255u;
    float4 blended=script_layer(p,dst,i.position.xy,i.viewZ,mode);
    return float4(blended.rgb-(1-p.a)*dst.rgb,p.a);
}

[earlydepthstencil]
void script_camera_collect(ScriptVertex i, uint primitive : SV_PrimitiveID) {
    float2 dx=ddx(i.attr.xy), dy=ddy(i.attr.xy);
    uint2 px=uint2(i.position.xy)-origin;
    uint coverage=(1u<<samples)-1u;
    if (any(px>=extent) || !isfinite(i.viewZ) || i.viewZ>=0 || (flags.x&8u)) return;
    float4 p;
    [branch] if (blendMode&0x04000000u) p=i.attr*opacity;
    else p=sample_footprint(source,filtering,i.attr.xy,dx,dy,imageSize,opacity*i.attr.z);
    if (p.a<=0 || !all(isfinite(p))) return;
    uint mode=blendMode&255u;
    // The direct resolve shares a conservative scissor with the CPU
    // allocation proof, including for normal-blend Script2 polygons.
    if ((mode || (flags.x&1024u)) &&
        (any(i.position.xy<maskX.xy) || any(i.position.xy>=maskX.zw))) return;
    [branch] if (mode) {
        float4 bg=clipSource.Load(int3(i.position.xy,0));
        p.rgb=host_layer_blend(p,bg,mode).rgb-(1-p.a)*bg.rgb;
    }
    Node node;
    node.rgba=p;
    // Ordinary overlapping script draws use interpolated fragment depth.
    // Keep a common support plane for media, meshes and special blends.
    bool orderedScript=(flags.x&768u)==512u && !mode && (flags.x&8u)==0;
    float z=orderedScript ? i.viewZ : media_view_z(depthEquation,i.position.xy,i.viewZ);
    node.depth=-max(1e-5,-z);
    // All samples of a fragment occupy consecutive slots. Tag each pair
    // with a 15-bit primitive ID, also on 2x MSAA. Nonzero tags with
    // positive depth distinguish this batch from mesh and particle nodes.
    bool ordered=(blendMode&0x02000000u)!=0;
    if (ordered) node.depth=-node.depth;
    uint base=1+(px.y*extent.x+px.x)*samples;
    uint slot;
    InterlockedAdd(heads[0],countbits(coverage),slot);
    [loop] while (coverage && slot<capacity) {
        uint head=base+firstbitlow(coverage);
        InterlockedExchange(heads[head],slot+1,node.next);
        if (ordered) node.next|=(1u+((slot&1u) ? primitive>>7 : primitive&127u))<<24;
        nodes[slot++]=node;
        coverage &= coverage-1;
    }
}
