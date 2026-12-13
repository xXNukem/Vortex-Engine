#include <metal_stdlib>
using namespace metal;
struct Column { float4 rect [[attribute(0)]]; float4 uv [[attribute(1)]]; float3 tile [[attribute(2)]]; };
struct Vertex { float4 pos [[position]]; float4 uv [[flat]]; float3 tile [[flat]]; };
vertex Vertex vs(Column c [[stage_in]], uint id [[vertex_id]], constant float4& viewport [[buffer(0)]]) {
    float x = c.rect.x + (id & 1);
    float y = id < 2 ? c.rect.y : c.rect.z;
    return {float4(x*2/viewport.x-1, 1-y*2/viewport.y, c.rect.w, 1), c.uv, c.tile};
}
fragment float4 fs(Vertex v [[stage_in]], texture2d<float> atlas [[texture(0)]]) {
    float row = clamp(floor((v.pos.y-v.uv.x)*v.uv.y), 0.0f, v.tile.y-1);
    float3 rgb = round(atlas.read(uint2(v.uv.w,v.tile.x+row)).rgb*255);
    if (v.tile.z>=0)
        return float4(float3(uint3(rgb)*uint(v.tile.z)/(255u*65536u))/255,1);
    return float4(floor(rgb*v.uv.z)/255,1);
}
