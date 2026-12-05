#pragma once
#include <SDL3/SDL_render.h>
#include <SDL3/SDL_gpu.h>

namespace vortex::gpu {
// Mixed SDL_Renderer / GPU presentation. The renderer owns the borrowed GPU device.
// Release scene resources before SDL_DestroyRenderer; the window must outlive both.
SDL_Renderer* createPresenter(SDL_Window* window, SDL_GPUShaderFormat formats,
                              bool (*validate)(SDL_Renderer*) = nullptr);
SDL_GPUDevice* presenterDevice(SDL_Renderer* renderer);
const char* presenterApi(SDL_Renderer* renderer);
}
