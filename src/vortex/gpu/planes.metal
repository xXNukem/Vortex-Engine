#include <metal_stdlib>
using namespace metal;
vertex float4 vs(uint id [[vertex_id]]) {
    return float4(id==1 ? 3 : -1,id==2 ? 3 : -1,0,1);
}
struct Frame { float4 screen, camera, heights; uint4 floorTile, ceilingTile; };
struct Pixel { float4 color [[color(0)]]; float depth [[depth(any)]]; };
fragment Pixel fs(float4 pos [[position]], constant Frame& f [[buffer(0)]], texture2d<float> atlas [[texture(0)]]) {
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
    return {atlas.read(tile.xy+texel),1/(1+distance)};
}
