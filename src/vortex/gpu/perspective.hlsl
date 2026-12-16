#ifdef __METAL_VERSION__
#include <metal_stdlib>
using namespace metal;
struct View { float4 eye, forward, right, up; uint4 tags; };
struct Quad {
    float4 a [[attribute(0)]], b [[attribute(1)]], c [[attribute(2)]], d [[attribute(3)]];
    float4 v [[attribute(4)]];
    uint4 tile [[attribute(5)]];
    float depthScale [[attribute(6)]];
};
struct Out { float4 pos [[position]]; float2 uv; uint4 tile [[flat]]; };
vertex Out vs(Quad q [[stage_in]], uint i [[vertex_id]], constant View& view [[buffer(0)]]) {
#else
struct Quad {
    float4 a:TEXCOORD0, b:TEXCOORD1, c:TEXCOORD2, d:TEXCOORD3;
    float4 v:TEXCOORD4;
    uint4 tile:TEXCOORD5;
    float depthScale:TEXCOORD6;
};
struct Out { float4 pos:SV_Position; float2 uv:TEXCOORD0; nointerpolation uint4 tile:TEXCOORD1; };
struct View { float4 eye, forward, right, up; uint4 tags; };
cbuffer Frame:register(b0,space1) { View view; };
Out vs(Quad q,uint i:SV_VertexID) {
#endif
    uint j=i<3 ? i : i==3 ? 0 : i-2;
    float4 p=j==0?q.a:j==1?q.b:j==2?q.c:q.d;
    float3 delta=p.xyz-view.eye.xyz;
    Out output;
    output.pos=float4(dot(delta,view.right.xyz),dot(delta,view.up.xyz),view.eye.w*q.depthScale,dot(delta,view.forward.xyz));
    output.uv=float2(p.w,q.v[j]);
    output.tile=q.tile;
    output.tile.w=q.tile.w==0?0:q.tile.w==view.tags.y?2:q.tile.w==view.tags.x?1:0;
    return output;
}
#ifdef __METAL_VERSION__
fragment float4 fs(Out input [[stage_in]], device const uint* words [[buffer(0)]]) {
#else
#ifdef __spirv__
StructuredBuffer<uint> words:register(t0,space2);
#else
ByteAddressBuffer words:register(t0,space2);
#endif
float4 fs(Out input):SV_Target {
#endif
    uint c=input.tile.x;
    if(input.tile.y!=0) {
        uint2 size=input.tile.yz;
        uint2 xy=min(uint2((input.uv-floor(input.uv))*float2(size)),size-1u);
        uint index=c+xy.y*size.x+xy.x;
#if defined(__METAL_VERSION__) || defined(__spirv__)
        c=words[index];
#else
        c=words.Load(index*4u);
#endif
    }
    if ((c&255u)==0) {
#ifdef __METAL_VERSION__
        discard_fragment();
#else
        discard;
#endif
    }
    if(input.tile.w!=0) {
        uint tint=input.tile.w==2?0x40ff8cffu:0xffc64affu;
        c=((c>>2)&0x3f3f3f3fu)*3u+((tint>>2)&0x3f3f3f3fu);
    }
    return float4(float3((c>>24)&255u,(c>>16)&255u,(c>>8)&255u)/255.0,1.0);
}
