// SDL D3D12 exposes storage as raw SRVs. HLSL loads use byte offsets.
#if defined(__METAL_VERSION__) || defined(__spirv__)
#define READ_UI(i) ui[(i)]
#define READ_COORDS(i) coords[(i)]
#else
#define READ_UI(i) ui.Load(uint(i) * 4u)
#define READ_COORDS(i) asint(coords.Load4(uint(i) * 16u))
#endif
#ifdef __METAL_VERSION__
#include <metal_stdlib>
using namespace metal;
vertex float4 vs(uint id [[vertex_id]]) {
#else
float4 vs(uint id:SV_VertexID):SV_Position {
#endif
    return float4(id==1?3:-1,id==2?3:-1,0,1);
}
struct Frame {uint4 dims,logical,flags,lookup,inset;};
#ifdef __METAL_VERSION__
fragment float4 fs(float4 pos [[position]],constant Frame& f [[buffer(0)]],device const uint* ui [[buffer(1)]],device const int4* coords [[buffer(2)]],texture2d<float> world [[texture(0)]]) {
#else
cbuffer Params:register(b0,space3) {Frame f;}
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
Texture2D world:register(t0,space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
SamplerState pointSampler:register(s0,space2);
#ifdef __spirv__
StructuredBuffer<uint> ui:register(t1,space2);
#else
ByteAddressBuffer ui:register(t1,space2);
#endif
#ifdef __spirv__
StructuredBuffer<int4> coords:register(t2,space2);
#else
ByteAddressBuffer coords:register(t2,space2);
#endif
float4 fs(float4 pos:SV_Position):SV_Target {
#endif
    int2 p=int2(pos.xy);
    uint packed=0;
    uint w=f.dims.x,h=f.dims.y;
    int x=-1,y=0;
    uint2 worldPos=uint2(p.x,min(p.y,int(h)-1));
    uint base=w+f.dims.w;
    int logicalWidth=int(f.logical.x),viewRows=int(f.logical.y);
    uint edges=f.logical.x*f.logical.z;
    if(f.dims.z!=0) {
        int4 xs=READ_COORDS(p.x);
        int4 physicalRow=READ_COORDS(w+min(p.y,int(f.dims.w)-1));
        y=f.flags.x!=0?p.y:physicalRow.x;
        if(f.flags.x!=0) {
            x=p.x;
            worldPos=uint2(READ_COORDS(base+x).x,READ_COORDS(base+min(y,viewRows-1)).y);
        } else if(y>=viewRows) x=xs.w;
        else {
            int corner=physicalRow.z;
            if(xs.y>=0 && xs.y<corner) x=xs.y;
            else if(xs.z>=logicalWidth-corner) x=xs.z;
            else if(xs.x>=corner && xs.x<logicalWidth-corner) x=xs.x;
        }
        if(y>=viewRows && (x<0 || x>=logicalWidth)) packed=READ_UI(edges+2*(y-viewRows)+uint(x>=logicalWidth));
        else if(x>=0 && x<logicalWidth) packed=READ_UI(y*logicalWidth+x);
    }
#ifdef __METAL_VERSION__
#define SAMPLE(q) world.read(q)
#else
#define SAMPLE(q) world.SampleLevel(pointSampler,(float2(q)+0.5)/float2(w,h),0)
#endif
    float4 color;
    if(f.flags.w!=0) {
        int2 delta=int2(worldPos)-int2(f.inset.xy);
        uint2 uv=uint2(max(delta,int2(0,0)))/f.flags.w;
        color=float4(0,0,0,1);
        if(packed==0 && all(delta>=int2(0,0)) && all(uv<f.inset.zw)) {
#ifdef __METAL_VERSION__
            color=world.read(uv);
#else
            color=world.Load(int3(uv,0));
#endif
        }
    } else color=SAMPLE(worldPos);
    if(f.flags.w==0 && y<viewRows && packed!=0 && x>=0 && x<logicalWidth) {
        uint2 center=uint2(READ_COORDS(base+x).x,READ_COORDS(base+y).y);
        uint3 c=uint3(round(SAMPLE(center).rgb*255));
        uint reference=(c.r<<24)|(c.g<<16)|(c.b<<8)|255u;
        if(f.lookup.y!=0 && packed==f.lookup.z) {
            uint3 dac=(c*f.lookup.w+127u)/255u;
            packed=READ_UI(f.lookup.x+dac.r+dac.g+dac.b);
        }
        if(f.flags.x==0 && packed==reference) packed=0;
    }
    uint3 rgb=packed!=0 ? uint3(packed>>24,(packed>>16)&255u,(packed>>8)&255u):uint3(round(color.rgb*255));
    if(f.flags.y!=0) {
        bool lit=f.flags.y>=2 && color.a<1.0;
        if(f.flags.y>=2) rgb=rgb.rrr;
        uint at=f.flags.z;
        uint transformed=READ_UI(at+rgb.r)|READ_UI(at+256+rgb.g)|READ_UI(at+512+rgb.b);
        rgb=uint3(transformed>>24,(transformed>>16)&255u,(transformed>>8)&255u);
        if(lit) {
            uint3 gain=uint3(round(color.gba*255));
            if(f.flags.y==3) {
                uint3 base=min(gain,128u);
                rgb=((rgb*base+64u)>>7)+(((gain-base)*(255u-rgb)*min(rgb+10u,64u)+4096u)>>13);
            } else rgb+=((gain*(255u-rgb)*min(rgb+8u,64u)+8192u)>>14);
        }
    }
    return float4(float3(rgb)/255.0,1);
}
