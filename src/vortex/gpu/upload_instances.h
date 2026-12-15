#pragma once

#include <vortex/gpu/copy_pass.h>
#include <SDL3/SDL_gpu.h>
#include <cstddef>
#include <cstring>

namespace vortex::gpu::detail {

// Each batch keeps one usage for the lifetime of the buffer pair. On growth
// replace the old pair only after both allocations have succeeded.
inline bool uploadInstances(SDL_GPUDevice* device, SDL_GPUCommandBuffer* commands,
                            SDL_GPUTransferBuffer*& transfer, SDL_GPUBuffer*& instances,
                            Uint32& capacity, const void* data, Uint32 bytes,
                            SDL_GPUBufferUsageFlags usage = SDL_GPU_BUFFERUSAGE_VERTEX) {
    if (bytes == 0) return true;
    if (bytes > capacity) {
        SDL_GPUTransferBufferCreateInfo stagingInfo{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, bytes, 0};
        auto* staging = SDL_CreateGPUTransferBuffer(device, &stagingInfo);
        if (!staging) return false;

        SDL_GPUBufferCreateInfo bufferInfo{usage, bytes, 0};
        auto* buffer = SDL_CreateGPUBuffer(device, &bufferInfo);
        if (!buffer) {
            SDL_ReleaseGPUTransferBuffer(device, staging);
            return false;
        }
        if (transfer) SDL_ReleaseGPUTransferBuffer(device, transfer);
        if (instances) SDL_ReleaseGPUBuffer(device, instances);
        transfer = staging;
        instances = buffer;
        capacity = bytes;
    }

    auto* mapped = SDL_MapGPUTransferBuffer(device, transfer, true);
    if (!mapped) return false;
    std::memcpy(mapped, data, bytes);
    SDL_UnmapGPUTransferBuffer(device, transfer);
    SDL_GPUTransferBufferLocation source{transfer, 0};
    SDL_GPUBufferRegion destination{instances, 0, bytes};
    return recordCopyPass(commands, [&](SDL_GPUCopyPass* pass) {
        SDL_UploadToGPUBuffer(pass, &source, &destination, true);
    });
}

// Each uploaded wall column or prepared span is one four-vertex triangle strip.
inline void drawInstances(SDL_GPUCommandBuffer* commands, SDL_GPURenderPass* pass,
                          SDL_GPUGraphicsPipeline* pipeline, SDL_GPUBuffer* instances,
                          const float (&viewport)[4], SDL_GPUTextureSamplerBinding atlas, std::size_t count,
                          SDL_GPUBuffer* storage=nullptr) {
    if (count == 0) return;
    SDL_GPUBufferBinding binding{instances, 0};
    SDL_PushGPUVertexUniformData(commands, 0, viewport, sizeof(viewport));
    SDL_BindGPUGraphicsPipeline(pass, pipeline);
    SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
    SDL_BindGPUFragmentSamplers(pass, 0, &atlas, 1);
    if (storage) SDL_BindGPUFragmentStorageBuffers(pass,0,&storage,1);
    SDL_DrawGPUPrimitives(pass, 4, static_cast<Uint32>(count), 0, 0);
}
}
