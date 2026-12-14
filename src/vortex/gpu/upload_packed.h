#pragma once

#include <SDL3/SDL_gpu.h>
#include <cstddef>

namespace vortex::gpu::detail {
// Convert borrowed 0xRRGGBBAA words directly into the mapped transfer buffer.
bool uploadPacked(SDL_GPUDevice*,SDL_GPUTexture*,const Uint32* samples,Uint32 width,Uint32 height);
// Consecutive tightly packed rectangles, one submission. Caller verifies
// destination bounds and supplies the total number of borrowed samples.
bool uploadPacked(SDL_GPUDevice*,const SDL_GPUTextureRegion*,std::size_t regions,
                  const Uint32* samples,std::size_t count);
}
