// SDL D3D12 exposes storage as raw SRVs. HLSL loads use byte offsets.
#if defined(__METAL_VERSION__) || defined(__spirv__)
#define READ_BOUNDARIES(i) boundaries[(i)]
#else
#define READ_BOUNDARIES(i) boundaries.Load2(uint(i) * 8u)
#endif
// x*(width-1-x) is cx*cx-dx*dx. Evaluate the distance from the
// nearest half-texel threshold, retaining the low coefficient and product bits.
#ifdef __METAL_VERSION__
#include <metal_stdlib>
using namespace metal;

vertex float4 vs(uint id [[vertex_id]]) {
#else

float4 vs(uint id:SV_VertexID):SV_Position {
#endif
    return float4(id==1?3:-1,id==2?3:-1,0,1);
}
struct Frame {uint4 x,y; uint width,height,count,pad;};
uint upperProduct(uint a,uint b) {
#ifdef __METAL_VERSION__
    return mulhi(a,b);
#else
    uint low,high;
    uint a0=a&65535u,a1=a>>16,b0=b&65535u,b1=b>>16;
    uint mid=a1*b0+((a0*b0)>>16);
    high=a1*b1+(mid>>16)+(((mid&65535u)+a0*b1)>>16);
    return high;
#endif
}
uint4 multiply(uint4 a,uint b) {
    uint4 result=a*b;
    uint carry=0;
    for(int i=1;i<4;++i) {
        uint high=upperProduct(a[i-1],b);
        uint sum=result[i]+high;
        uint next=uint(sum<result[i]);
        result[i]=sum+carry;
        carry=next+uint(result[i]<sum);
    }
    return result;
}
uint4 addWords(uint4 a,uint4 b) {
    uint4 result=a+b;
    uint carry=0;
    for(int i=0;i<4;++i) {
        uint next=uint(result[i]<a[i]);
        uint sum=result[i]+carry;
        carry=next+uint(sum<result[i]);
        result[i]=sum;
    }
    return result;
}
#ifdef __METAL_VERSION__
#define OUT_FLAG thread bool&
#else
#define OUT_FLAG out bool
#endif
int offset(uint4 weight,int distanceTwice,OUT_FLAG nearHalf) {
    uint4 step=multiply(weight,uint(abs(distanceTwice)));
    // Q96 times doubled distance: bit 96 is the half-texel bit.
    int whole=int(step.w>>1);
    bool halfBit=(step.w&1u)!=0;
    nearHalf=(halfBit && step.z<256u) || (!halfBit && step.z>0xfffffeffu);
    bool remainder=any(step.xyz!=0u);
    return distanceTwice>=0 ? whole+int(halfBit) : -whole-int(halfBit && remainder);
}
#ifdef __METAL_VERSION__
fragment float4 fs(float4 pos [[position]],constant Frame& f [[buffer(0)]],texture2d<float> scene [[texture(0)]],device const uint2* boundaries [[buffer(1)]]) {
#else
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
Texture2D scene:register(t0,space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
SamplerState pointSampler:register(s0,space2);
#ifdef __spirv__
StructuredBuffer<uint2> boundaries:register(t1,space2);
#else
ByteAddressBuffer boundaries:register(t1,space2);
#endif
cbuffer Params:register(b0,space3) {Frame f;}
float4 fs(float4 pos:SV_Position):SV_Target {
#endif
    int2 pixel=int2(pos.xy), end=int2(f.width-1,f.height-1);
    uint2 area=uint2(pixel*(end-pixel));
    uint4 weight=addWords(multiply(f.x,area.x),multiply(f.y,area.y));
    int2 distance=end-2*pixel;
    bool bx,by;
    int2 source=clamp(pixel+int2(offset(weight,distance.x,bx),offset(weight,distance.y,by)),int2(0,0),end);
    if (f.count!=0 && (bx || by)) {
        uint key=uint(pixel.y)*f.width+uint(pixel.x),lo=0,hi=f.count;
        while(lo<hi) {
            uint mid=lo+(hi-lo)/2;
            if(READ_BOUNDARIES(mid).x<key) lo=mid+1; else hi=mid;
        }
        if(lo<f.count && READ_BOUNDARIES(lo).x==key) {
            uint address=READ_BOUNDARIES(lo).y;
            source=int2(address%f.width,address/f.width);
        }
    }
#ifdef __METAL_VERSION__
    return scene.read(uint2(source));
#else
    return scene.SampleLevel(pointSampler,(float2(source)+0.5)/float2(f.width,f.height),0);
#endif
}
