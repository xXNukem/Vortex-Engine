#pragma once
#include <SDL3/SDL_gpu.h>
namespace vortex::gpu {
// Submit one tightly packed RGBA8 rectangle to a borrowed texture. Inputs
// may be released after return. Coordinates must fit the destination.
bool uploadRgba(SDL_GPUDevice*, SDL_GPUTexture*, const Uint8* pixels,
                Uint32 width,Uint32 height,Uint32 x=0,Uint32 y=0);
}
