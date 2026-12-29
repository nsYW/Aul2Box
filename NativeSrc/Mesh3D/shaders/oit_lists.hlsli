// One linked list per MSAA sample. Index zero is the end marker.
// Heads[0] is the number of fragments requested, even on overflow.
struct Layer {
    float4 rgba;
    float depth;
    uint next;
};
cbuffer Tile : register(b5) {
    uint2 origin;
    uint2 extent;
    uint samples;
    uint capacity;
    uint2 reserved;
    float mediaDepthScale;
    uint mediaBlend, signedMedia, mediaOrder;
};
uint head_index(uint2 p, uint sample_id) {
    uint2 q=p-origin;
    return 1+(q.y*extent.x+q.x)*samples+sample_id;
}
