#include <metal_stdlib>
using namespace metal;
struct Span { uint4 rect [[attribute(0)]]; uint4 sampleData [[attribute(1)]]; };
struct Vertex { float4 pos [[position]]; uint4 sampleData [[flat]]; uint2 rowDirection [[flat]]; };
vertex Vertex vs(Span s [[stage_in]], uint id [[vertex_id]], constant float4& viewport [[buffer(0)]]) {
    uint x=s.rect.x+(id&1), y=id<2 ? s.rect.y : s.rect.z;
    return {float4(x*2.0/viewport.x-1,1-y*2.0/viewport.y,0,1),s.sampleData,s.rect.yw};
}
fragment float4 fs(Vertex v [[stage_in]], texture2d<float> atlas [[texture(0)]]) {
    uint4 s=v.sampleData;
    uint delta=(s.y+(uint(v.pos.y)-v.rowDirection.x)*s.z)/s.w;
    uint index=v.rowDirection.y ? s.x-delta : s.x+delta;
    return atlas.read(uint2(index%atlas.get_width(),index/atlas.get_width()));
}
