#include <metal_stdlib>
using namespace metal;
struct Span { uint4 rect [[attribute(0)]]; uint4 sampleData [[attribute(1)]]; uint2 light [[attribute(2)]]; };
struct Vertex { float4 pos [[position]]; uint4 sampleData [[flat]]; uint2 rowDirection [[flat]]; uint4 light [[flat]]; };
vertex Vertex vs(Span s [[stage_in]], uint id [[vertex_id]], constant float4& viewport [[buffer(0)]]) {
    uint x=s.rect.x+(id&1), y=id<2 ? s.rect.y : s.rect.z;
    return {float4(x*2.0/viewport.x-1,1-y*2.0/viewport.y,0,1),s.sampleData,s.rect.yw,uint4(s.light,s.rect.yz)};
}
fragment float4 fs(Vertex v [[stage_in]], texture2d<float> atlas [[texture(0)]]) {
    uint4 s=v.sampleData;
    uint delta=(s.y+(uint(v.pos.y)-v.rowDirection.x)*s.z)/s.w;
    uint index=v.rowDirection.y ? s.x-delta : s.x+delta;
    float4 color=atlas.read(uint2(index%atlas.get_width(),index/atlas.get_width()));
    if ((v.light.x|v.light.y)!=0) {
        uint count=v.light.w-v.light.z;
        uint t=(uint(v.pos.y)-v.light.z)*256u/max(1u,count-1u);
        uint3 shifts=uint3(16,8,0);
        uint3 a=(v.light.xxx>>shifts)&255u, b=(v.light.yyy>>shifts)&255u;
        uint3 gain=(a*(256u-t)+b*t+128u)>>8;
        gain.z=min(gain.z,254u);
        return float4((v.light.x & 0x01000000u) != 0 ? color.g : color.r,float3(gain)/255.0);
    }
    return color;
}
