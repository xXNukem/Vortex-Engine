#include <metal_stdlib>
using namespace metal;
struct Span { int4 rect [[attribute(0)]]; uint4 tile [[attribute(1)]], alt [[attribute(2)]];
              int4 uv [[attribute(3)]], altUV [[attribute(4)]]; uint2 light [[attribute(5)]]; };
struct Vertex { float4 pos [[position]]; uint origin [[flat]]; uint4 tile [[flat]], alt [[flat]];
                uint4 uv [[flat]], altUV [[flat]]; uint4 light [[flat]]; };
vertex Vertex vs(Span s [[stage_in]], uint id [[vertex_id]], constant float4& screen [[buffer(0)]]) {
    int x=(id&1) ? s.rect.z : s.rect.y, y=s.rect.x+int(id>>1);
    return {float4(x*2.0/screen.x-1,1-y*2.0/screen.y,0,1),uint(s.rect.w),
            s.tile,s.alt,as_type<uint4>(s.uv),as_type<uint4>(s.altUV),uint4(s.light,uint2(s.rect.yz))};
}
uint2 texel(uint4 tile,uint4 uv,uint dx) {
    int2 coord=as_type<int2>(uv.xy+dx*uv.zw)>>16;
    int2 size=int2(tile.zw);
    return tile.xy+uint2((coord%size+size)%size);
}
fragment float4 fs(Vertex v [[stage_in]], texture2d<float> atlas [[texture(0)]],
                   device const uint* sky [[buffer(0)]]) {
    uint dx=uint(v.pos.x)-v.origin;
    float4 color=atlas.read(texel(v.tile,v.uv,dx));
    if (v.alt.z && color.a==0) {
        uint4 uv=v.altUV;
        if (sky[0]) uv.x=sky[1+uint(v.pos.x)];
        return atlas.read(texel(v.alt,uv,dx));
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
