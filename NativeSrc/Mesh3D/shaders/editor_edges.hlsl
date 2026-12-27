// The free camera projection belongs to the host. Reconstruct subpixel
// coverage only along silhouettes introduced by this draw_poly call.
cbuffer ObjectParams : register(b0) { float opacity; };
Texture2D<float4> backdrop : register(t0);
Texture2D<float4> composited : register(t1);

bool changed(int2 p) {
    return any(composited.Load(int3(p,0)) != backdrop.Load(int3(p,0)));
}

// A signed run length. A positive endpoint cuts into the current pixel's
// side of the edge. A negative one cuts into the adjacent side.
int run(int2 p, int2 q, int2 direction, bool center, int2 size) {
    [loop] for (int i=1; i<=10; ++i) {
        p+=direction;
        q+=direction;
        if (any(p<0) || any(p>=size)) break;
        bool a=changed(p), b=changed(q);
        if (a==b) return a==center ? -i : i;
        if (a!=center) break;
    }
    return 0;
}

float coverage(int2 p, int2 n, bool center, int2 size) {
    int2 q=p+n;
    if (any(q<0) || any(q>=size) || changed(q)==center) return 0;
    int2 tangent=int2(-n.y,n.x);
    int left=run(p,q,-tangent,center,size);
    int right=run(p,q,tangent,center,size);
    if (!left && !right) return 0; // long axis-aligned edge
    int l=left ? abs(left) : 11, r=right ? abs(right) : 11;
    float span=float(l+r-1);
    // Integrate a one-pixel-rise ramp over the pixel square. At the
    // midpoint only the triangle on this side contributes (slope/8).
    if (l==r) return left*right<0 ? 0.125/span : 0;
    return (l<r ? left : right)>0 ? 0.5*abs(l-r)/span : 0;
}

float4 psmain(float4 pos : SV_Position) : SV_Target {
    int2 p=int2(pos.xy);
    uint w,h;
    composited.GetDimensions(w,h);
    int2 size=int2(w,h);
    bool center=changed(p);
    float4 color=composited.Load(int3(p,0));
    const int2 dir[4]={int2(1,0),int2(-1,0),int2(0,1),int2(0,-1)};
    float best=0;
    int2 other=p;
    [loop] for (int i=0; i<4; ++i) {
        float weight=coverage(p,dir[i],center,size);
        if (weight>best) { best=weight; other=p+dir[i]; }
    }
    if (best==0) discard;
    if (center) return lerp(color,backdrop.Load(int3(p,0)),best);
    // Recover the premultiplied source over the adjacent background and
    // recompose at p. With an opaque background alpha alone is ambiguous.
    float4 bg=backdrop.Load(int3(other,0));
    float4 over=composited.Load(int3(other,0));
    float a=bg.a<0.99 ? saturate((over.a-bg.a)/max(0.01,1-bg.a)) : opacity;
    float4 source=over-bg*(1-a);
    return lerp(color,source+color*(1-a),best);
}
