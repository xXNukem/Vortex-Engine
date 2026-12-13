#pragma once
#include <SDL3/SDL_render.h>
#include <SDL3/SDL_gpu.h>

namespace vortex::gpu {
// Mixed SDL_Renderer / GPU presentation. The renderer owns the borrowed GPU device.
// Release scene resources before SDL_DestroyRenderer; the window must outlive both.
SDL_Renderer* createPresenter(SDL_Window* window, SDL_GPUShaderFormat formats,
                              bool (*validate)(SDL_Renderer*) = nullptr);
// A Windows DXGI flip presentation prevents subsequent GDI use on the
// same handle. Query before releasing the current renderer on the SDL thread.
bool requiresSoftwareWindow(SDL_Renderer* renderer);
// Create a fresh top-level presentation window and its software renderer before
// retiring the old window. Caller owns both and must rebind borrowed handles.
// The old window remains usable on failure. Intended for DXGI flip -> GDI.
SDL_Window* createSoftwarePresentationWindow(SDL_Window* old, SDL_Renderer** software);
SDL_GPUDevice* presenterDevice(SDL_Renderer* renderer);
const char* presenterApi(SDL_Renderer* renderer);
}
