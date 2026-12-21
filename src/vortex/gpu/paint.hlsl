// SDL D3D12 exposes storage as raw SRVs. HLSL loads use byte offsets.
#if defined(__METAL_VERSION__) || defined(__spirv__)
#define READ_COLUMNS(i) columns[(i)]
#define READ_INK(i) ink[(i)]
#define READ_PALETTE(i) palette[(i)]
#define READ_MAPS(i) maps[(i)]
#else
#define READ_COLUMNS(i) asfloat(columns.Load4(uint(i) * 16u))
#define READ_INK(i) ink.Load2(uint(i) * 8u)
#define READ_PALETTE(i) palette.Load2(uint(i) * 8u)
#define READ_MAPS(i) maps.Load2(uint(i) * 8u)
#endif
// Vertex inputs: clipped screen rectangle, world origin, U/V axes divided by
// extents, normal, resident sample address, surface class and material ID.
#ifdef __METAL_VERSION__
#include <metal_stdlib>
using namespace metal;
struct Input {float4 box [[attribute(0)]], origin [[attribute(1)]], u [[attribute(2)]], v [[attribute(3)]], normal [[attribute(4)]]; uint4 meta [[attribute(5)]];};
struct V {float4 pos [[position]]; float4 origin [[flat]],u [[flat]],v [[flat]],normal [[flat]]; uint4 meta [[flat]];};
struct Frame {float4 screen,camera,projection,vertical;
#ifdef VORTEX_RADIANCE
    float4 grid,extent;
#endif
};
vertex V vs(Input i [[stage_in]],uint id [[vertex_id]],constant Frame& f [[buffer(0)]]) {
#else
struct Input {float4 box:TEXCOORD0; float4 origin:TEXCOORD1; float4 u:TEXCOORD2; float4 v:TEXCOORD3; float4 normal:TEXCOORD4; uint4 meta:TEXCOORD5;};
struct V {float4 pos:SV_Position; nointerpolation float4 origin:TEXCOORD0; nointerpolation float4 u:TEXCOORD1; nointerpolation float4 v:TEXCOORD2; nointerpolation float4 normal:TEXCOORD3; nointerpolation uint4 meta:TEXCOORD4;};
struct Frame {float4 screen,camera,projection,vertical;
#ifdef VORTEX_RADIANCE
    float4 grid,extent;
#endif
};
cbuffer ViewVS:register(b0,space1) {Frame fv;}
V vs(Input i,uint id:SV_VertexID) { Frame f=fv;
#endif
    float2 xy=float2((id&1)?i.box.z:i.box.x,id<2?i.box.y:i.box.w);
    V o;
    o.pos=float4(xy.x*2/f.screen.x-1,1-xy.y*2/f.screen.y,0,1);
    o.origin=i.origin;o.u=i.u;o.v=i.v;o.normal=i.normal;o.meta=i.meta;
    return o;
}
uint2 wideAdd(uint2 a,uint2 b) {
    uint lo=a.x+b.x;
    return uint2(lo,a.y+b.y+uint(lo<a.x));
}
uint2 wideMul(uint2 a,uint k) {
#ifdef __METAL_VERSION__
    uint hi=mulhi(a.x,k);
#else
    uint a0=a.x&65535u,a1=a.x>>16,k0=k&65535u,k1=k>>16;
    uint mid=a1*k0+((a0*k0)>>16);
    uint hi=a1*k1+(mid>>16)+(((mid&65535u)+a0*k1)>>16);
#endif
    return uint2(a.x*k,hi+a.y*k);
}
bool below(uint2 a,uint2 b) {
    return int(a.y)<int(b.y) || (a.y==b.y && a.x<b.x);
}
#ifdef __METAL_VERSION__
#define REJECT discard_fragment()
fragment float4 fs(V i [[stage_in]],constant Frame& f [[buffer(0)]],
    device const uint2* ink [[buffer(1)]],device const uint2* palette [[buffer(2)]],
    device const float4* columns [[buffer(3)]],device const uint2* maps [[buffer(4)]]
#ifdef VORTEX_RADIANCE
    PROBE_BIND
#endif
) {
#else
#define REJECT discard
#ifdef __spirv__
StructuredBuffer<uint2> ink:register(t0,space2);
#else
ByteAddressBuffer ink:register(t0,space2);
#endif
#ifdef __spirv__
StructuredBuffer<uint2> palette:register(t1,space2);
#else
ByteAddressBuffer palette:register(t1,space2);
#endif
#ifdef __spirv__
StructuredBuffer<float4> columns:register(t2,space2);
#else
ByteAddressBuffer columns:register(t2,space2);
#endif
#ifdef __spirv__
StructuredBuffer<uint2> maps:register(t3,space2);
#else
ByteAddressBuffer maps:register(t3,space2);
#endif
cbuffer ViewFS:register(b0,space3) {Frame ff;}
float4 fs(V i):SV_Target { Frame f=ff;
#endif
    float4 col=READ_COLUMNS(uint(i.pos.x));
    float offset=i.pos.y-f.screen.y*.5;
    bool covered=i.pos.y>=col.y && i.pos.y<col.z;
    float3 delta;
    if(i.meta.y==0) {
        if(!covered) { REJECT; }
        float side=(2*i.pos.x/f.screen.x-1)*f.projection.x;
        float2 ray=f.camera.zw+side*float2(f.camera.w,-f.camera.z);
        float denom=dot(ray,i.normal.xy);
        float z=i.normal.w/denom;
        if(abs(denom)<1e-10 || z<=1 || abs(col.x-z)>max(.75f,z*.012f)) { REJECT; }
        delta=float3(ray*z-i.origin.xy,f.vertical.x-i.origin.z-offset*z/f.projection.y);
    } else {
        bool ceiling=i.meta.y==2;
        if(covered || offset==0 || (offset<0)!=ceiling) { REJECT; }
        float elevation=ceiling?f.vertical.y-f.vertical.x:f.vertical.x;
        float z=elevation*f.projection.z/abs(offset);
        if(elevation<=0 || z>=col.x) { REJECT; }
        float side=(i.pos.x-f.screen.x*.5)/f.projection.z;
        float2 ray=f.vertical.zw+side*float2(f.vertical.w,-f.vertical.z);
        delta=float3(ray*z-i.origin.xy,0);
    }
    float2 uv=.5+float2(dot(delta,i.u.xyz),dot(delta,i.v.xyz));
    uint n=i.meta.z;
    float2 cell=uv*n;
    if(any(cell<-.1f) || any(cell>float(n)+.1f)) { REJECT; }
    int2 cellId=int2(floor(cell));
    float2 nearest=floor(cell+.5f);
    if(any(abs(cell-nearest)<.05f)) {
        uint index=uint(i.origin.w)*9;
        uint2 pixel=uint2(i.pos.xy);
        uint2 z=wideAdd(wideAdd(wideMul(READ_MAPS(index+6),pixel.x),wideMul(READ_MAPS(index+7),pixel.y)),READ_MAPS(index+8));
        for(uint axis=0;axis<2;++axis) {
            if(abs(cell[axis]-nearest[axis])>=.05f) continue;
            uint2 a=wideAdd(wideAdd(wideMul(READ_MAPS(index+axis*3),pixel.x),wideMul(READ_MAPS(index+axis*3+1),pixel.y)),READ_MAPS(index+axis*3+2));
            int k=int(nearest[axis]);
            cellId[axis]=k-int(below(a,wideMul(z,uint(k))));
        }
    }
    if(any(cellId<0) || any(cellId>=int(n))) { REJECT; }
    uint2 xy=uint2(cellId);
    uint2 t=READ_INK(i.meta.x+xy.y*n+xy.x);
    uint coverage=t.y&255;
    uint material=n==32?t.x:i.meta.w;
    if(coverage==0 || material>=uint(f.screen.z)) { REJECT; }
    uint2 m=READ_PALETTE(material);
    uint a=(coverage*(m.x>>24)+127)/255;
    if(a==0) { REJECT; }
    uint mixValue=n==32?48+min(t.y>>8,7u)*23:t.y>>8;
    uint3 shift=uint3(0,8,16);
    uint3 rgb=(((uint3(m.x,m.x,m.x)>>shift)&255)*mixValue+((uint3(m.y,m.y,m.y)>>shift)&255)*(255-mixValue)+127)/255;
#ifdef VORTEX_RADIANCE
    float3 base=float3(rgb)/255;
    if(i.meta.y==0) {
        float4 wall=READ_COLUMNS(uint(f.screen.x)+uint(i.pos.x));
        float2 at=float2(wall.y,1-(i.pos.y-wall.z)*wall.w);
        base=illuminate(PROBE_DATA base,uint(wall.x),at,f.grid.w>0);
    } else {
        float2 cell=(f.grid.xy+delta.xy+i.origin.xy)*f.grid.z;
        if(all(cell>=0) && all(cell<f.extent.xy)) {
            uint2 ij=uint2(cell);
            uint face=2*(ij.y*uint(f.extent.x)+ij.x)+(i.meta.y==2?1u:0u);
            float2 at=cell-float2(ij);
            if(i.meta.y==2) at.y=1-at.y;
            base=illuminate(PROBE_DATA base,face,at,f.grid.w>0);
        }
    }
    rgb=uint3(round(base*255));
#endif
    if(n==32) rgb=(rgb*a+127)/255;
    return float4(float3(rgb)/255,float(a)/255);
}
