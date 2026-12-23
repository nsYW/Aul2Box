struct FullscreenVSOut {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

FullscreenVSOut vsmain(uint vid : SV_VertexID) {
    FullscreenVSOut vout;
    float2 uv = float2((vid << 1u) & 2u, vid & 2u);
    vout.uv  = uv;
    vout.pos = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
    return vout;
}
