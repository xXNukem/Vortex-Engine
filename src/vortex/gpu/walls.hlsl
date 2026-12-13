struct Column { float4 rect : TEXCOORD0; float4 uv : TEXCOORD1; float3 tile : TEXCOORD2; };
struct Vertex { float4 pos : SV_Position; nointerpolation float4 uv : TEXCOORD0; nointerpolation float3 tile : TEXCOORD1; };
cbuffer Frame : register(b0,space1) { float4 viewport; };
Vertex vs(Column c, uint id : SV_VertexID) {
    float x = c.rect.x + (id & 1);
    float y = id < 2 ? c.rect.y : c.rect.z;
    Vertex v;
    v.pos = float4(x*2/viewport.x-1,1-y*2/viewport.y,c.rect.w,1);
    v.uv = c.uv;
    v.tile = c.tile;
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
    float row = clamp(floor((v.pos.y-v.uv.x)*v.uv.y),0,v.tile.y-1);
    uint w,h;
    atlas.GetDimensions(w,h);
    float2 uv = (float2(v.uv.w,v.tile.x+row)+0.5)/float2(w,h);
    float3 rgb = round(atlas.SampleLevel(nearestSampler,uv,0).rgb*255);
    if (v.tile.z>=0)
        return float4(float3(uint3(rgb)*uint(v.tile.z)/(255u*65536u))/255,1);
    return float4(floor(rgb*v.uv.z)/255,1);
}
