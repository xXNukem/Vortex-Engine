cbuffer Batch : register(b0,space1) {
    float4 pixel;
    uint4 spans[120];
};
struct Vertex { float4 pos : SV_Position; nointerpolation uint gain : TEXCOORD0; };
Vertex vs(uint id : SV_VertexID, uint instance : SV_InstanceID) {
    Vertex v;
    if (pixel.x==0) {
        v.pos=float4(id==1 ? 3 : -1,id==2 ? 3 : -1,0,1);
        v.gain=255;
    } else {
        uint4 span=spans[instance];
        float x=(id&1) ? span.y : span.x;
        float y=span.z+(id>>1);
        v.pos=float4(x*pixel.x-1,1-y*pixel.y,0,1);
        v.gain=span.w;
    }
    return v;
}
cbuffer Frame : register(b0,space3) {
    float4 screen, camera, heights;
    uint4 floorTile, ceilingTile;
#ifdef VORTEX_RADIANCE
    float4 grid, extent;
#endif

};
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
Texture2D atlas : register(t0,space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
SamplerState nearestSampler : register(s0,space2);
struct Pixel { float4 color : SV_Target; float depth : SV_Depth; };
Pixel fs(Vertex v) {
    float4 pos=v.pos;
    float offset = pos.y-screen.y;
    float elevation = offset < 0 ? heights.y : heights.x;
    uint4 tile = offset < 0 ? ceilingTile : floorTile;
    if (offset==0 || elevation<=0 || any(tile.zw==0)) discard;
    float distance = elevation*screen.z/abs(offset);
    // Keep the common denominator through the texel decision. Dividing
    // earlier can place an exact edge in the preceding cell. Check the
    // remainder against the nearest edge before wrapping negative indices.
    float2 size = float2(tile.zw);
    float2 side = float2(camera.w,-camera.z);
    float2 ray = mad(side,pos.x-screen.x,camera.zw*screen.z);
    float2 numerator = mad(ray,elevation,camera.xy*abs(offset))*size;
    float denominator = screen.w*abs(offset);
    float2 edge = round(numerator/denominator);
    float2 error = mad(-edge,denominator,numerator);
    float2 index = edge+(step(float2(0,0),error)-1);
    // DXIL fmod can turn whole texels into fractions (e.g. -9 mod 11).
    // Use unsigned remainders for both signs. Only extreme projections
    // outside the uint range need floating-point reduction first.
    float2 magnitude = abs(index);
    if (magnitude.x>=4294967296.) magnitude.x=round(fmod(magnitude.x,size.x));
    if (magnitude.y>=4294967296.) magnitude.y=round(fmod(magnitude.y,size.y));
    uint2 texel = uint2(magnitude) % tile.zw;
    if (index.x<0 && texel.x!=0) texel.x=tile.z-texel.x;
    if (index.y<0 && texel.y!=0) texel.y=tile.w-texel.y;
    float2 seam = heights.z*denominator*size;
    if (texel.x==tile.z-1 && error.x<0 && -error.x<seam.x) texel.x=0;
    if (texel.y==tile.w-1 && error.y<0 && -error.y<seam.y) texel.y=0;
    uint w,h;
    atlas.GetDimensions(w,h);
    Pixel p;
    p.color = atlas.SampleLevel(nearestSampler,(tile.xy+texel+0.5)/float2(w,h),0);
    if (v.gain!=255) p.color.rgb=float3(uint3(round(p.color.rgb*255))*v.gain/255u)/255;
#ifdef VORTEX_RADIANCE
    float2 cell = (grid.xy+ray*(elevation/abs(offset)))*grid.z;
    if (all(cell>=0) && all(cell<extent.xy)) {
        uint2 ij = uint2(cell);
        uint face = 2*(ij.y*uint(extent.x)+ij.x)+(offset<0 ? 1u : 0u);
        float2 at = cell-float2(ij);
        if (offset<0) at.y=1-at.y;
        float peak=offset<0 ? extent.w : extent.z;
        if (peak==0 || round(max(p.color.r,max(p.color.g,p.color.b))*255)<peak)
            p.color.rgb = illuminate(PROBE_DATA p.color.rgb,face,at,grid.w>0);
    }
#endif
    p.depth = 1/(1+distance);
    return p;
}
