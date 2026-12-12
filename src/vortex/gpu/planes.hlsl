float4 vs(uint id : SV_VertexID) : SV_Position {
    return float4(id==1 ? 3 : -1,id==2 ? 3 : -1,0,1);
}
cbuffer Frame : register(b0,space3) {
    float4 screen, camera, heights;
    uint4 floorTile, ceilingTile;
    float4 light,gain;
};
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
Texture2D atlas : register(t0,space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
SamplerState nearestSampler : register(s0,space2);
struct Pixel { float4 color : SV_Target; float depth : SV_Depth; };
Pixel fs(float4 pos : SV_Position) {
    float offset = pos.y-screen.y;
    float elevation = offset < 0 ? heights.y : heights.x;
    uint4 tile = offset < 0 ? ceilingTile : floorTile;
    if (offset==0 || elevation<=0 || any(tile.zw==0)) discard;
    float distance = elevation*screen.z/abs(offset);
    float side = (pos.x-screen.x)/screen.z;
    float2 ray = mad(float2(camera.w,-camera.z),side,camera.zw);
    float2 uv = frac(mad(ray,distance*screen.w,camera.xy));
    uv.x = uv.x < heights.z || uv.x > 1-heights.z ? 0 : uv.x;
    uv.y = uv.y < heights.z || uv.y > 1-heights.z ? 0 : uv.y;
    uint2 texel = min(uint2(uv*tile.zw),tile.zw-1);
    uint w,h;
    atlas.GetDimensions(w,h);
    Pixel p;
    p.color = atlas.SampleLevel(nearestSampler,(tile.xy+texel+0.5)/float2(w,h),0);
    if (gain.w!=0) {
        float2 delta=light.xy+ray*distance;
        uint intensity=uint(all(delta>=-light.z) && all(delta<light.z) ? gain.y :
                            all(delta>=-light.w) && all(delta<light.w) ? gain.z : gain.x);
        p.color.rgb=float3(uint3(round(p.color.rgb*255))*intensity/255u)/255;
    }
    p.depth = 1/(1+distance);
    return p;
}
