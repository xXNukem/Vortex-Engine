// Shared bilinear Field lookup and SpanLight's RGB responses.
#define VORTEX_RADIANCE 1
#ifdef __METAL_VERSION__
#include <metal_stdlib>
using namespace metal;
#define PROBE_ARG device const uint* probes,
#ifdef VORTEX_PAINT
#define PROBE_BIND , device const uint* probes [[buffer(5)]]
#else
#define PROBE_BIND , device const uint* probes [[buffer(1)]]
#endif
#define PROBE_DATA probes,
#define PROBE(i) probes[i]
#else
#define PROBE_ARG
#define PROBE_BIND
#define PROBE_DATA
#ifdef VORTEX_PAINT
#define PROBE_SLOT t4
#else
#define PROBE_SLOT t1
#endif
#ifdef __spirv__
StructuredBuffer<uint> probes : register(PROBE_SLOT,space2);
#define PROBE(i) probes[i]
#else
ByteAddressBuffer probes : register(PROBE_SLOT,space2);
#define PROBE(i) probes.Load(uint(i)*4u)
#endif
#endif
float3 sampleProbe(uint word) {
    return float3(word>>24, (word>>16)&255u, (word>>8)&255u);
}
float3 illuminate(PROBE_ARG float3 base, uint face, float2 uv, bool exposure) {
    uint size = PROBE(2*face+1);
    uint2 extent = uint2(size&65535u,size>>16);
    float2 xy = clamp(uv,0.0f,1.0f)*float2(extent-1u);
    uint2 ij = uint2(xy);
    float2 t = xy-float2(ij);
    uint k = PROBE(2*face)+ij.x+ij.y*extent.x;
    uint dx = ij.x+1 < extent.x ? 1u : 0u;
    uint dy = ij.y+1 < extent.y ? extent.x : 0u;
    float3 a = sampleProbe(PROBE(k))*(1-t.x)+sampleProbe(PROBE(k+dx))*t.x;
    float3 b = sampleProbe(PROBE(k+dy))*(1-t.x)+sampleProbe(PROBE(k+dy+dx))*t.x;
    uint3 gain = uint3(a*(1-t.y)+b*t.y+0.5f);
    gain.b = min(gain.b,254u);
    uint3 c = uint3(round(base*255));
    return float3(lightResponse(c,gain,exposure))/255;
}
