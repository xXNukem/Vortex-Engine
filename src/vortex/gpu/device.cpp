#include "vortex/gpu/device.h"

namespace vortex::gpu {
bool Device::open(SDL_Window* window, SDL_GPUShaderFormat formats, const char* driver, bool debug) {
    if (device_ || !window)
        return SDL_SetError("GPU device already open or window missing");
    if (!SDL_GPUSupportsShaderFormats(formats, driver))
        return SDL_SetError("No compatible GPU driver for requested shader formats (driver %s)", driver ? driver : "auto");
    auto* candidate = SDL_CreateGPUDevice(formats, debug, driver);
    if (!candidate) return false;
    if (!SDL_ClaimWindowForGPUDevice(candidate, window)) {
        SDL_DestroyGPUDevice(candidate);
        return false;
    }
    device_ = candidate;
    window_ = window;
    return true;
}
bool Device::present(Record record, void* context, Uint32& width, Uint32& height) {
    width = height = 0;
    if (!device_ || !record) return SDL_SetError("Presentation needs a device and recording callback");
    auto* commands = SDL_AcquireGPUCommandBuffer(device_);
    if (!commands) return false;
    SDL_GPUTexture* target = nullptr;
    if (!SDL_WaitAndAcquireGPUSwapchainTexture(commands, window_, &target, &width, &height)) {
        SDL_CancelGPUCommandBuffer(commands);
        return false;
    }
    if (target) record(context, commands, target, width, height);
    else width = height = 0;
    return SDL_SubmitGPUCommandBuffer(commands);
}

Device::~Device() {
    if (device_) {
        SDL_ReleaseWindowFromGPUDevice(device_, window_);
        SDL_DestroyGPUDevice(device_);
    }
}
}
