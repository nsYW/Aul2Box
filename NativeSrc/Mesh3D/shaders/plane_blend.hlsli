// Both direct planes and camera media crossing the OIT budget must round
// the same texels. Fixed-function blending may round (1 - alpha) to half
// before multiplying the backdrop. Use FP32 until the final target store.
float4 plane_target_store(float4 v) {
    // Match the camera's binary16 conversion toward zero. Subnormal
    // values have a fixed step of 2^-24 instead of a leading one.
    v=clamp(v,-65504.0,65504.0);
    float4 normal=asfloat(asuint(v)&0xffffe000u);
    return abs(v)<0.00006103515625 ? trunc(v*16777216.0)/16777216.0 : normal;
}

float4 plane_average(float4 sum,uint samples) {
    return plane_target_store(sum/samples);
}

float4 plane_blend(float4 fg,float4 bg) {
    return plane_target_store(fg+(1-fg.a)*bg);
}
