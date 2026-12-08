#pragma once
#include <vortex/gpu/copy_pass.h>
#include <SDL3/SDL_gpu.h>
#include <cstring>

namespace vortex::gpu::detail {
inline bool uploadInstances(SDL_GPUDevice* device_, SDL_GPUCommandBuffer* cmd,
                            SDL_GPUTransferBuffer*& transfer_, SDL_GPUBuffer*& instances_,
                            Uint32& capacity_, const void* data, Uint32 bytes) {
    if (!bytes) return true;
    if (bytes > capacity_) {
        Uint32 capacity = bytes;
        SDL_GPUTransferBufferCreateInfo t{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,capacity};
        auto* transfer = SDL_CreateGPUTransferBuffer(device_,&t);
        if (!transfer) return false;
        SDL_GPUBufferCreateInfo b{SDL_GPU_BUFFERUSAGE_VERTEX,capacity};
        auto* buffer = SDL_CreateGPUBuffer(device_,&b);
        if (!buffer) {
            SDL_ReleaseGPUTransferBuffer(device_,transfer);
            return false;
        }
        if (transfer_) SDL_ReleaseGPUTransferBuffer(device_,transfer_);
        if (instances_) SDL_ReleaseGPUBuffer(device_,instances_);
        transfer_ = transfer;
        instances_ = buffer;
        capacity_ = capacity;
    }
    auto* ptr = SDL_MapGPUTransferBuffer(device_,transfer_,true);
    if (!ptr) return false;
    std::memcpy(ptr,data,bytes);
    SDL_UnmapGPUTransferBuffer(device_,transfer_);
    SDL_GPUTransferBufferLocation source{transfer_,0};
    SDL_GPUBufferRegion dest{instances_,0,bytes};
    return vortex::gpu::recordCopyPass(cmd, [&](SDL_GPUCopyPass* pass) {
        SDL_UploadToGPUBuffer(pass,&source,&dest,true);
    });
}
}
