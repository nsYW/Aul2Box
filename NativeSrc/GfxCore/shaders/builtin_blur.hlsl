Texture2D<float4> src : register(t0);
Texture2D<float4> accumulated : register(t1);
RWTexture2D<float4> dst : register(u0);
cbuffer Region : register(b0) {
    int lengthIn, lengthOut, lineCount, radius;
    int vertical, fixedSize, run;
    float gain;
    int stage, inset;
    float intensity, threshold;
};

int2 pointAt(int row, int x) {
    return vertical ? int2(row,x) : int2(x,row);
}

float4 readAt(int row, int x) {
    if (fixedSize==1) x=clamp(x,0,lengthIn-1);
    else if (x<0 || x>=lengthIn) return 0;
    float4 v=src.Load(int3(pointAt(row,x),0));
    if (!all(isfinite(v))) return 0;
    [branch] if (stage==1) {
        // The threshold is applied to the actual premultiplied color.
        float light=max(0.0f,dot(v.rgb,float3(.299f,.587f,.114f))-threshold)*intensity;
        v=float4(clamp(v.rgb*light,-65504.0f,65504.0f),saturate(light));
    }
    return v;
}

void writeAt(int row,int x,float4 sum) {
    int2 pos=pointAt(row,x);
    float4 v=sum*gain;
    [branch] if (stage==2) {
        // Earlier levels occupy only the top left of their scratch texture.
        // The halo outside their valid rectangle must be transparent.
        int2 q=pos-inset;
        if (all(q>=0) && all(q<int2(lengthOut,lineCount)-2*inset)) {
            float4 p=accumulated.Load(int3(q,0));
            v.rgb+=p.rgb;
            v.a+=p.a*(1.0f-v.a);
        }
        v=clamp(v,-65504.0f,65504.0f);
    }
    // Typed FP16 UAV stores truncate on some hardware. Repeated accumulation
    // of four light levels would then always round toward black. Quantize
    // normal results to nearest-even before the store, preserving HDR.
    [branch] if (stage==2) {
        uint4 bits=asuint(v);
        uint4 rounded=(bits+0xfffu+((bits>>13u)&1u))&0xffffe000u;
        v=abs(v)>=0.00006103515625f ? asfloat(rounded) : round(v*16777216.f)/16777216.f;
    }
    dst[pos]=v;
}

// Consecutive output samples reuse their common window. Restarting short
// runs bounds accumulated roundoff and keeps many independent rows in flight.
[numthreads(8,8,1)]
void csmain(uint3 tid : SV_DispatchThreadID) {
    int row=int(tid.x), first=int(tid.y)*run;
    if (row>=lineCount || first>=lengthOut) return;
    int left=first-(fixedSize ? radius : 2*radius);
    int right=left+2*radius;
    int begin=max(left,0), end=min(right,lengthIn-1);
    float4 sum=0;
    [loop] for (int x=begin;x<=end;++x) sum+=readAt(row,x);
    if (fixedSize==1) {
        if (left<0) sum+=readAt(row,0)*(-left);
        if (right>=lengthIn) sum+=readAt(row,lengthIn-1)*(right-lengthIn+1);
    }
    writeAt(row,first,sum);
    [loop] for (int p=first+1;p<min(first+run,lengthOut);++p) {
        sum-=readAt(row,left++);
        sum+=readAt(row,++right);
        writeAt(row,p,sum);
    }
}
