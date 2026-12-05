#include "vortex/gpu/diagnostics.h"
#include <SDL3/SDL.h>
#include <filesystem>
#include <fstream>
#include <mutex>

namespace vortex::gpu {
namespace {
bool enabled() {
    static const bool active=[] {
        const auto* path=SDL_getenv("VORTEX_GPU_DIAGNOSTICS");
        return path && *path;
    }();
    return active;
}
}

void traceOperation(const char* operation, SDL_GPUDevice* device, const char* error) {
    if (!enabled()) return;
    static std::mutex mutex;
    const std::lock_guard<std::mutex> lock(mutex);
    static std::ofstream out(std::filesystem::u8path(SDL_getenv("VORTEX_GPU_DIAGNOSTICS")),
                             std::ios::out | std::ios::app);
    out << SDL_GetTicksNS() << ' ' << operation;
    if (device) out << " api=" << SDL_GetGPUDeviceDriver(device) << " device=" << device;
    if (error) out << " SDL=" << error;
    out << std::endl; // Preserve the last operation even if the driver terminates the process.
}

bool submitCommands(SDL_GPUDevice* device, SDL_GPUCommandBuffer* commands, const char* label) {
    if (!enabled()) return SDL_SubmitGPUCommandBuffer(commands);
    traceOperation(label,device);
    static const bool waitForCompletion=SDL_GetHintBoolean("VORTEX_GPU_DIAGNOSTIC_FENCES",false);
    if (!waitForCompletion) {
        const bool ok=SDL_SubmitGPUCommandBuffer(commands);
        traceOperation(ok ? "submission accepted" : "submit failed",device,ok ? nullptr : SDL_GetError());
        return ok;
    }
    auto* fence=SDL_SubmitGPUCommandBufferAndAcquireFence(commands);
    if (!fence) {
        traceOperation("submit failed",device,SDL_GetError());
        return false;
    }
    traceOperation("waiting for submitted commands",device);
    const bool ok=SDL_WaitForGPUFences(device,true,&fence,1);
    traceOperation(ok ? "submission completed" : "fence failed",device,ok ? nullptr : SDL_GetError());
    SDL_ReleaseGPUFence(device,fence);
    return ok;
}
}
