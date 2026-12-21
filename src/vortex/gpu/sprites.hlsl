// SDL D3D12 exposes storage as raw SRVs. HLSL loads use byte offsets.
#if defined(__METAL_VERSION__) || defined(__spirv__)
#define READ_WORDS(i) words[(i)]
#else
#define READ_WORDS(i) words.Load(uint(i) * 4u)
#endif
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
#ifdef __spirv__
StructuredBuffer<uint> words : register(t1,space2);
#else
ByteAddressBuffer words : register(t1,space2);
#endif
cbuffer Frame : register(b0,space3) { uint4 frame; }
struct Pixel { float4 color : SV_Target; float depth : SV_Depth; };
Pixel fs(float4 pos : SV_Position) {
#endif
    uint2 p = uint2(pos.xy);
    uint bin = frame.y + 2*((p.y/32)*frame.x + p.x/32);
    uint first = READ_WORDS(bin), count = READ_WORDS(bin+1);
    uint rows = frame.w == 0 ? 0 : READ_WORDS(frame.w + p.x);
    uint wall = READ_WORDS(p.x);
    uint live = rows == 0 ? wall : READ_WORDS(rows + p.y);
    Pixel result;
    result.color = float4(0,0,0,0);
    for (uint i=0;i<count;++i) {
        uint s = READ_WORDS(first+i);
        uint2 offset = p-uint2(READ_WORDS(s),READ_WORDS(s+1));
        if (offset.x>=READ_WORDS(s+2) || offset.y>=READ_WORDS(s+3)) continue;
        uint rank = READ_WORDS(s+6), overlayMin = READ_WORDS(s+7), impact = READ_WORDS(s+8);
        if (impact!=0) {
            uint range = impact + 2*offset.x;
            if (live<READ_WORDS(range) || live>=READ_WORDS(range+1)) continue;
        } else if (rank>=wall || (rank>=live && (live<overlayMin || live==wall))) continue;
        uint2 texel = uint2(READ_WORDS(READ_WORDS(s+4)+offset.x),READ_WORDS(READ_WORDS(s+5)+offset.y));
#ifdef __METAL_VERSION__
        float4 color = atlas.read(texel);
#else
        uint w,h;
        atlas.GetDimensions(w,h);
        float4 color = atlas.SampleLevel(pointSampler,(float2(texel)+0.5)/float2(w,h),0);
#endif
        if (color.a==0) continue;
        uint gain=READ_WORDS(s+9);
        bool exposure=(frame.z & 0x80000000u)!=0;
        if ((frame.z & 0x40000000u)!=0) {
            uint mid=READ_WORDS(s+10);
            uint last=READ_WORDS(s+13)-1;
            uint y=2*(texel.y-READ_WORDS(s+12));
            uint a=y<=last ? gain>>8 : mid>>8;
            uint b=y<=last ? mid>>8 : READ_WORDS(s+11);
            uint t=last ? ((y<=last ? y : y-last)*256u)/last : 0u;
            uint3 shift=uint3(16,8,0);
            uint3 lo=(uint3(a,a,a)>>shift)&255u;
            uint3 hi=(uint3(b,b,b)>>shift)&255u;
            uint3 g=(lo*(256u-t)+hi*t+128u)>>8;
            uint peak=mid&255u;
            if(peak!=0 && round(max(color.r,max(color.g,color.b))*255)>=float(peak))
                g=exposure?uint3(128u,128u,128u):uint3(0u,0u,0u);
            gain=(g.r<<24)|(g.g<<16)|(g.b<<8)|(gain&255u);
        }
        if (gain!=255 || exposure) {
            uint3 rgb=uint3(round(color.rgb*255))*(gain&255u)/255u;
            uint3 energy=uint3(gain>>24,(gain>>16)&255u,min((gain>>8)&255u,254u));
            color.rgb=float3(lightResponse(rgb,energy,exposure))/255;
        }
        result.color = color;
        live = min(live,rank);
    }
#ifdef __METAL_VERSION__
    if (result.color.a==0) discard_fragment();
    result.depth = as_type<float>(READ_WORDS((frame.z & 0x3fffffffu)+live));
#else
    if (result.color.a==0) discard;
    result.depth = asfloat(READ_WORDS((frame.z & 0x3fffffffu)+live));
#endif
    return result;
}
