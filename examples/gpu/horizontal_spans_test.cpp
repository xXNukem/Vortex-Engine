#include "vortex/gpu/render_pass.h"
#include "vortex/gpu/materials.h"
#include "span_test.h"
#include <algorithm>
#include <climits>

namespace {
using namespace vortex::gpu;
using namespace span_test;

// Independent signed fixed-point arithmetic and periodic tile addressing.
int coordinate(Sint32 base, Sint32 step, Sint64 dx, int size) {
    const Uint32 bits=Uint32(base+dx*step);
    const int whole=int(bits>>16)-(bits>=0x80000000u ? 65536 : 0);
    return (whole%size+size)%size;
}
bool compare(SDL_GPUDevice* device, SDL_GPUTexture* target, SDL_GPUTransferBuffer* download) {
    std::vector<Uint32> atlas(16*8);
    for (unsigned i=0; i<atlas.size(); ++i)
        atlas[i]=(i*719333u<<8) | (i%3 ? 157u : 0u);
    Materials materials(device);
    Planes planes(device);
    if (!materials.initializeSamples(16,8,atlas) ||
        !planes.initializeHorizontalSpans(SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM)) return false;
    const PlaneTile a{1,2,5,3}, b{9,1,7,5};
    const HorizontalUV uv{32768,-1,86016,-49152}, other{INT_MAX,65536,65536,32768};
    std::vector<HorizontalSpan> spans{
        {1,-8,74,-12,a,b,uv,other},{1,24,51,48,b,{},other,{}},
        {2,2,57,INT_MIN,a,b,other,uv},{4,-7,68,9,b,{},uv,{}},
        {8,4,42,1,a,b,{0,0,0,0},uv},{15,0,32,0,a,{},uv,{}}};
    for (int frame=0; frame<3; ++frame) {
        if (frame==1) std::swap(spans[0],spans[1]);
        if (frame==2) spans.clear();
        std::vector<Uint32> expected(width*height);
        for (const auto& s:spans) {
            if (s.row<0 || s.row>=height) continue;
            for (int x=std::max(0,s.begin); x<std::min(width,s.end); ++x) {
                auto sample=[&](PlaneTile tile, HorizontalUV coords) {
                    const auto dx=Sint64(x)-s.origin;
                    int u=coordinate(coords.u,coords.du,dx,tile.width);
                    int v=coordinate(coords.v,coords.dv,dx,tile.height);
                    return atlas[(tile.y+v)*16+tile.x+u];
                };
                auto color=sample(s.material,s.uv);
                if (s.alternate.width && !(color&255)) color=sample(s.alternate,s.alternateUV);
                expected[s.row*width+x]=color;
            }
        }
        if (!planes.prepareHorizontalSpans(width,height,spans.data(),spans.size(),materials)) return false;
        auto* cmd=SDL_AcquireGPUCommandBuffer(device);
        if (!cmd) return false;
        if (!planes.upload(cmd)) { SDL_CancelGPUCommandBuffer(cmd); return false; }
        SDL_GPUColorTargetInfo color{};
        color.texture=target;
        color.load_op=SDL_GPU_LOADOP_CLEAR;
        color.store_op=SDL_GPU_STOREOP_STORE;
        if(!vortex::gpu::recordRenderPass(cmd,color,nullptr,[&](SDL_GPURenderPass* pass) {
            planes.drawHorizontalSpans(cmd,pass,materials.binding());
        })) { SDL_CancelGPUCommandBuffer(cmd); return false; }
        if (!span_test::check(device,cmd,target,download,expected,frame)) return false;
    }
    return true;
}
}
int main() { return span_test::run(compare); }
