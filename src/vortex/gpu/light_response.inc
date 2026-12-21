// Match the CPU SpanLight tables for both indexed and RGBA scenes.
#ifdef __METAL_VERSION__
#include <metal_stdlib>
using namespace metal;
#endif
uint3 lightResponse(uint3 rgb, uint3 gain, bool exposure) {
    if (exposure) {
        uint3 base = min(gain,128u);
        return ((rgb*base+64u)>>7)+(((gain-base)*(255u-rgb)*min(rgb+10u,64u)+4096u)>>13);
    }
    return rgb+((gain*(255u-rgb)*min(rgb+8u,64u)+8192u)>>14);
}
