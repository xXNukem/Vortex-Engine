#include <vortex/gpu/texture_upload.h>
#include <vortex/gpu/copy_pass.h>
#include "submit_commands.h"
#include "upload_packed.h"
#include <SDL3/SDL.h>

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace vortex::gpu {
namespace {
template<class Write>
bool upload(SDL_GPUDevice* gpu,const SDL_GPUTextureRegion* regions,std::size_t n,Uint64 count,Write write) {
    if (!gpu || !regions || !count || count>UINT32_MAX/4) return SDL_SetError("Invalid RGBA upload");
    Uint64 remaining=count;
    for (std::size_t i=0;i<n;++i) {
        const auto& r=regions[i];
        const auto area=Uint64(r.w)*r.h;
        if (!r.texture || !area || area>remaining) return SDL_SetError("Invalid RGBA region");
        remaining-=area;
    }
    if (remaining) return SDL_SetError("Incomplete RGBA upload");
    SDL_GPUTransferBufferCreateInfo upload{};
    upload.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    upload.size = Uint32(count)*4;
    auto* staging = SDL_CreateGPUTransferBuffer(gpu, &upload);
    if (!staging) return false;
    auto* mapped = SDL_MapGPUTransferBuffer(gpu, staging, false);
    if (!mapped) {
        SDL_ReleaseGPUTransferBuffer(gpu, staging);
        return false;
    }
    write(static_cast<Uint8*>(mapped),std::size_t(count));
    SDL_UnmapGPUTransferBuffer(gpu, staging);
    const bool ok=vortex::gpu::detail::submitCommands(gpu,[&](SDL_GPUCommandBuffer* commands) {
        SDL_GPUTextureTransferInfo source{};
        source.transfer_buffer = staging;
        return vortex::gpu::recordCopyPass(commands, [&](SDL_GPUCopyPass* copy) {
            for (std::size_t i=0;i<n;++i) {
                SDL_UploadToGPUTexture(copy, &source, &regions[i], false);
                source.offset+=regions[i].w*regions[i].h*4;
            }
        });
    });
    SDL_ReleaseGPUTransferBuffer(gpu, staging);
    return ok;
}
}

bool uploadRgba(SDL_GPUDevice* gpu,SDL_GPUTexture* texture,const Uint8* pixels,
                Uint32 width,Uint32 height,Uint32 x,Uint32 y) {
    if (!pixels) return SDL_SetError("Invalid RGBA upload");
    const SDL_GPUTextureRegion r{texture,0,0,x,y,0,width,height,1};
    return upload(gpu,&r,1,Uint64(width)*height,[pixels](Uint8* dest,std::size_t count) noexcept {
        std::memcpy(dest,pixels,count*4);
    });
}

bool detail::uploadPacked(SDL_GPUDevice* gpu,SDL_GPUTexture* texture,const Uint32* samples,
                          Uint32 width,Uint32 height) {
    if (Uint64(width)*height>UINT32_MAX/4) return SDL_SetError("Invalid packed image");
    const SDL_GPUTextureRegion r{texture,0,0,0,0,0,width,height,1};
    return uploadPacked(gpu,&r,1,samples,std::size_t(width)*height);
}

bool detail::uploadPacked(SDL_GPUDevice* gpu,const SDL_GPUTextureRegion* regions,std::size_t n,
                          const Uint32* samples,std::size_t pixels) {
    if (!samples) return SDL_SetError("Missing packed pixels");
    return upload(gpu,regions,n,pixels,[samples](Uint8* dest,std::size_t count) noexcept {
        for (std::size_t i=0;i<count;++i) {
            const Uint32 rgba=SDL_Swap32BE(samples[i]);
            std::memcpy(dest+4*i,&rgba,sizeof(rgba));
        }
    });
}
}
