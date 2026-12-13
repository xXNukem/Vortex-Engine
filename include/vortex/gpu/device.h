#pragma once
#include <SDL3/SDL_gpu.h>
#include <SDL3/SDL_video.h>

namespace vortex::gpu {
// Main-thread owner. The window and SDL video subsystem must outlive Device.
// Failures return false and leave the reason in SDL_GetError().
class Device {
public:
    Device() = default;
    Device(const Device&) = delete;
    Device& operator=(const Device&) = delete;
    ~Device();
    bool open(SDL_Window* window, SDL_GPUShaderFormat formats,
              const char* driver = nullptr, bool debug = false);
    // Own a device without a swapchain for offscreen rendering and readback.
    // Initialize SDL video first. Release borrowed scene resources before
    // destruction. A failed open leaves this object closed and reusable.
    bool openOffscreen(SDL_GPUShaderFormat formats,const char* driver=nullptr,bool debug=false);
    // Called synchronously on the window thread only when a drawable exists.
    // The callback records and ends its own passes. All handles are borrowed.
    using Record = void (*)(void*, SDL_GPUCommandBuffer*, SDL_GPUTexture*, Uint32, Uint32) noexcept;
    // Acquires and submits one frame. A skipped drawable reports zero dimensions.
    bool present(Record record, void* context, Uint32& width, Uint32& height);
    SDL_GPUDevice* handle() const { return device_; }
    SDL_Window* window() const { return window_; }
private:
    SDL_GPUDevice* device_ = nullptr;
    SDL_Window* window_ = nullptr;
};
}
