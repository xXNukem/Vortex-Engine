struct Span { uint4 rect : TEXCOORD0; uint4 sampleData : TEXCOORD1; uint2 light : TEXCOORD2; };
struct Vertex { float4 pos : SV_Position; nointerpolation uint4 sampleData : TEXCOORD0;
                nointerpolation uint2 rowDirection : TEXCOORD1; nointerpolation uint4 light : TEXCOORD2; };
cbuffer Frame : register(b0,space1) { float4 viewport; };
Vertex vs(Span s, uint id : SV_VertexID) {
    uint x=s.rect.x+(id&1), y=id<2 ? s.rect.y : s.rect.z;
    Vertex v;
    v.pos=float4(x*2.0/viewport.x-1,1-y*2.0/viewport.y,0,1);
    v.sampleData=s.sampleData;
    v.rowDirection=s.rect.yw;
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
float4 fs(Vertex v) : SV_Target {
    uint4 s=v.sampleData;
    uint delta=(s.y+(uint(v.pos.y)-v.rowDirection.x)*s.z)/s.w;
    uint index=v.rowDirection.y ? s.x-delta : s.x+delta;
    uint w,h;
    atlas.GetDimensions(w,h);
    float4 color=atlas.SampleLevel(nearestSampler,(float2(index%w,index/w)+0.5)/float2(w,h),0);
    if ((v.light.x|v.light.y)!=0) {
        uint count=v.light.w-v.light.z;
        uint t=(uint(v.pos.y)-v.light.z)*256u/max(1u,count-1u);
        uint3 shifts=uint3(16,8,0);
        uint3 a=(v.light.xxx>>shifts)&255u, b=(v.light.yyy>>shifts)&255u;
        uint3 gain=(a*(256u-t)+b*t+128u)>>8;
        gain.z=min(gain.z,254u);
        return float4((v.light.x & 0x01000000u) != 0 ? color.g : color.r,float3(gain)/255.0);
    }
    return color;
}
