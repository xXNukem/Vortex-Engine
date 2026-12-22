struct Span { int4 rect : TEXCOORD0; uint4 tile : TEXCOORD1; uint4 alt : TEXCOORD2;
              int4 uv : TEXCOORD3; int4 altUV : TEXCOORD4; uint2 light : TEXCOORD5; };
struct Vertex { float4 pos : SV_Position; nointerpolation uint origin : TEXCOORD0;
    nointerpolation uint4 tile : TEXCOORD1; nointerpolation uint4 alt : TEXCOORD2;
    nointerpolation uint4 uv : TEXCOORD3; nointerpolation uint4 altUV : TEXCOORD4; nointerpolation uint4 light : TEXCOORD5; };
cbuffer Frame : register(b0,space1) { float4 screen; };
Vertex vs(Span s, uint id : SV_VertexID) {
    int x=(id&1) ? s.rect.z : s.rect.y, y=s.rect.x+int(id>>1);
    Vertex v;
    v.pos=float4(x*2.0/screen.x-1,1-y*2.0/screen.y,0,1);
    v.origin=asuint(s.rect.w); v.tile=s.tile; v.alt=s.alt;
    v.uv=asuint(s.uv); v.altUV=asuint(s.altUV);
    v.light=uint4(s.light,uint2(s.rect.yz));
    return v;
}
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
Texture2D atlas : register(t0,space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
SamplerState nearestSampler : register(s0,space2);
float4 sampleTile(uint4 tile,uint4 uv,uint dx) {
    int2 coord=asint(uv.xy+dx*uv.zw)>>16;
    // Keep negative coordinates out of SPIR-V signed remainder. The
    // integer part of signed 16.16 always has a representable magnitude.
    uint2 texel=uint2(abs(coord))%tile.zw;
    if (coord.x<0 && texel.x!=0) texel.x=tile.z-texel.x;
    if (coord.y<0 && texel.y!=0) texel.y=tile.w-texel.y;
    uint2 pixel=tile.xy+texel;
    uint w,h;
    atlas.GetDimensions(w,h);
    return atlas.SampleLevel(nearestSampler,(float2(pixel)+0.5)/float2(w,h),0);
}
#ifdef __spirv__
StructuredBuffer<uint> sky : register(t1,space2);
#define SKY(i) sky[i]
#else
ByteAddressBuffer sky : register(t1,space2);
#define SKY(i) sky.Load((i)*4u)
#endif
float4 fs(Vertex v) : SV_Target {
    uint dx=uint(v.pos.x)-v.origin;
    float4 color=sampleTile(v.tile,v.uv,dx);
    if (v.alt.z && color.a==0) {
        uint4 uv=v.altUV;
        if (SKY(0)) uv.x=SKY(1u+uint(v.pos.x));
        return sampleTile(v.alt,uv,dx);
    }
    if ((v.light.x|v.light.y)!=0) {
        uint count=v.light.w-v.light.z;
        uint t=(uint(v.pos.x)-v.light.z)*256u/max(1u,count-1u);
        uint3 shifts=uint3(16,8,0);
        uint3 a=(v.light.xxx>>shifts)&255u, b=(v.light.yyy>>shifts)&255u;
        uint3 gain=(a*(256u-t)+b*t+128u)>>8;
        if ((v.light.x & 0x03000000u)==0x03000000u && color.b!=color.r)
            return float4(color.ggg,1.0);
        gain.z=min(gain.z,254u);
        return float4((v.light.x & 0x01000000u) != 0 ? color.g : color.r,float3(gain)/255.0);
    }
    return color;
}
