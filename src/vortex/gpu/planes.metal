#include <metal_stdlib>
using namespace metal;
vertex float4 vs(uint id [[vertex_id]]) {
    return float4(id==1 ? 3 : -1,id==2 ? 3 : -1,0,1);
}
struct Frame { float4 screen, camera, heights; uint4 floorTile, ceilingTile; float4 light,gain; };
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
    float4 color=atlas.read(tile.xy+texel);
    if (f.gain.w!=0) {
        float2 delta=f.light.xy+ray*distance;
        uint gain=uint(all(delta>=-f.light.z) && all(delta<f.light.z) ? f.gain.y :
                       all(delta>=-f.light.w) && all(delta<f.light.w) ? f.gain.z : f.gain.x);
        color.rgb=float3(uint3(round(color.rgb*255))*gain/255u)/255;
    }
    return {color,1/(1+distance)};
}
