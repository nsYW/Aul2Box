#include "oit_lists.hlsli"
#include "oit_visible.hlsli"
#include "plane_blend.hlsli"

// One independently sorted list per MSAA sample. Only deep lists allocate
// indices and jobs. The original node pool remains intact for later draws.
RWStructuredBuffer<uint> heads : register(u0);
RWStructuredBuffer<uint4> lists : register(u1);
RWStructuredBuffer<uint4> jobs : register(u2);
RWStructuredBuffer<uint> order : register(u3);

cbuffer Merge : register(b6) {
    uint span, srcBase, dstBase, unused;
};

[numthreads(8,8,1)]
void measure(uint3 p : SV_DispatchThreadID) {
    if (any(p.xy>=extent) || heads[0]>capacity) return;
    uint root=head_index(p.xy+origin,p.z);
    uint n=0;
    [loop] for (uint i=heads[root]; i!=0; i=layers[i-1].next&0xffffffu) ++n;
    if (n<=32) return; // list storage is capped at floor(capacity/33).
    uint slot, base, block;
    InterlockedAdd(lists[0].x,1,slot);
    InterlockedAdd(lists[0].y,n,base);
    InterlockedAdd(lists[0].z,(n+RUN-1)/RUN,block);
    InterlockedMax(lists[0].w,n);
    lists[slot+1]=uint4(root,n,base,block);
}

[numthreads(64,1,1)]
void flatten(uint id : SV_DispatchThreadID) {
    if (id>=lists[0].x) return;
    uint4 info=lists[id+1];
    uint root=info.x-1;
    uint pixel=root/samples;
    float z=visibilityLimit(origin+uint2(pixel%extent.x,pixel/extent.x),root%samples);
    uint first=heads[info.x], i=first;
    [loop] for (uint k=0;k<info.y;++k) {
        order[info.z+k]=i;
        if (k%RUN==0) jobs[info.w+k/RUN]=uint4(info.z,info.y,k,asuint(z));
        i=layers[i-1].next&0xffffffu;
    }
    // Keep this tag only until the fullscreen resolve has finished.
    lists[id+1].z=first;
    heads[info.x]=DEEP_TAG|(id+1);
}

[numthreads(64,1,1)]
void restore(uint id : SV_DispatchThreadID) {
    if (id>=lists[0].x) return;
    uint4 info=lists[id+1];
    heads[info.x]=info.z;
}

uint jobIndex(uint3 gid) {
    return gid.x+gid.y*32768u;
}
groupshared Layer keys[64];

bool beforeKey(Layer a,Layer b) {
    if (a.next==0 || b.next==0) return a.next!=0;
    return earlier(a,a.next,b,b.next);
}

[numthreads(64,1,1)]
void seed_runs(uint3 gid:SV_GroupID, uint lane:SV_GroupIndex) {
    uint job=jobIndex(gid);
    uint4 block=0;
    if (job<lists[0].z) block=jobs[job];
    uint local=block.z+lane;
    Layer key=(Layer)0;
    if (local<block.y) {
        uint id=order[block.x+local];
        key=readLayer(id,asfloat(block.w));
        key.next=id;
    }
    keys[lane]=key;
    GroupMemoryBarrierWithGroupSync();
    // Bitonic sorting network with an explicit sentinel in the final short run.
    [loop] for (uint len=2;len<=RUN;len*=2) {
        [loop] for (uint gap=len/2;gap!=0;gap/=2) {
            uint j=lane^gap;
            if (lane<j) {
                Layer a=keys[lane], b=keys[j];
                if ((lane&len)!=0 ? beforeKey(a,b) : beforeKey(b,a)) {
                    keys[lane]=b;
                    keys[j]=a;
                }
            }
            GroupMemoryBarrierWithGroupSync();
        }
    }
    if (local<block.y) order[block.x+local]=keys[lane].next;
}

bool rankedBefore(uint a,uint b,float z) {
    return earlier(readLayer(a,z),a,readLayer(b,z),b);
}

// Each lane finds one unique output by partitioning two runs on the
// corresponding merge diagonal. A million coincident samples still use all lanes.
[numthreads(64,1,1)]
void merge_runs(uint3 gid:SV_GroupID, uint lane:SV_GroupIndex) {
    uint job=jobIndex(gid);
    if (job>=lists[0].z) return;
    uint4 block=jobs[job];
    uint local=block.z+lane;
    if (local>=block.y) return;
    uint start=local/(2*span)*(2*span);
    uint base=srcBase+block.x+start;
    uint rank=local-start;
    uint left=min(span,block.y-start);
    uint right=min(span,block.y-start-left);
    uint id=0;
    if (!right) {
        id=order[base+rank];
    } else {
        uint lo=rank>right ? rank-right : 0;
        uint hi=min(rank,left);
        [loop] while (lo<hi) {
            uint i=(lo+hi)>>1;
            uint j=rank-i;
            uint a=order[base+i], b=order[base+left+j-1];
            if (rankedBefore(a,b,asfloat(block.w))) lo=i+1;
            else hi=i;
        }
        uint r=rank-lo;
        if (lo>=left) id=order[base+left+r];
        else if (r>=right) id=order[base+lo];
        else {
            uint a=order[base+lo], b=order[base+left+r];
            id=rankedBefore(a,b,asfloat(block.w)) ? a : b;
        }
    }
    order[dstBase+block.x+local]=id;
}

groupshared float4 rgba[64];

// Meshes and particles keep their parallel reduction tree and support
// additive (alpha zero) light. Pure media must also reproduce the bounded
// camera pass: FP32 "over" is not bit-associative near FP16 midpoints.
[numthreads(64,1,1)]
void compose_runs(uint3 gid:SV_GroupID, uint lane:SV_GroupIndex) {
    [branch] if ((reserved.x&256u)!=0) {
        // One thread per independent sample list. The order array has
        // already been sorted in parallel, including coplanar media IDs.
        // Each list owns its first job, which carries the visibility limit
        // on input and a single composite on output.
        uint id=gid.x*64+lane;
        if (id<lists[0].x) {
            uint4 info=lists[id+1];
            // flatten() restored the original linked head in info.z.
            // The sorted array's offset lives in the first job instead.
            uint4 firstJob=jobs[info.w];
            float z=asfloat(firstJob.w);
            float4 sum=0;
            Layer solid=(Layer)0;
            [branch] if (mediaDepthScale>0) {
                [loop] for (uint i=0;i<info.y;++i) {
                    uint node=order[srcBase+firstJob.x+i];
                    Layer f=readLayer(node,z);
                    if (cameraOccluder(f.rgba.a)) {
                        solid=f;
                        solid.next=node;
                        break;
                    }
                }
            }
            // The camera stores the target after each translucent plane.
            // Read the existing sorted job backwards, including across runs.
            [branch] if (mediaDepthScale>0 && !signedMedia && !solid.next) {
                [loop] for (uint k=info.y;k>0;--k) {
                    uint node=order[srcBase+firstJob.x+k-1];
                    sum=plane_blend(readLayer(node,z).rgba,sum);
                }
            } else {
                [loop] for (uint k=0;k<info.y && sum.a<1;++k) {
                    uint node=order[srcBase+firstJob.x+k];
                    bool cutout;
                    Layer f=readLayer(node,z,cutout);
                    if (solid.next && (f.depth-solid.depth)*mediaDepthScale>=.5) break;
                    sum+=(1-sum.a)*cameraContribution(f,node,solid,cutout);
                }
            }
            jobs[info.w]=asuint(sum+(1-sum.a)*solid.rgba);
        }
        return;
    }
    uint job=jobIndex(gid);
    uint4 block=0;
    if (job<lists[0].z) block=jobs[job];
    uint local=block.z+lane;
    float4 c=0;
    if (local<block.y) {
        uint id=order[srcBase+block.x+local];
        c=readLayer(id,asfloat(block.w)).rgba;
    }
    rgba[lane]=c;
    AllMemoryBarrierWithGroupSync();
    [unroll] for (uint step=1; step<RUN; step*=2) {
        if ((lane&(step*2-1))==0) {
            float4 a=rgba[lane];
            rgba[lane]=a+(1-a.a)*rgba[lane+step];
        }
        GroupMemoryBarrierWithGroupSync();
    }
    if (!lane && block.y!=0) jobs[job]=asuint(rgba[0]);
}
