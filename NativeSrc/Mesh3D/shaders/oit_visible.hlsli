StructuredBuffer<Layer> layers : register(t1);
Texture2DMS<float> opaque_ms : register(t2);
Texture2D<float> opaque_single : register(t3);

// In a pure media run each draw finishes allocating before the next. Its
// newer IDs must stay in front, exactly like the incremental camera pass.
// Mesh and particle fragments can be allocated concurrently within a draw;
// keep their deterministic color key independent of scheduling.
bool earlier(Layer a, uint ai, Layer b, uint bi) {
    if (a.depth!=b.depth) return a.depth<b.depth;
    if ((reserved.x&256u)!=0) return ai>bi;
    if (a.rgba.a!=b.rgba.a) return a.rgba.a<b.rgba.a;
    if (a.rgba.r!=b.rgba.r) return a.rgba.r<b.rgba.r;
    if (a.rgba.g!=b.rgba.g) return a.rgba.g<b.rgba.g;
    if (a.rgba.b!=b.rgba.b) return a.rgba.b<b.rgba.b;
    return ai<bi;
}

// Scene particles tag the depth sign and store logarithmic fade width in
// the unused top byte of next. The list pool uses 24-bit indices.
Layer readLayer(uint index, float limit) {
    Layer node=layers[index-1];
    if (node.depth<0) {
        node.depth=-node.depth;
        uint width=node.next>>24;
        node.next&=0xffffffu;
        if (width!=0) {
            float fade=exp2((float(width)-1)/16-11);
            node.rgba*=smoothstep(-fade,fade,limit-node.depth);
        } else if (node.depth>limit) node.rgba=0;
    } else if (node.depth>limit || index<=reserved.y) {
        node.rgba=0;
    }
    return node;
}

float visibilityLimit(uint2 pixel,uint sampleId) {
    if ((reserved.x&3u)==0) return 1e6;
    if (samples>1) return opaque_ms.Load(pixel,sampleId);
    return opaque_single.Load(int3(pixel,0));
}

static const uint DEEP_TAG = 0x80000000u;
static const uint RUN = 64u;
