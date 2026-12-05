#include <metal_stdlib>
using namespace metal;
struct Vertex { float4 position [[position]]; float2 uv; };
vertex Vertex vs(uint id [[vertex_id]]) {
    constexpr float2 positions[] = {float2(-0.8,-0.8),float2(0,0.8),float2(0.8,-0.8)};
    return {float4(positions[id],0,1), positions[id]*0.5+0.5};
}
fragment float4 fs(Vertex v [[stage_in]], texture2d<float> tex [[texture(0)]], sampler s [[sampler(0)]]) {
    return tex.sample(s,v.uv);
}
