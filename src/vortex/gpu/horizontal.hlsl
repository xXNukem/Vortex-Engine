struct Span { int4 rect : TEXCOORD0; uint4 tile : TEXCOORD1; uint4 alt : TEXCOORD2;
              int4 uv : TEXCOORD3; int4 altUV : TEXCOORD4; };
struct Vertex { float4 pos : SV_Position; nointerpolation uint origin : TEXCOORD0;
    nointerpolation uint4 tile : TEXCOORD1; nointerpolation uint4 alt : TEXCOORD2;
    nointerpolation uint4 uv : TEXCOORD3; nointerpolation uint4 altUV : TEXCOORD4; };
cbuffer Frame : register(b0,space1) { float4 screen; };
Vertex vs(Span s, uint id : SV_VertexID) {
    int x=(id&1) ? s.rect.z : s.rect.y, y=s.rect.x+int(id>>1);
    Vertex v;
    v.pos=float4(x*2.0/screen.x-1,1-y*2.0/screen.y,0,1);
    v.origin=asuint(s.rect.w); v.tile=s.tile; v.alt=s.alt;
    v.uv=asuint(s.uv); v.altUV=asuint(s.altUV);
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
    int2 size=int2(tile.zw);
    uint2 pixel=tile.xy+uint2((coord%size+size)%size);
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
        color=sampleTile(v.alt,uv,dx);
    }
    return color;
}
