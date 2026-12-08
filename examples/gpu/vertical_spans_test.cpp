#include "vortex/gpu/render_pass.h"
#include "vortex/gpu/materials.h"
#include "vortex/render/first_person/render_workers.h"
#include <SDL3/SDL.h>
#include <array>
#include "span_test.h"

namespace {
using namespace vortex;
using namespace span_test;

bool compare(SDL_GPUDevice* device, SDL_GPUTexture* target, SDL_GPUTransferBuffer* download) {
    std::vector<Uint32> atlas(64);
    for (unsigned i=0; i<atlas.size(); ++i)
        atlas[i]=(i*313333333u)^0xab780055u;
    gpu::Materials materials(device);
    gpu::Walls walls(device);
    if (!materials.initializeSamples(8,8,atlas) ||
        !walls.initializeVerticalSpans(SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM)) return false;
    first_person::RenderWorkers cpu(1);
    std::array<first_person::ColumnSpans,width> columns{};
    std::vector<first_person::VerticalSpan> spans{
        {-4,18,-7,4,3,2,2}, {3,10,9,2,-5,3,12},
        {2,13,-100,4,0,1,7}, {-4,-1,0,-1,1,3,0},
        {0,13,-15,0,2147483647,2147483647,1}};
    columns[3]={0,4};
    columns[31]={1,1};
    columns[40]={4,1};
    for (int frame=0; frame<3; ++frame) {
        if (frame==1) std::swap(spans[0],spans[2]);
        if (frame==2) columns.fill({});
        std::vector<Uint32> expected(width*height,0);
        if (!cpu.composeVerticalSpans(expected,width,height,columns.data(),spans.data(),spans.size(),
                                      atlas.data(),atlas.size()) ||
            !walls.prepareVerticalSpans(width,height,columns.data(),spans.data(),spans.size(),materials))
            return false;
        auto* cmd=SDL_AcquireGPUCommandBuffer(device);
        if (!cmd) return false;
        if (!walls.upload(cmd)) { SDL_CancelGPUCommandBuffer(cmd); return false; }
        SDL_GPUColorTargetInfo color{};
        color.texture=target;
        color.load_op=SDL_GPU_LOADOP_CLEAR;
        color.store_op=SDL_GPU_STOREOP_STORE;
        if(!vortex::gpu::recordRenderPass(cmd,color,nullptr,[&](SDL_GPURenderPass* pass) {
            walls.draw(cmd,pass,materials.binding());
        })) { SDL_CancelGPUCommandBuffer(cmd); return false; }
        if (!span_test::check(device,cmd,target,download,expected,frame)) return false;
    }
    return true;
}
}

int main() { return span_test::run(compare); }
