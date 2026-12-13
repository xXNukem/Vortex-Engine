#include <vortex/gpu/texture_upload.h>
#include <vortex/gpu/copy_pass.h>
#include "submit_commands.h"
#include <SDL3/SDL.h>

#include <cstdint>
#include <cstring>

bool vortex::gpu::uploadRgba(SDL_GPUDevice* gpu, SDL_GPUTexture* texture, const Uint8* pixels, Uint32 width, Uint32 height, Uint32 x, Uint32 y) {
    if (!gpu || !texture || !pixels || !width || !height || Uint64(width)*height>UINT32_MAX/4)
        return SDL_SetError("Invalid RGBA upload");
    SDL_GPUTransferBufferCreateInfo upload{};
    upload.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    upload.size = width*height*4;
    auto* staging = SDL_CreateGPUTransferBuffer(gpu, &upload);
    if (!staging) return false;
    auto* mapped = SDL_MapGPUTransferBuffer(gpu, staging, false);
    if (!mapped) {
        SDL_ReleaseGPUTransferBuffer(gpu, staging);
        return false;
    }
    std::memcpy(mapped, pixels, width*height*4);
    SDL_UnmapGPUTransferBuffer(gpu, staging);
    const bool ok=vortex::gpu::detail::submitCommands(gpu,[&](SDL_GPUCommandBuffer* commands) {
        SDL_GPUTextureTransferInfo source{};
        source.transfer_buffer = staging;
        SDL_GPUTextureRegion region{};
        region.texture = texture;
        region.x=x; region.y=y;
        region.w = width;
        region.h = height;
        region.d = 1;
        return vortex::gpu::recordCopyPass(commands, [&](SDL_GPUCopyPass* copy) {
            SDL_UploadToGPUTexture(copy, &source, &region, false);
        });
    });
    SDL_ReleaseGPUTransferBuffer(gpu, staging);
    return ok;
}
