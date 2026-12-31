#include "oit_lists.hlsli"
#include "plane_blend.hlsli"
#include "layer_blend.hlsli"
StructuredBuffer<uint> heads : register(t0);
#include "oit_visible.hlsli"
StructuredBuffer<uint4> deepLists : register(t4);
StructuredBuffer<uint4> runColors : register(t5);

// Shader model 5 has no native 64-bit atomics. The list is local to one
// sample, so a pair of uints per channel suffices. With fewer than 2^24 fragments at
// FP16 peak the sum still fits. Quantize each input only once, before adding.
struct Sum64 { uint4 lo, hi; };
void accumulate(inout Sum64 acc,float4 v) {
    float4 x=clamp(v,0,65504)*16777216.0;
    float4 upper=floor(x*(1.0/4294967296.0));
    uint4 lower=uint4(round(x-upper*4294967296.0));
    acc.lo+=lower;
    acc.hi+=uint4(upper)+uint4(acc.lo<lower);
}
float4 valueOf(Sum64 a) {
    return float4(a.hi)*256.0 + float4(a.lo)*(1.0/16777216.0);
}

float4 resolveDense(uint first,float limit) {
    // Select the front surface exactly, then use weighted transparency for
    // the tail. Atomic insertion order must not affect a seek or a redraw.
    Layer front=(Layer)0;
    uint best=0;
    [loop] for (uint j=first;j!=0;) {
        Layer f=readLayer(j,limit);
        if (any(f.rgba!=0) && (!best || earlier(f,j,front,best))) {
            best=j;
            front=f;
        }
        j=f.next;
    }
    if (!best || front.rgba.a>=1) return front.rgba;
    Sum64 weighted=(Sum64)0;
    Sum64 light=(Sum64)0;
    [loop] for (uint k=first;k!=0;) {
        Layer f=readLayer(k,limit);
        uint id=k;
        k=f.next;
        if (id==best) continue;
        if (f.rgba.a==0) accumulate(light,float4(f.rgba.rgb,0));
        else {
            float w=(4+front.depth)/(4+f.depth);
            accumulate(weighted,f.rgba*(w*w));
            float opticalDepth=-log2(max(1-f.rgba.a,1e-20));
            accumulate(light,float4(0,0,0,opticalDepth));
        }
    }
    float4 color=valueOf(weighted);
    float4 glow=valueOf(light);
    float alpha=1-exp2(-glow.a);
    float3 tail=color.rgb*(alpha/max(color.a,1e-8))+glow.rgb*(1-.5*alpha);
    return front.rgba+(1-front.rgba.a)*float4(tail,alpha);
}

// Equivalent to cameraContribution when the list holds only two layers.
float4 cameraPair(float4 nearer,float4 farther,float gap,bool farCutout) {
    // A translucent card exactly on the solid plane receives half weight.
    // Two opaque cards still use their stable draw order at zero distance.
    if (mediaDepthScale>0) {
        if (cameraOccluder(nearer.a)) {
            float weight=(farCutout || (gap==0 && cameraOccluder(farther.a))) ?
                0 : saturate(.5-gap*mediaDepthScale);
            return weight*farther+(1-weight*farther.a)*nearer;
        }
        if (cameraOccluder(farther.a)) nearer*=saturate(.5+gap*mediaDepthScale);
    }
    return nearer+(1-nearer.a)*farther;
}

float4 resolve_samples(uint first,float limit) {
    float4 sum=0;
    [branch] if (mediaDepthScale>0) {
        bool cutA,cutB;
        Layer a=readLayer(first,limit,cutA);
        if (!a.next) {
            sum=a.rgba;
            first=0;
        } else {
            Layer b=readLayer(a.next,limit,cutB);
            if (!b.next) {
                bool front=earlier(a,first,b,a.next);
                if (!signedMedia && (reserved.x&256u)!=0 && !cameraOccluder(max(a.rgba.a,b.rgba.a)))
                    sum=plane_blend(front ? a.rgba : b.rgba,plane_target_store(front ? b.rgba : a.rgba));
                else if (front) sum=cameraPair(a.rgba,b.rgba,b.depth-a.depth,cutB);
                else sum=cameraPair(b.rgba,a.rgba,a.depth-b.depth,cutA);
                first=0;
            }
        }
    }
    // Camera colors without depth writers blend back to front. Keep the
    // normal visibility pass for cutouts and for occlusion by a solid.
    bool reverse=first && mediaDepthScale>0 && !signedMedia && (reserved.x&256u);
    [branch] if (reverse) {
        [loop] for (uint i=first;i!=0;) {
            Layer f=readLayer(i,limit);
            if (cameraOccluder(f.rgba.a)) { reverse=false; break; }
            i=f.next;
        }
    }
    Layer prev=(Layer)0;
    Layer solid=(Layer)0;
    uint last=0;
    // Selection in list order needs no fixed per-pixel array or truncation.
    // Composite front-to-back, stopping once no light passes through.
    [loop] while(first && (reverse || sum.a<1.0)) {
        uint best=0;
        bool cutout=false;
        Layer chosen=(Layer)0;
        [loop] for(uint i=first;i!=0;) {
            bool cut;
            Layer layer=readLayer(i,limit,cut);
            if (!last && mediaDepthScale>0 && cameraOccluder(layer.rgba.a) &&
                (!solid.next || earlier(layer,i,solid,solid.next))) {
                solid=layer;
                solid.next=i;
            }
            if (any(layer.rgba!=0) && (last==0 || (reverse ? earlier(layer,i,prev,last) : earlier(prev,last,layer,i))) &&
                (best==0 || (reverse ? earlier(chosen,best,layer,i) : earlier(layer,i,chosen,best)))) {
                best=i;
                chosen=layer;
                cutout=cut;
            }
            i=layer.next;
        }
        if (!best) break;
        if (solid.next && (chosen.depth-solid.depth)*mediaDepthScale>=.5) break;
        if (reverse) sum=plane_blend(chosen.rgba,sum);
        else sum+=(1.0-sum.a)*cameraContribution(chosen,best,solid,cutout);
        // In ordered script draws an opaque fragment writes its sampled
        // alpha and hides earlier draws, including on a common plane.
        if ((reserved.x&768u)==512u && cameraOccluder(chosen.rgba.a)) break;
        prev=chosen;
        last=best;
    }
    return sum+(1-sum.a)*solid.rgba;
}

float4 resolve_sorted(float4 pos, uint sample_id) {
    uint2 pixel=uint2(pos.xy);
    if (any(pixel-origin>=extent)) discard;
    uint first=heads[head_index(pixel,sample_id)];
    if (first==0) return 0;
    [branch] if ((first&DEEP_TAG)!=0) {
        uint4 info=deepLists[first^DEEP_TAG];
        if ((reserved.x&256u)!=0) return asfloat(runColors[info.w]);
        float4 sum=0;
        [loop] for (uint k=0; k<info.y && sum.a<1; k+=RUN) {
            float4 chunk=asfloat(runColors[info.w+k/RUN]);
            sum+=(1-sum.a)*chunk;
        }
        return sum;
    }
    float limit=visibilityLimit(pixel,sample_id);
    // Only used when the driver could not allocate merge scratch.
    [branch] if ((reserved.x&4u)!=0) {
        uint cursor=first;
        [loop] for (uint j=0; j<128 && cursor!=0; ++j)
            cursor=layers[cursor-1].next&0xffffffu;
        if (cursor!=0) return resolveDense(first,limit);
    }
    return resolve_samples(first,limit);
}

float4 ps_sorted(float4 pos : SV_Position, uint sample_id : SV_SampleIndex) : SV_Target {
    float4 sampleColor=resolve_sorted(pos,sample_id);
    // Quantize media once, before any fixed-function blending or MSAA
    // resolve. A mixed scene still needs full precision over opaque depth.
    return (reserved.x&256u)!=0 ? plane_target_store(sampleColor) : sampleColor;
}

#include "mesh3d_common.hlsli"

// The fullscreen resolve owns one output pixel and all of its samples.
// The previous resolve already ordered the tail. Each gather prepends at
// most two triangle fragments per sample, so two insertions suffice. Do
// this here (not while gathering) to avoid concurrent writes to a chain.
RWStructuredBuffer<uint> mediaHeads : register(u1);
RWStructuredBuffer<Layer> mediaNodes : register(u2);
Layer mediaNode(uint id,out bool cutout) {
    Layer f=mediaNodes[id-1];
    cutout=f.rgba.a<0;
    f.rgba.a=abs(f.rgba.a);
    f.depth=-f.depth;
    if (f.depth>1e6) f.rgba=0;
    return f;
}
Layer mediaNode(uint id) {
    bool ignored;
    return mediaNode(id,ignored);
}
// Reflect every link change into the other sample lists. This preserves
// the regular layout when a later primitive covers only part of a pixel.
void linkMedia(uint id, uint nextId, uint stride) {
    [loop] for (uint j=0;j<stride;++j)
        mediaNodes[id-1+j].next=nextId ? nextId+j : 0;
}
cbuffer Rectangle : register(b6) {
    float4 rectBounds : packoffset(c3); // c0..c2 are shared with Tile
    float4 rectPose : packoffset(c4);   // inverse extent, view Z, opacity
    float4 rectDims : packoffset(c5);   // image size, scissor size
    int4 planeEdges[4] : packoffset(c6);
    float4 planeU : packoffset(c10);
    float4 planeV : packoffset(c11);
    float4 planeZ : packoffset(c12);
    float4 planeU2 : packoffset(c13);
    float4 planeV2 : packoffset(c14);
    float4 planeZ2 : packoffset(c15);
    uint firstSibling : packoffset(c16.x);
    uint clipBlend : packoffset(c16.y);
};
// Updated only for a new plane between previously submitted layers.
cbuffer LayerOrder : register(b7) {
    uint4 layerRanges[256];
};
// Only the new card is inserted; the old chain has already been sorted.
// mediaOrder = 0 for a new top layer, 1 for a new bottom layer, otherwise
// the number of reserved ID ranges in the lookup table (one per layer).
bool mediaEarlier(Layer a,uint ai,Layer b,uint bi,uint previous) {
    if (a.depth!=b.depth) return a.depth<b.depth;
    if (!mediaOrder || bi>previous) return ai>bi;
    if (mediaOrder==1) return false;
    uint lo=0,hi=mediaOrder-1;
    [loop] while (lo<hi) {
        uint mid=(lo+hi)>>1;
        if ((layerRanges[mid>>2][mid&3]&0x7fffffffu)<bi) lo=mid+1;
        else hi=mid;
    }
    return (layerRanges[lo>>2][lo&3]&0x80000000u)!=0;
}
uint insertMedia(uint id, Layer item, uint root, uint stride, uint previous) {
    uint before=0;
    uint cursor=root;
    [loop] while (cursor) {
        Layer other=mediaNode(cursor);
        if (mediaEarlier(item,id,other,cursor,previous)) break;
        before=cursor;
        cursor=other.next;
    }
    if (item.next!=cursor) linkMedia(id,cursor,stride);
    if (!before) return id;
    linkMedia(before,id,stride);
    return root;
}
#include "layer_sample.hlsli"
Texture2D<float4> planeBackground : register(t6);
Texture2D<float4> planeImage : register(t7);
SamplerState planeClamp : register(s0);
#include "layer_projected.hlsli"
// Positive screen-space width and height, no rotation or perspective
// gradient. Rasterize the top/left inclusive convention using the actual
// MSAA pattern. Keep continuous UVs separate from snapped coverage.
uint readRectangle(float2 center, out Layer item) {
    item=(Layer)0;
    float4 bounds=round(rectBounds*256.0)*(1.0/256.0);
    // The MSAA sample pattern is strictly inside a pixel. Only the
    // boundary pixels of a rectangle need to enumerate its positions.
    uint coverage=(1u<<samples)-1;
    [branch] if (planeU.w==0 && (any(center-.5<bounds.xy) || any(center+.5>bounds.zw))) {
        coverage=0;
        [loop] for (uint j=0;j<samples;++j) {
            float2 location=center;
            if (samples>1) location+=opaque_ms.GetSamplePosition(j);
            if (all(location>=bounds.xy) && all(location<bounds.zw)) coverage|=1u<<j;
        }
    }
    if (!coverage) return 0;
    float2 uv=(center-rectBounds.xy)*rectPose.xy;
    [branch] if (planeU.w!=0)
        item.rgba=camera_rectangle(planeImage,center,rectBounds,rectPose,rectDims.xy);
    else item.rgba=media_sample(planeImage,planeClamp,uv,float2(rectPose.x,0),float2(0,rectPose.y),rectDims.xy,rectPose.w);
    if (item.rgba.a<=0) return 0;
    item.depth=rectPose.z;
    return coverage;
}

// Homogeneous samples may reference the very same immutable list. If a
// new edge splits them, replicate once into each node's reserved slots.
// The hardware gather can already have prepended up to two fragments to
// each root, so reconnect those before expanding the prior shared tail.
void expandPlane(uint head, uint previous) {
    uint oldRoot=0;
    [loop] for (uint j=0; j<samples; ++j) {
        uint parent=0, id=mediaHeads[head+j];
        [loop] while (id>previous) {
            parent=id;
            id=mediaNodes[id-1].next;
        }
        if (!id) continue;
        oldRoot=id;
        if (parent) mediaNodes[parent-1].next=id+j;
        else mediaHeads[head+j]=id+j;
    }
    [loop] while (oldRoot) {
        Layer source=mediaNodes[oldRoot-1];
        [loop] for (uint k=1; k<samples; ++k) {
            Layer copy=source;
            copy.next=source.next ? source.next+k : 0;
            mediaNodes[oldRoot-1+k]=copy;
        }
        oldRoot=source.next;
    }
}

// A prepend need not traverse the old list when both evaluation
// orders are provably in the SAME half-float bin. With nonnegative
// channels there is no RGB cancellation. Write u for FP32 unit roundoff,
// T=1-A. In front-to-back accumulation, subtraction and multiplication
// round each contribution once each, and the running sum rounds n times.
// Their errors total <= (n+2)u times the final sum to first order: both
// contribution error terms scale with the increment, not the whole prefix.
// The opacity recurrence also contracts old errors by 1-a, so transmission
// contributes at most (n+2)u*A/T relative error to the final RGB. Together
// this gives (n+2)u/T. A prepend on a cached prefix costs <=3u relative,
// so use the larger rate for that evaluation. Add both bounds and round
// up with 25% headroom for higher orders and computed T (n<=256,T>=.1,
// n*u/T < .00016). Tiny denormals are covered by the absolute floor.
// Tests use the exact conversion used in the sample resolve below.
// Never publish a regrouped sum when the interval straddles a bin.
bool stableHalf(float4 candidate) {
    uint n=reserved.x>>9;
    if (n>256 || candidate.a>.90 || !all(isfinite(candidate))) return false;
    float invT=rcp(1-candidate.a);
    float error=(1.25*5.9604644775390625e-8*(n+3))*(invT+max(invT,3.0));
    float4 radius=candidate*error+1.e-30;
    return all(plane_target_store(max(0,candidate-radius))==plane_target_store(candidate+radius));
}

// Subtractive modes can contribute negative RGB. Clamp only after
// recombining them with the stored backdrop. Ordinary passes retain the
// original non-negative constraint, including the alpha range.
float4 plane_color(float4 c) {
    if (!signedMedia) return s3d_sanitize_hdr_color(c);
    c=s3d_sanitize_hdr(c);
    c.a=saturate(c.a);
    return c;
}

// Camera translucency is a sequence of writes to a half-float target.
// The lists are nearest first (also used by subsequent opaque draws).
// Replay in reverse, rounding at *each* write. Keep a bounded window of
// IDs and rescan the remaining prefix for longer lists, without truncating
// or temporarily mutating any link shared by the other MSAA samples.
float4 cameraStack(uint root, out uint tail, out float depth) {
    uint path[64];
    float4 rgba=0;
    uint stop=0;
    tail=0;
    depth=0;
    [loop] while (root!=stop) {
        uint n=0;
        [loop] for (uint cursor=root;cursor!=stop;cursor=mediaNodes[cursor-1].next)
            path[(n++)&63u]=cursor;
        uint count=min(n,64u);
        [loop] for (uint i=0;i<count;++i) {
            stop=path[(n-1-i)&63u];
            Layer f=mediaNode(stop);
            if (!tail) { tail=stop; depth=f.depth; }
            rgba=plane_blend(f.rgba,rgba);
        }
    }
    return rgba;
}

// A standalone Script2 gather broadcasts the same centre sample to
// every MSAA lane. No opaque depth has been drawn yet. Resolve lane zero
// once, retaining every lane and node for later mesh and particle draws.
float4 ps_script_resolve(float4 pos : SV_Position) : SV_Target {
    uint2 pixel=uint2(pos.xy);
    uint first=heads[head_index(pixel,0)];
    if (!first) discard;
    float4 fg=plane_color(plane_target_store(resolve_samples(first,1.e6)));
    return plane_blend(fg,planeBackground.Load(int3(pixel,0)));
}

// Both resolvers store identical original fragments. A third plane or
// partially covered triangle may traverse and expand these roots later.
float4 pairColor(uint2 xy, uint prior, uint head, uint base, uint previous,
                 uint stateIndex, Layer item, Layer stored, bool cutout, uint lanes) {
    bool cutOther;
    Layer other=mediaNode(prior,cutOther);
    // The host may deliver a tilted clip in reverse layer order on a
    // group restart. Its first node used the empty backdrop for the
    // provisional resolve. Use the raw color saved in the next lane to
    // match a forward submission, including for subsequent scene draws.
    [branch] if (clipBlend && !mediaBlend && cameraOccluder(item.rgba.a)) {
        float4 bg=planeBackground.Load(int3(xy,0));
        bg=item.rgba+(1-item.rgba.a)*bg;
        float4 raw=mediaNodes[prior].rgba;
        other.rgba.rgb=host_layer_blend(raw,bg,clipBlend).rgb-(1-raw.a)*bg.rgb;
        mediaNodes[prior-1].rgba.rgb=other.rgba.rgb;
    }
    Layer candidate=item;
    candidate.depth=-item.depth;
    bool prepend=mediaEarlier(candidate,base+1,other,prior,previous);
    float4 nearColor=prepend ? item.rgba : other.rgba;
    float4 farColor=prepend ? other.rgba : item.rgba;
    stored.next=prepend ? prior : 0;
    mediaNodes[base]=stored;
    mediaHeads[stateIndex]=4u | (cameraOccluder(max(nearColor.a,farColor.a)) ? 16u : 0u);
    if (prepend) {
        for (uint j=0;j<lanes;++j) mediaHeads[head+j]=base+1;
    } else mediaNodes[prior-1].next=base+1;
    float gap=abs(item.depth+other.depth);
    bool transparent=mediaDepthScale>0 && !signedMedia && !cameraOccluder(max(nearColor.a,farColor.a));
    float4 pair=transparent ? plane_blend(nearColor,plane_target_store(farColor)) :
        cameraPair(nearColor,farColor,gap,prepend ? cutOther : cutout);
    // A filtered boundary of an opaque piece can just cross the
    // occluder threshold. Retain the camera's half weight at zero
    // distance for the uncovered fraction of the sibling underneath.
    // Both original fragments stay available to subsequent draws.
    if (firstSibling && prior>=firstSibling && gap==0 && cameraOccluder(nearColor.a))
        pair=nearColor+(.5*(1-nearColor.a))*farColor;
    float4 fg=plane_color(plane_target_store(pair));
    return plane_blend(fg,planeBackground.Load(int3(xy,0)));
}

float4 ps_plane_pair(float4 pos : SV_Position) : SV_Target {
    uint2 xy=uint2(pos.xy);
    if (all(xy==origin)) mediaHeads[0]=reserved.y;
    uint pixel=xy.y*extent.x+xy.x;
    uint head=1+pixel*4;
    uint pixels=extent.x*extent.y;
    uint stateIndex=1+pixels*4+((pixels+31)>>5)+pixel;
    uint2 size=uint2(rectDims.zw);
    uint2 q=xy-origin;
    uint previous=reserved.y-size.x*size.y*4;
    uint base=previous+(q.y*size.x+q.x)*4;
    Layer item=(Layer)0;
    uint coverage=0;
    if (all(q<size)) {
        [branch] if ((reserved.x&64u)!=0) coverage=readProjected(pos.xy,item);
        else coverage=readRectangle(pos.xy,item);
    }
    bool second=(reserved.x>>9)==2u;
    // A second plane cannot invalidate the previous color where it has
    // no coverage. Still publish the allocation counter at the origin.
    if (second && !coverage && any(xy!=origin)) discard;
    if (!second && !coverage) {
        [unroll] for (uint i=0;i<4;++i) mediaHeads[head+i]=0;
        mediaHeads[stateIndex]=0;
        if (any(xy!=origin)) discard;
        return plane_blend(0,planeBackground.Load(int3(xy,0)));
    }
    uint prior=second ? mediaHeads[head] : 0;
    float4 bg=planeBackground.Load(int3(xy,0));
    if (second && !coverage) {
        float4 oldColor=0;
        if (prior) oldColor=plane_color(plane_target_store(mediaNode(prior).rgba));
        return plane_blend(oldColor,bg);
    }
    if (mediaBlend && coverage) {
        if (clipBlend) mediaNodes[base+1]=item;
        float4 backdrop=bg;
        if (prior) {
            Layer prev=mediaNode(prior);
            if (cameraOccluder(prev.rgba.a)) backdrop=prev.rgba+(1-prev.rgba.a)*bg;
        }
        item.rgba.rgb=host_layer_blend(item.rgba,backdrop,mediaBlend).rgb-(1-item.rgba.a)*backdrop.rgb;
    }
    bool cutout=cameraCutout(item.rgba.a,rectPose.w);
    Layer stored=item;
    if (cutout) stored.rgba.a=-stored.rgba.a;
    if (prior) return pairColor(xy,prior,head,base,previous,stateIndex,item,stored,cutout,4);
    if (coverage) mediaNodes[base]=stored;
    [unroll] for (uint i=0;i<4;++i) mediaHeads[head+i]=coverage ? base+1 : 0;
    mediaHeads[stateIndex]=coverage ? (12u | (cameraOccluder(item.rgba.a) ? 16u : 0u)) : 0u;
    float4 fg=coverage ? plane_color(plane_target_store(item.rgba)) : 0;
    return plane_blend(fg,bg);
}

float4 ps_planes(float4 pos : SV_Position) : SV_Target {
    uint2 xy=uint2(pos.xy);
    if (all(xy==origin)) mediaHeads[0]=reserved.y;
    uint pixel=xy.y*extent.x+xy.x;
    uint head=1+pixel*samples;
    uint pixels=extent.x*extent.y;
    uint word=1+pixels*samples+(pixel>>5), mask=1u<<(pixel&31);
    uint stateIndex=1+pixels*samples+((pixels+31)>>5)+pixel;
    uint2 size=uint2(rectDims.zw);
    uint area=size.x*size.y;
    bool fused= (reserved.x&32u)!=0;
    Layer item=(Layer)0;
    uint coverage=0;
    uint2 q=xy-origin;
    uint base=reserved.y-(area-q.y*size.x-q.x)*samples;
    uint previous=reserved.y-(fused ? 1u : 2u)*area*samples;
    [branch] if (fused && all(q<size)) {
        [branch] if ((reserved.x&64u)!=0) coverage=readProjected(pos.xy,item);
        else coverage=readRectangle(pos.xy,item);
    }
    // Only opaque depth writers become part of the backdrop. Translucent
    // cards (including previous blends) stay sortable for later draws.
    [branch] if (mediaBlend && coverage) {
        if (clipBlend && coverage==((1u<<samples)-1u)) mediaNodes[base+1]=item;
        float4 bg=planeBackground.Load(int3(xy,0));
        [branch] if ((reserved.x>>9)>1u && (mediaHeads[stateIndex]&16u)) {
            uint root=mediaHeads[head];
            [loop] while (root) {
                Layer prior=mediaNode(root);
                if (cameraOccluder(prior.rgba.a)) {
                    bg=prior.rgba+(1-prior.rgba.a)*bg;
                    break;
                }
                root=prior.next;
            }
        }
        item.rgba.rgb=host_layer_blend(item.rgba,bg,mediaBlend).rgb-(1-item.rgba.a)*bg.rgb;
    }
    bool cutout=cameraCutout(item.rgba.a,rectPose.w);
    Layer stored=item;
    if (cutout) stored.rgba.a=-stored.rgba.a;
    // A single premultiplied fragment can be resolved directly, without
    // loading the old state or walking any lists. The multiplication by
    // the coverage count is exact for 1, 2 or 4 identical FP16 samples.
    [branch] if (fused && (reserved.x>>9)==1u) {
        if (!coverage) {
            [loop] for (uint j=0;j<samples;++j) mediaHeads[head+j]=0;
            mediaHeads[stateIndex]=0;
            if (any(xy!=origin)) discard;
            return plane_blend(0,planeBackground.Load(int3(xy,0)));
        }
        bool allCovered=coverage==((1u<<samples)-1u);
        bool sharedRoot=allCovered && samples>1;
        if (sharedRoot) mediaNodes[base]=stored;
        [loop] for (uint j=0;j<samples;++j) {
            bool live=(coverage&(1u<<j))!=0;
            uint index=base+(sharedRoot ? 0 : j);
            if (live && !sharedRoot) mediaNodes[index]=stored;
            mediaHeads[head+j]=live ? index+1 : 0;
        }
        uint state=sharedRoot ? 12u : (!allCovered ? 1u : 0u);
        mediaHeads[stateIndex]=state | (cameraOccluder(item.rgba.a) ? 16u : 0u);
        float4 sampleColor=plane_target_store(item.rgba);
        float4 fg=plane_color(allCovered ? clamp(sampleColor,-65504.,65504.) :
            plane_average(sampleColor*float(countbits(coverage)),samples));
        return plane_blend(fg,planeBackground.Load(int3(xy,0)));
    }
    uint oldState=mediaHeads[stateIndex];
    // Bits 4 and 8 identify a shared root with exactly one fragment.
    // Count visible fragments at this pixel, not draws in the whole scene:
    // an unrelated or transparent card must not alter a crossing. Keep
    // both nodes, even behind an opaque surface, for later geometry.
    [branch] if (fused && (oldState&12u)==12u &&
                 coverage==((1u<<samples)-1u)) {
        return pairColor(xy,mediaHeads[head],head,base,previous,stateIndex,item,stored,cutout,samples);
    }
    bool split=(oldState&1u)!=0;
    bool aliasing=(oldState&4u)!=0;
    [branch] if (fused) {
        // No sample changed. The previous resolve already covers this
        // pixel. The origin still has to publish the allocation counter.
        if (!coverage && any(xy!=origin)) discard;
        split=split || (coverage!=0 && coverage!=((1u<<samples)-1u));
    } else {
        split=split || ((mediaHeads[word]&mask)!=0);
        // The rasterized quad does not fill its scissor. An unchanged
        // homogeneous root means no new sample, even with an alpha hole.
        if (!split && mediaHeads[head]<=reserved.y-2u*area*samples && any(xy!=origin)) discard;
    }
    if (aliasing && (split || !fused)) {
        expandPlane(head,previous);
        aliasing=false;
    }
    if (coverage!=0) aliasing=!split && samples>1;
    uint stride=split ? 1 : samples;
    uint links=aliasing ? 1 : stride;
    // A single silhouette should not force its four samples to rescan
    // the entire sorted history on every later draw. Borrow one exact
    // FP32 prefix per edge sample if all slots fit beyond the watermark.
    // The first sample keeps its original address; nothing is allocated.
    // A nearer opaque card can change the visibility of an existing
    // translucent prefix. Bit 16 tracks a possible depth writer. A
    // hardware gather conservatively clears the no-opaque proof.
    bool depthTest=mediaDepthScale>0 && (!fused || (oldState&16u)!=0 || cameraOccluder(item.rgba.a));
    bool rounded=mediaDepthScale>0 && !depthTest && !signedMedia;
    bool cache=!depthTest && (reserved.x&16u)!=0 && (!split || reserved.y+samples*pixels<=capacity);
    bool available=cache && (oldState&2u)!=0 && split==((oldState&1u)!=0) && rounded==((oldState&32u)!=0);
    uint state=(split ? 1u : 0u) | (aliasing ? 4u : 0u) | (depthTest ? 16u : 0u) | (rounded ? 32u : 0u);
    float4 sum=0;
    [loop] for (uint k=0; k<samples; k+=stride) {
        bool added=(coverage&(1u<<k))!=0;
        uint oldHead=mediaHeads[head+k];
        if (aliasing && (added ? !oldHead : (oldState&8u)!=0)) state|=8u;
        uint first=added ? base+k+1 : oldHead;
        if (!first) continue;
        uint scratch=capacity-(k+1)*pixels+pixel;
        // If the current primitive missed this sample, both its color
        // and its sorted list are intact. Never read an empty prefix.
        [branch] if (available && first<=previous) {
            sum+=plane_target_store(mediaNodes[scratch].rgba);
            state|=2u;
            continue;
        }
        // The rectangle fragment is already in registers. Do not write
        // a tentative head, reload it and write the final head again.
        Layer front;
        [branch] if (added) {
            front=item;
            front.depth=-front.depth;
            front.next=oldHead;
        } else front=mediaNode(first);
        float4 sampleColor=front.rgba;
        uint last=first, finalHead=first;
        float lastDepth=front.depth;
        bool nonnegative=all(front.rgba>=0);
        bool prepended=false;
        [branch] if (available && front.next && front.next<=previous) {
            Layer prefix=mediaNodes[scratch];
            // Equal depth still requires a layer-order check.
            uint farId=prefix.next&0xffffffu;
            bool positive=nonnegative && (prefix.next&0x80000000u)==0;
            // A negative cached depth tags a certified half-bin result
            // rather than an exact FP32 sum. Never extend it on the back.
            if (!rounded && farId && prefix.depth>0 && prefix.depth<front.depth) {
                linkMedia(farId,first,links);
                nonnegative=positive;
                if (!added) linkMedia(first,0,links);
                finalHead=front.next;
                sampleColor=prefix.rgba;
                if (sampleColor.a<1) sampleColor+=(1-sampleColor.a)*front.rgba;
                front.next=0;
            } else if (farId && positive) {
                bool nearest=(reserved.x&128u)!=0;
                [branch] if (!nearest) nearest=mediaEarlier(front,first,mediaNode(front.next),front.next,previous);
                float4 candidate=front.rgba+(1-front.rgba.a)*prefix.rgba;
                if (nearest && (rounded || stableHalf(candidate))) {
                    sampleColor=rounded ? plane_target_store(candidate) : candidate;
                    last=farId;
                    lastDepth=-abs(prefix.depth);
                    prepended=true;
                }
            }
        }
        if (added) {
            stored.next=front.next;
            mediaNodes[base+k]=stored;
        }
        [branch] if (front.next!=0 && !prepended) {
            uint tail=front.next;
            if (!fused && front.next>previous) {
                Layer other=mediaNode(front.next);
                if (other.next) tail=insertMedia(front.next,other,other.next,links,previous);
            }
            uint root=insertMedia(first,front,tail,links,previous);
            finalHead=root;
            Layer solid=(Layer)0;
            [branch] if (depthTest) {
                [loop] for (uint cursor=root;cursor!=0;) {
                    Layer f=mediaNode(cursor);
                    if (cameraOccluder(f.rgba.a)) {
                        solid=f;
                        solid.next=cursor;
                        break;
                    }
                    cursor=f.next;
                }
            }
            [branch] if (mediaDepthScale>0 && !signedMedia && !solid.next) {
                sampleColor=cameraStack(root,last,lastDepth);
            } else {
                if (!depthTest && root==first) root=tail;
                else sampleColor=0;
                [loop] while (root && sampleColor.a<1) {
                    bool edge;
                    Layer f=mediaNode(root,edge);
                    if (solid.next && (f.depth-solid.depth)*mediaDepthScale>=.5) break;
                    sampleColor+=(1-sampleColor.a)*cameraContribution(f,root,solid,edge);
                    last=root;
                    lastDepth=f.depth;
                    nonnegative=nonnegative && all(f.rgba>=0);
                    root=f.next;
                }
                sampleColor+=(1-sampleColor.a)*solid.rgba;
                if (root) last=0; // Early opacity termination hid the true tail.
            }
        }
        if (finalHead!=oldHead || (aliasing && (oldState&4u)==0)) {
            [loop] for (uint j=0;j<stride;++j) mediaHeads[head+k+j]=finalHead+(aliasing ? 0 : j);
        }
        if (cache) {
            Layer summary;
            summary.rgba=sampleColor;
            summary.next=last | (nonnegative ? 0u : 0x80000000u);
            summary.depth=lastDepth;
            mediaNodes[scratch]=summary;
            state|=2u;
        }
        sum+=plane_target_store(sampleColor);
    }
    if (state!=oldState) mediaHeads[stateIndex]=state;
    // An unsplit pixel is already quantized to the target format.
    float4 fg=plane_color(split ? plane_average(sum,samples) : clamp(sum,-65504.,65504.));
    return plane_blend(fg,planeBackground.Load(int3(xy,0)));
}
