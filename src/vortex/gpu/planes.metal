#include <metal_stdlib>
using namespace metal;
struct Batch { float4 pixel; uint4 spans[120]; };
struct Vertex { float4 pos [[position]]; uint gain [[flat]]; };
vertex Vertex vs(uint id [[vertex_id]], uint instance [[instance_id]], constant Batch& b [[buffer(0)]]) {
    if (b.pixel.x==0) return {float4(id==1 ? 3 : -1,id==2 ? 3 : -1,0,1),255};
    uint4 span=b.spans[instance];
    float x=(id&1) ? span.y : span.x;
    float y=span.z+(id>>1);
    return {float4(x*b.pixel.x-1,1-y*b.pixel.y,0,1),span.w};
}
struct Frame { float4 screen, camera, heights; uint4 floorTile, ceilingTile;
#ifdef VORTEX_RADIANCE
    float4 grid, extent;
#endif
};
struct Pixel { float4 color [[color(0)]]; float depth [[depth(any)]]; };
fragment Pixel fs(Vertex v [[stage_in]], constant Frame& f [[buffer(0)]], texture2d<float> atlas [[texture(0)]]
#ifdef VORTEX_RADIANCE
    PROBE_BIND
#endif
) {
    float4 pos=v.pos;
    float offset = pos.y-f.screen.y;
    float elevation = offset < 0 ? f.heights.y : f.heights.x;
    uint4 tile = offset < 0 ? f.ceilingTile : f.floorTile;
    if (offset==0 || elevation<=0 || any(tile.zw==0)) discard_fragment();
    float distance = elevation*f.screen.z/abs(offset);
    // Keep the common denominator through the texel decision. Dividing
    // earlier can place an exact edge in the preceding cell. Check the
    // remainder against the nearest edge before wrapping negative indices.
    float2 size = float2(tile.zw);
    float2 side = float2(f.camera.w,-f.camera.z);
    float2 ray = fma(side,pos.x-f.screen.x,f.camera.zw*f.screen.z);
    float2 numerator = fma(ray,elevation,f.camera.xy*abs(offset))*size;
    float denominator = f.screen.w*abs(offset);
    float2 edge = round(numerator/denominator);
    float2 error = fma(-edge,denominator,numerator);
    float2 index = edge+(step(float2(0,0),error)-1);
    float2 wrapped = fmod(index,size);
    if (wrapped.x<0) wrapped.x+=size.x;
    if (wrapped.y<0) wrapped.y+=size.y;
    float2 seam = f.heights.z*denominator*size;
    uint2 texel = uint2(wrapped);
    if (wrapped.x==size.x-1 && error.x<0 && -error.x<seam.x) texel.x=0;
    if (wrapped.y==size.y-1 && error.y<0 && -error.y<seam.y) texel.y=0;
    float4 color=atlas.read(tile.xy+texel);
    if (v.gain!=255) color.rgb=float3(uint3(round(color.rgb*255))*v.gain/255u)/255;
#ifdef VORTEX_RADIANCE
    float2 cell = (f.grid.xy+ray*(elevation/abs(offset)))*f.grid.z;
    if (all(cell>=0) && all(cell<f.extent.xy)) {
        uint2 ij = uint2(cell);
        uint face = 2*(ij.y*uint(f.extent.x)+ij.x)+(offset<0 ? 1u : 0u);
        float2 at = cell-float2(ij);
        if (offset<0) at.y=1-at.y;
        float peak=offset<0 ? f.extent.w : f.extent.z;
        if (peak==0 || round(max(color.r,max(color.g,color.b))*255)<peak)
            color.rgb = illuminate(PROBE_DATA color.rgb,face,at,f.grid.w>0);
    }
#endif
    return {color,1/(1+distance)};
}
