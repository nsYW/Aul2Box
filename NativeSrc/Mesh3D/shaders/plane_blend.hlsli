// Both direct planes and camera media crossing the OIT budget must round
// the same texels. Fixed-function blending may round (1 - alpha) to half
// before multiplying the backdrop. Use FP32 until the final target store.
float4 plane_target_store(float4 v) {
    // A render target uses round-to-nearest-even. The SM5 conversion
    // instruction alone can round towards zero on the active driver.
    uint4 bits=asuint(clamp(v,-65504.0,65504.0));
    float4 normal=asfloat((bits+0xfffu+((bits>>13u)&1u))&0xffffe000u);
    return abs(v)<0.00006103515625 ? round(v*16777216.0)/16777216.0 : normal;
}

float4 plane_average(float4 sum,uint samples) {
    return plane_target_store(sum/samples);
}

float4 plane_blend(float4 fg,float4 bg) {
    return plane_target_store(fg+(1-fg.a)*bg);
}
