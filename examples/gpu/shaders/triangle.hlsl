struct Vertex { float4 position : SV_Position; float2 uv : TEXCOORD0; };
Vertex vs(uint id : SV_VertexID) {
    float2 positions[3] = {float2(-0.8,-0.8),float2(0,0.8),float2(0.8,-0.8)};
    Vertex v;
    v.position = float4(positions[id],0,1);
    v.uv = positions[id]*0.5+0.5;
    return v;
}
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
Texture2D tex : register(t0, space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
SamplerState samp : register(s0, space2);
float4 fs(Vertex v) : SV_Target { return tex.Sample(samp,v.uv); }
