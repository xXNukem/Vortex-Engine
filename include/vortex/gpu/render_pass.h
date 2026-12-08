#pragma once
#include <SDL3/SDL_gpu.h>

namespace vortex::gpu {
// Record one render pass on a borrowed command buffer. The recorder is called
// synchronously only after a successful begin. The pass ends before return or
// exception propagation. Submission, cancellation and swapchain ownership stay
// with the command-buffer owner. False preserves SDL's begin error.
template<class Record>
bool recordRenderPass(SDL_GPUCommandBuffer* commands,const SDL_GPUColorTargetInfo& target,
                      const SDL_GPUDepthStencilTargetInfo* depth,Record record) {
    auto* pass=SDL_BeginGPURenderPass(commands,&target,1,depth);
    if(!pass) return false;
    struct EndPass {
        SDL_GPURenderPass* pass;
        ~EndPass() { SDL_EndGPURenderPass(pass); }
    } guard{pass};
    record(pass);
    return true;
}
}
