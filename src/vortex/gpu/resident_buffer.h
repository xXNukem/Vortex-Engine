#pragma once
#include "upload_instances.h"
#include <vortex/render/lighting.h>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>

namespace vortex::gpu::detail {
// Record uploads now. The command owner commits revision only on submission.
struct Buffer {
    explicit Buffer(SDL_GPUDevice* d) : device(d) {}
    Buffer(const Buffer&) = delete;
    Buffer& operator=(const Buffer&) = delete;
    SDL_GPUDevice* device;
    SDL_GPUTransferBuffer* transfer{};
    SDL_GPUBuffer* gpu{};
    Uint32 capacity{};
    std::optional<std::uint64_t> revision{};
    ~Buffer() {
        if (transfer) SDL_ReleaseGPUTransferBuffer(device,transfer);
        if (gpu) SDL_ReleaseGPUBuffer(device,gpu);
    }
    bool send(SDL_GPUCommandBuffer* commands,const void* p,std::size_t n,SDL_GPUBufferUsageFlags usage) {
        revision.reset();
        if (n>UINT32_MAX) return SDL_SetError("GPU buffer exceeds device limits");
        return detail::uploadInstances(device,commands,transfer,gpu,capacity,p,Uint32(n),usage);
    }
    bool sendMap(SDL_GPUCommandBuffer* cmd,const lighting::Map* map, bool same) {
        if (!map || map->words.empty()) return true;
        if (same && revision==map->revision) return true;
        const auto size=map->words.size()*sizeof(Uint32);
        if (!same || !revision || *revision+1!=map->revision ||
            size>capacity || (map->changes.size()==1 && map->changes[0].end-map->changes[0].start==map->words.size()))
            return send(cmd,map->words.data(),size,SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ);
        return map->changes.empty() || patch(cmd,map->words.data(),map->changes);
    }
    template<class Ranges>
    bool patch(SDL_GPUCommandBuffer* cmd,const Uint32* words,const Ranges& ranges) {
        for (auto r:ranges)
            if (r.start>=r.end || r.end>capacity/4) return SDL_SetError("Invalid buffer patch");
        revision.reset();
        auto* data=static_cast<Uint32*>(SDL_MapGPUTransferBuffer(device,transfer,true));
        if (!data) return false;
        for (auto r:ranges) std::memcpy(data+r.start,words+r.start,(r.end-r.start)*4);
        SDL_UnmapGPUTransferBuffer(device,transfer);
        return recordCopyPass(cmd,[&](auto* pass) {
            for (auto r:ranges) {
                SDL_GPUTransferBufferLocation src{transfer,Uint32(r.start*4)};
                SDL_GPUBufferRegion dst{gpu,src.offset,Uint32((r.end-r.start)*4)};
                SDL_UploadToGPUBuffer(pass,&src,&dst,false);
            }
        });
    }
};
}
