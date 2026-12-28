#include "oit_lists.hlsli"

RWStructuredBuffer<uint> heads : register(u0);
StructuredBuffer<Layer> layers : register(t0);

// A failed gather only prepends nodes. Restore the list roots to the last
// completed draw without copying a full-screen MSAA index buffer each layer.
[numthreads(8,8,1)]
void rewind_lists(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy>=extent)) return;
    if (!any(id.xy)) heads[0]=reserved.y;
    uint root=head_index(id.xy,0);
    [loop] for (uint s=0; s<samples; ++s) {
        uint node=heads[root+s];
        [loop] while (node>reserved.y && node<=capacity)
            node=layers[node-1].next&0xffffffu;
        heads[root+s]=node;
    }
}
