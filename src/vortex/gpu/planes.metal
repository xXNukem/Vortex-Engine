#include <metal_stdlib>
using namespace metal;
struct Batch { float4 pixel; uint4 spans[120]; };
struct Vertex { float4 pos [[position]]; uint gain [[flat]]; };
vertex Vertex vs(uint id [[vertex_id]], uint instance [[instance_id]], constant Batch& b [[buffer(0)]]) {
    if (b.pixel.x==0) return {float4(id==1 ? 3 : -1,id==2 ? 3 : -1,0,1),255};
    uint4 span=b.spans[instance];
    float x=(id&1) ? span.y : span.x;
    float y=span.z+(id>>1);
    return {float4(x*b.pixel.x-1,1-y*b.pixel.y,0,1),span.w};
}
struct Frame { float4 screen, camera, heights; uint4 floorTile, ceilingTile; };
struct Pixel { float4 color [[color(0)]]; float depth [[depth(any)]]; };
fragment Pixel fs(Vertex v [[stage_in]], constant Frame& f [[buffer(0)]], texture2d<float> atlas [[texture(0)]]) {
    float4 pos=v.pos;
    float offset = pos.y-f.screen.y;
    float elevation = offset < 0 ? f.heights.y : f.heights.x;
    uint4 tile = offset < 0 ? f.ceilingTile : f.floorTile;
    if (offset==0 || elevation<=0 || any(tile.zw==0)) discard_fragment();
    float distance = elevation*f.screen.z/abs(offset);
    float side = (pos.x-f.screen.x)/f.screen.z;
    float2 ray = fma(float2(f.camera.w,-f.camera.z),side,f.camera.zw);
    float2 cycles = fma(ray,distance*f.screen.w,f.camera.xy);
    float2 uv = cycles-floor(cycles);
    uv = select(uv,float2(0),uv < f.heights.z || uv > 1-f.heights.z);
    uint2 texel = min(uint2(uv*float2(tile.zw)),tile.zw-1);
    float4 color=atlas.read(tile.xy+texel);
    if (v.gain!=255) color.rgb=float3(uint3(round(color.rgb*255))*v.gain/255u)/255;
    return {color,1/(1+distance)};
}
