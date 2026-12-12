#pragma once
#include <vortex/gpu/copy_pass.h>
#include <cstdint>
#include <limits>
#include <vector>

namespace vortex::gpu {
// Synchronous capture of a borrowed, single-sample RGBA8 target. Supply the
// target's dimensions. Output words use the portable 0xRRGGBBAA convention.
// Keep the device alive until destruction and serialize with target submission.
class FrameReadback {
public:
    explicit FrameReadback(SDL_GPUDevice* device) : device_(device) {}
    FrameReadback(const FrameReadback&)=delete;
    FrameReadback& operator=(const FrameReadback&)=delete;
    ~FrameReadback() { if (buffer_) SDL_ReleaseGPUTransferBuffer(device_,buffer_); }

    bool capture(SDL_GPUTexture* texture,unsigned width,unsigned height,std::vector<std::uint32_t>& pixels) {
        if (!texture || !width || !height || std::uint64_t(width)*height>std::numeric_limits<Uint32>::max()/4)
            return SDL_SetError("Invalid RGBA capture dimensions");
        const auto count=width*height;
        if (count>capacity_) {
            SDL_GPUTransferBufferCreateInfo info{};
            info.usage=SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
            info.size=count*4;
            auto* next=SDL_CreateGPUTransferBuffer(device_,&info);
            if (!next) return false;
            if (buffer_) SDL_ReleaseGPUTransferBuffer(device_,buffer_);
            buffer_=next;
            capacity_=count;
        }
        auto* cmd=SDL_AcquireGPUCommandBuffer(device_);
        if (!cmd) return false;
        SDL_GPUTextureRegion source{};
        source.texture=texture;
        source.w=width;
        source.h=height;
        source.d=1;
        SDL_GPUTextureTransferInfo destination{};
        destination.transfer_buffer=buffer_;
        if (!recordCopyPass(cmd,[&](auto* pass){SDL_DownloadFromGPUTexture(pass,&source,&destination);})) {
            SDL_CancelGPUCommandBuffer(cmd);
            return false;
        }
        auto* fence=SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
        if (!fence) return false;
        const bool ready=SDL_WaitForGPUFences(device_,true,&fence,1);
        SDL_ReleaseGPUFence(device_,fence);
        if (!ready) return false;
        pixels.resize(count);
        const auto* rgba=static_cast<const Uint8*>(SDL_MapGPUTransferBuffer(device_,buffer_,false));
        if (!rgba) return false;
        for (auto& pixel:pixels) {
            pixel=(std::uint32_t(rgba[0])<<24)|(std::uint32_t(rgba[1])<<16)|(std::uint32_t(rgba[2])<<8)|rgba[3];
            rgba+=4;
        }
        SDL_UnmapGPUTransferBuffer(device_,buffer_);
        return true;
    }
private:
    SDL_GPUDevice* device_;
    SDL_GPUTransferBuffer* buffer_{};
    Uint32 capacity_{};
};
}
