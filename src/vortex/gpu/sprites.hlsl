// SDL compiles this source as MSL on Metal and DXC compiles it as HLSL elsewhere.
#ifdef __METAL_VERSION__
#include <metal_stdlib>
using namespace metal;
vertex float4 vs(uint id [[vertex_id]]) {
    return float4(id==1 ? 3 : -1,id==2 ? 3 : -1,0,1);
}
struct Pixel { float4 color [[color(0)]]; float depth [[depth(any)]]; };
fragment Pixel fs(float4 pos [[position]], texture2d<float> atlas [[texture(0)]],
                  device const uint* words [[buffer(1)]], constant uint4& frame [[buffer(0)]]) {
#else
float4 vs(uint id : SV_VertexID) : SV_Position {
    return float4(id==1 ? 3 : -1,id==2 ? 3 : -1,0,1);
}
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
Texture2D atlas : register(t0,space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
SamplerState pointSampler : register(s0,space2);
StructuredBuffer<uint> words : register(t1,space2);
cbuffer Frame : register(b0,space3) { uint4 frame; }
struct Pixel { float4 color : SV_Target; float depth : SV_Depth; };
Pixel fs(float4 pos : SV_Position) {
#endif
    uint2 p = uint2(pos.xy);
    uint bin = frame.y + 2*((p.y/32)*frame.x + p.x/32);
    uint first = words[bin], count = words[bin+1];
    uint wall = words[p.x], live = wall;
    Pixel result;
    result.color = float4(0,0,0,0);
    for (uint i=0;i<count;++i) {
        uint s = words[first+i];
        uint2 offset = p-uint2(words[s],words[s+1]);
        if (offset.x>=words[s+2] || offset.y>=words[s+3]) continue;
        uint rank = words[s+6], overlayMin = words[s+7], impact = words[s+8];
        if (impact!=0) {
            uint range = impact + 2*offset.x;
            if (live<words[range] || live>=words[range+1]) continue;
        } else if (rank>=wall || (rank>=live && (live<overlayMin || live==wall))) continue;
        uint2 texel = uint2(words[words[s+4]+offset.x],words[words[s+5]+offset.y]);
#ifdef __METAL_VERSION__
        float4 color = atlas.read(texel);
#else
        uint w,h;
        atlas.GetDimensions(w,h);
        float4 color = atlas.SampleLevel(pointSampler,(float2(texel)+0.5)/float2(w,h),0);
#endif
        if (color.a==0) continue;
        result.color = color;
        live = min(live,rank);
    }
#ifdef __METAL_VERSION__
    if (result.color.a==0) discard_fragment();
    result.depth = as_type<float>(words[frame.z+live]);
#else
    if (result.color.a==0) discard;
    result.depth = asfloat(words[frame.z+live]);
#endif
    return result;
}
