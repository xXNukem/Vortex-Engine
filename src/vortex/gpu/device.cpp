#include "vortex/gpu/device.h"

namespace vortex::gpu {
bool Device::open(SDL_Window* window, SDL_GPUShaderFormat formats, const char* driver, bool debug) {
    if (device_ || !window)
        return SDL_SetError("GPU device already open or window missing");
    if (!openOffscreen(formats,driver,debug)) return false;
    if (!SDL_ClaimWindowForGPUDevice(device_,window)) {
        SDL_DestroyGPUDevice(device_);
        device_=nullptr;
        return false;
    }
    window_=window;
    return true;
}
bool Device::openOffscreen(SDL_GPUShaderFormat formats,const char* driver,bool debug) {
    if (device_) return SDL_SetError("GPU device already open");
    if (!SDL_GPUSupportsShaderFormats(formats, driver))
        return SDL_SetError("No compatible GPU driver for requested shader formats (driver %s)", driver ? driver : "auto");
    device_=SDL_CreateGPUDevice(formats,debug,driver);
    return device_!=nullptr;
}
bool Device::present(Record record, void* context, Uint32& width, Uint32& height) {
    width = height = 0;
    if (!window_ || !device_ || !record) return SDL_SetError("Presentation needs a window, device and callback");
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
        if (window_) SDL_ReleaseWindowFromGPUDevice(device_, window_);
        SDL_DestroyGPUDevice(device_);
    }
}
}
