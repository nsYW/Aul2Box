#include "pt_field.hlsl"

groupshared uint tailOwner;
groupshared Proposal tailStart;
groupshared uint2 tailDegree;
groupshared float3 tailShift[256];
groupshared float3 tailVelocity[256];
groupshared uint2 tailCounts[256];

// A long query belongs to exactly one group. A fixed reduction tree makes
// the result independent of atomic enqueue order within a length bin.
[numthreads(256,1,1)]
void field_tail(uint3 group:SV_GroupID,uint lane:SV_GroupIndex) {
    uint slot=group.x+1024u*group.y;
    if (lane==0) {
        tailOwner=0;
        tailStart=(Proposal)0;
        tailStart.cursor=DONE;
        tailDegree=uint2(0,0);
        if (slot<buckets[3]) {
            uint i=buckets[degreeBase(count)+slot];
            uint id=keys[i].idx;
            tailOwner=id;
            tailStart=impulses[id];
            tailDegree=readDegree(id);
        }
    }
    GroupMemoryBarrierWithGroupSync();
    Proposal acc=(Proposal)0;
    acc.cursor=tailStart.cursor;
    uint2 degree=passId==2 ? tailDegree : uint2(0,0);
    if (acc.cursor!=DONE) {
        uint unused;
        uint page=acc.cursor>>26;
        scanContacts(tailOwner,true,tailPageSize(page),lane,256u,acc,degree,unused);
        if (acc.cursor!=DONE) acc.cursor|=(page+1u)<<26;
    }
    tailShift[lane]=acc.shift;
    tailVelocity[lane]=acc.dv;
    tailCounts[lane]=degree;
    GroupMemoryBarrierWithGroupSync();
    [unroll] for (uint stepSize=128u;stepSize>0;stepSize>>=1) {
        if (lane<stepSize) {
            if (passId==2) {
                tailShift[lane]+=tailShift[lane+stepSize];
                tailVelocity[lane]+=tailVelocity[lane+stepSize];
            } else {
                tailCounts[lane]+=tailCounts[lane+stepSize];
            }
        }
        GroupMemoryBarrierWithGroupSync();
    }
    if (lane==0 && tailStart.cursor!=DONE) {
        acc.shift=tailStart.shift+tailShift[0];
        acc.dv=tailStart.dv+tailVelocity[0];
        impulses[tailOwner]=acc;
        if (passId!=2) writeDegree(tailOwner,tailDegree+tailCounts[0]);
    }
}
