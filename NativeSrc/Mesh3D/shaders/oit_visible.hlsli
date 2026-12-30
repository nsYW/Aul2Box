StructuredBuffer<Layer> layers : register(t1);
Texture2DMS<float> opaque_ms : register(t2);
Texture2D<float> opaque_single : register(t3);

// The initial special-blend call writes pairs of tagged 24-bit links.
// A later untagged card still follows the entire call in allocation order.
// Only exact depth ties need the extra reads. IDs are one based.
uint primitiveTag(uint id) {
    uint base=(id-1u)&~1u;
    return ((layers[base+1].next>>24)<<7)+(layers[base].next>>24);
}
bool newer(uint a,uint b) {
    bool result=a>b;
    if (a && b) {
        Layer x=layers[a-1], y=layers[b-1];
        [branch] if (x.depth>0 && y.depth>0 && (x.next>>24)!=0 && (y.next>>24)!=0)
            result=primitiveTag(a)>primitiveTag(b);
    }
    return result;
}

// In a pure media run each draw finishes allocating before the next. Its
// newer IDs must stay in front, exactly like the incremental camera pass.
// Mesh and particle fragments can be allocated concurrently within a draw;
// keep their deterministic color key independent of scheduling.
bool earlier(Layer a, uint ai, Layer b, uint bi) {
    if (a.depth!=b.depth) return a.depth<b.depth;
    // Bit 9 also covers pure Script2 polygon runs with ordered allocation.
    // It does not enable the media-only color or depth resolve.
    if ((reserved.x&768u)!=0) return newer(ai,bi);
    if (a.rgba.a!=b.rgba.a) return a.rgba.a<b.rgba.a;
    if (a.rgba.r!=b.rgba.r) return a.rgba.r<b.rgba.r;
    if (a.rgba.g!=b.rgba.g) return a.rgba.g<b.rgba.g;
    if (a.rgba.b!=b.rgba.b) return a.rgba.b<b.rgba.b;
    return ai<bi;
}

// Scene particles tag the depth sign and store logarithmic fade width in
// the unused top byte of next. The list pool uses 24-bit indices.
Layer readLayer(uint index, float limit, out bool cutout) {
    Layer node=layers[index-1];
    cutout=node.rgba.a<0;
    node.rgba.a=abs(node.rgba.a);
    if (node.depth<0) {
        node.depth=-node.depth;
        uint width=node.next>>24;
        node.next&=0xffffffu;
        if (width!=0) {
            float fade=exp2((float(width)-1)/16-11);
            node.rgba*=smoothstep(-fade,fade,limit-node.depth);
        } else if (node.depth>limit) node.rgba=0;
    } else if (node.next>>24) {
        node.next&=0xffffffu;
        if (node.depth>limit) node.rgba=0;
    } else if (node.depth>limit || index<=reserved.y) {
        node.rgba=0;
    }
    return node;
}
Layer readLayer(uint index,float limit) {
    bool ignored;
    return readLayer(index,limit,ignored);
}

// Native camera output starts depth writes at exactly 1% transparency.
// Keep the sampled alpha for color even when it qualifies as a writer.
bool cameraOccluder(float alpha) { return alpha>=.99; }

// Camera depth softening is relative to the nearest opaque surface.
// Two translucent cards retain strict depth order even at small gaps.
// 'solid.next' stores the opaque node's ID, not its link. Resolve opaque
// ties in draw order, but retain half coverage for a translucent card at
// the same depth. Filtered cutouts behind a solid are fully hidden.
float4 cameraContribution(Layer f,uint id,Layer solid,bool cutout) {
    if (!solid.next) return f.rgba;
    float delta=solid.depth-f.depth;
    if (cutout && (delta<0 || (delta==0 && newer(solid.next,id)))) return 0;
    float visible=delta==0 && cameraOccluder(f.rgba.a) ? float(newer(id,solid.next)) : saturate(.5+delta*mediaDepthScale);
    return f.rgba*visible;
}

float visibilityLimit(uint2 pixel,uint sampleId) {
    if ((reserved.x&3u)==0) return 1e6;
    if (samples>1) return opaque_ms.Load(pixel,sampleId);
    return opaque_single.Load(int3(pixel,0));
}

static const uint DEEP_TAG = 0x80000000u;
static const uint RUN = 64u;
