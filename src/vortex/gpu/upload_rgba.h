#pragma once
#include <SDL3/SDL.h>
#include <cstring>

inline bool uploadRgba(SDL_GPUDevice* gpu, SDL_GPUTexture* texture, const Uint8* pixels, Uint32 width, Uint32 height, Uint32 x=0, Uint32 y=0) {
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
    auto* commands = SDL_AcquireGPUCommandBuffer(gpu);
    if (commands) {
        auto* copy = SDL_BeginGPUCopyPass(commands);
        SDL_GPUTextureTransferInfo source{};
        source.transfer_buffer = staging;
        SDL_GPUTextureRegion region{};
        region.texture = texture;
        region.x=x; region.y=y;
        region.w = width;
        region.h = height;
        region.d = 1;
        SDL_UploadToGPUTexture(copy, &source, &region, false);
        SDL_EndGPUCopyPass(copy);
    }
    bool ok = commands && SDL_SubmitGPUCommandBuffer(commands);
    SDL_ReleaseGPUTransferBuffer(gpu, staging);
    return ok;
}
