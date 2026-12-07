struct Span { uint4 rect : TEXCOORD0; uint4 sampleData : TEXCOORD1; };
struct Vertex { float4 pos : SV_Position; nointerpolation uint4 sampleData : TEXCOORD0;
                nointerpolation uint2 rowDirection : TEXCOORD1; };
cbuffer Frame : register(b0,space1) { float4 viewport; };
Vertex vs(Span s, uint id : SV_VertexID) {
    uint x=s.rect.x+(id&1), y=id<2 ? s.rect.y : s.rect.z;
    Vertex v;
    v.pos=float4(x*2.0/viewport.x-1,1-y*2.0/viewport.y,0,1);
    v.sampleData=s.sampleData;
    v.rowDirection=s.rect.yw;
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
    return atlas.SampleLevel(nearestSampler,(float2(index%w,index/w)+0.5)/float2(w,h),0);
}
