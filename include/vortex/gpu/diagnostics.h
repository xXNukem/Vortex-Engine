#pragma once
#include <SDL3/SDL_gpu.h>

namespace vortex::gpu {
// Optional synchronous breadcrumbs for device-loss investigation. Set
// VORTEX_GPU_DIAGNOSTICS to a writable file path before starting the process.
void traceOperation(const char* operation, SDL_GPUDevice* device=nullptr, const char* error=nullptr);
// Normal mode submits directly. Set VORTEX_GPU_DIAGNOSTIC_FENCES=1 to also wait for completion when tracing.
bool submitCommands(SDL_GPUDevice* device, SDL_GPUCommandBuffer* commands, const char* label);
}
