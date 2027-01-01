#ifdef __METAL_VERSION__
#include <metal_stdlib>
using namespace metal;
struct View { float4 eye, forward, right, up; uint4 tags; };
struct Quad {
    float4 a [[attribute(0)]], b [[attribute(1)]], c [[attribute(2)]], d [[attribute(3)]];
    float4 v [[attribute(4)]];
    uint4 tile [[attribute(5)]];
    float depthScale [[attribute(6)]];
    uint face [[attribute(7)]];
};
struct Out { float4 pos [[position]]; float2 uv; uint4 tile [[flat]]; float2 st; uint2 light [[flat]]; };
vertex Out vs(Quad q [[stage_in]], uint i [[vertex_id]], constant View& view [[buffer(0)]]) {
#else
struct Quad {
    float4 a:TEXCOORD0, b:TEXCOORD1, c:TEXCOORD2, d:TEXCOORD3;
    float4 v:TEXCOORD4;
    uint4 tile:TEXCOORD5;
    float depthScale:TEXCOORD6;
    uint face:TEXCOORD7;
};
struct Out { float4 pos:SV_Position; float2 uv:TEXCOORD0; nointerpolation uint4 tile:TEXCOORD1; float2 st:TEXCOORD2; nointerpolation uint2 light:TEXCOORD3; };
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
    output.st=float2(j==1u || j==2u?1.0:0.0,j>=2u?1.0:0.0);
    output.light=uint2(q.face,view.tags.z&3u);
    output.tile.w=q.tile.w==0?0:q.tile.w==view.tags.y?2:q.tile.w==view.tags.x?1:0;
    if(q.tile.y!=0u && q.tile.x>=view.tags.w) output.tile.w|=4u;
    if((view.tags.z&4u)!=0u) output.tile.w|=8u;
    return output;
}
float3 unpackLight(uint w) {
    return float3((w>>24)&255u,(w>>16)&255u,(w>>8)&255u)/255.0;
}
#if defined(__METAL_VERSION__) || defined(__spirv__)
#define PROBE(x) probes[(x)]
#else
#define PROBE(x) probes.Load((x)*4u)
#endif
#ifdef __METAL_VERSION__
fragment float4 fs(Out input [[stage_in]], device const uint* words [[buffer(0)]],device const uint* probes [[buffer(1)]]) {
#else
#ifdef __spirv__
StructuredBuffer<uint> words:register(t0,space2);
StructuredBuffer<uint> probes:register(t1,space2);
#else
ByteAddressBuffer words:register(t0,space2);
ByteAddressBuffer probes:register(t1,space2);
#endif
float4 fs(Out input):SV_Target {
#endif
    uint c=input.tile.x;
    if(input.tile.y!=0) {
        uint2 size=input.tile.yz;
        float2 local=(input.uv-floor(input.uv))*float2(size);
        uint2 xy=min(uint2(local),size-1u);
        if ((input.tile.w&8u)!=0u) {
            xy=uint2(floor(local*4096.0+0.5)/4096.0);
            if(xy.x>=size.x) xy.x=0u;
            if(xy.y>=size.y) xy.y=0u;
        }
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
    float opacity=(input.tile.w&4u)!=0u?float(c&255u)/255.0:1.0;
    if(input.light.y!=0u) {
        uint address=input.light.x*2u;
        uint size=PROBE(address+1u);
        uint2 extent=uint2(size&65535u,size>>16)-1u;
        float2 p=clamp(input.st,0.0,1.0)*float2(extent);
        uint2 ij=uint2(p);
        uint stride=extent.x+1u;
        uint lo=PROBE(address)+ij.y*stride+ij.x;
        uint hi=lo+(ij.y<extent.y?stride:0u);
        uint dx=ij.x<extent.x?1u:0u;
        float2 f=p-float2(ij);
        float3 a=unpackLight(PROBE(lo))*(1.0-f.x)+unpackLight(PROBE(lo+dx))*f.x;
        float3 b=unpackLight(PROBE(hi))*(1.0-f.x)+unpackLight(PROBE(hi+dx))*f.x;
        float3 gain=a*(1.0-f.y)+b*f.y;
        if(input.light.y==1u) gain*=unpackLight(c);
        uint3 rgb=uint3(gain*255.0+0.5);
        c=(rgb.x<<24)|(rgb.y<<16)|(rgb.z<<8)|255u;
    }
    if((input.tile.w&3u)!=0u) {
        uint tint=(input.tile.w&3u)==2u?0x40ff8cffu:0xffc64affu;
        c=((c>>2)&0x3f3f3f3fu)*3u+((tint>>2)&0x3f3f3f3fu);
    }
    return float4(float3((c>>24)&255u,(c>>16)&255u,(c>>8)&255u)/255.0,opacity);
}
