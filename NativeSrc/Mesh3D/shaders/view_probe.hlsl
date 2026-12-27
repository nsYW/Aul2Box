struct Vertex { float4 pos : SV_Position; };

[maxvertexcount(3)]
void gsmain(triangle Vertex vertices[3], inout TriangleStream<Vertex> stream) {
    [unroll] for (int i=0;i<3;++i) stream.Append(vertices[i]);
}
