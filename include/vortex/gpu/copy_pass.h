#pragma once
#include <SDL3/SDL_gpu.h>

namespace vortex::gpu {
// Record transfers synchronously on a borrowed command buffer. A failed begin
// skips the callback and preserves SDL's error. End precedes return or unwinding.
// The caller owns submission, fences, cancellation and staging-buffer lifetime.
template<class Record>
bool recordCopyPass(SDL_GPUCommandBuffer* commands, Record record) {
    auto* pass = SDL_BeginGPUCopyPass(commands);
    if (!pass) return false;
    struct EndPass {
        SDL_GPUCopyPass* pass;
        ~EndPass() { SDL_EndGPUCopyPass(pass); }
    } guard{pass};
    record(pass);
    return true;
}
}
