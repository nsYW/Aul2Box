#include "oit_lists.hlsli"
StructuredBuffer<uint> heads : register(t0);
StructuredBuffer<Layer> layers : register(t1);
Texture2DMS<float> opaque_ms : register(t2);
Texture2D<float> opaque_single : register(t3);

// A deterministic secondary order handles coincident depths. The allocation
// index only breaks ties when the fragment colors (including alpha) match.
bool earlier(Layer a, uint ai, Layer b, uint bi) {
    if (a.depth!=b.depth) return a.depth<b.depth;
    if (a.rgba.a!=b.rgba.a) return a.rgba.a<b.rgba.a;
    if (a.rgba.r!=b.rgba.r) return a.rgba.r<b.rgba.r;
    if (a.rgba.g!=b.rgba.g) return a.rgba.g<b.rgba.g;
    if (a.rgba.b!=b.rgba.b) return a.rgba.b<b.rgba.b;
    return ai<bi;
}

float4 ps_sorted(float4 pos : SV_Position, uint sample_id : SV_SampleIndex) : SV_Target {
    uint2 pixel=uint2(pos.xy);
    if (any(pixel-origin>=extent)) discard;
    uint first=heads[head_index(pixel,sample_id)];
    float limit=1e6;
    // Previously collected layers may now be behind a later opaque object.
    if (reserved.x!=0 && first!=0)
        limit=samples>1 ? opaque_ms.Load(pixel,sample_id) : opaque_single.Load(int3(pixel,0));
    float4 sum=0;
    Layer prev=(Layer)0;
    uint last=0;
    // Selection in list order needs no fixed per-pixel array or truncation.
    // Composite front-to-back, stopping once no light passes through.
    [loop] while(first && sum.a<1.0) {
        uint best=0;
        Layer chosen=(Layer)0;
        [loop] for(uint i=first;i!=0;) {
            Layer layer=layers[i-1];
            if (layer.depth<=limit && (last==0 || earlier(prev,last,layer,i)) &&
                (best==0 || earlier(layer,i,chosen,best))) {
                best=i;
                chosen=layer;
            }
            i=layer.next;
        }
        if (!best) break;
        sum+=(1.0-sum.a)*chosen.rgba;
        prev=chosen;
        last=best;
    }
    return sum;
}
