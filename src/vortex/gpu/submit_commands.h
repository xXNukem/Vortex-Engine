#pragma once
#include <SDL3/SDL_gpu.h>

namespace vortex::gpu::detail {
// For work without a swapchain acquisition. SDL consumes the command buffer
// on submit. A recorder failure or exception discards the entire recording.
template<class Record>
bool submitCommands(SDL_GPUDevice* device,Record record) {
    auto* commands=SDL_AcquireGPUCommandBuffer(device);
    if (!commands) return false;
    struct Cancel {
        SDL_GPUCommandBuffer* commands;
        ~Cancel() { if (commands) SDL_CancelGPUCommandBuffer(commands); }
    } guard{commands};
    if (!record(commands)) return false;
    guard.commands=nullptr;
    return SDL_SubmitGPUCommandBuffer(commands);
}
}
