#pragma once
#include <vortex/gpu/copy_pass.h>
#include <vortex/gpu/render_pass.h>
#include <SDL3/SDL.h>

#include <cstddef>
#include <cstdio>
#include <vector>

namespace span_test {
constexpr int width=64, height=13;
template <class Batch, class Draw>
bool check(SDL_GPUDevice* device, SDL_GPUTexture* target, SDL_GPUTransferBuffer* download,
           const std::vector<Uint32>& expected, int frame, Batch& batch, Draw draw) {
    if (expected.size() != width * height) return SDL_SetError("Invalid span reference size");
    auto* cmd = SDL_AcquireGPUCommandBuffer(device);
    if (!cmd) return false;
    SDL_GPUColorTargetInfo color{};
    color.texture = target;
    color.load_op = SDL_GPU_LOADOP_CLEAR;
    color.store_op = SDL_GPU_STOREOP_STORE;
    if (!batch.upload(cmd) || !vortex::gpu::recordRenderPass(cmd, color, nullptr,
            [&](SDL_GPURenderPass* pass) { draw(cmd, pass); })) {
        SDL_CancelGPUCommandBuffer(cmd);
        return false;
    }
    SDL_GPUTextureRegion src{};
    src.texture=target; src.w=width; src.h=height; src.d=1;
    SDL_GPUTextureTransferInfo dst{};
    dst.transfer_buffer=download;
    if (!vortex::gpu::recordCopyPass(cmd, [&](SDL_GPUCopyPass* copy) {
        SDL_DownloadFromGPUTexture(copy,&src,&dst);
    })) {
        SDL_CancelGPUCommandBuffer(cmd);
        return false;
    }
    auto* fence=SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    if (!fence) return false;
    bool ok=SDL_WaitForGPUFences(device,true,&fence,1);
    SDL_ReleaseGPUFence(device,fence);
    if (!ok) return false;
    auto* bytes=static_cast<Uint8*>(SDL_MapGPUTransferBuffer(device,download,false));
    if (!bytes) return false;
    for (std::size_t i=0; i<expected.size(); ++i)
        for (unsigned c=0; c<4; ++c)
            if (bytes[4*i+c]!=Uint8(expected[i]>>(24-8*c))) {
                SDL_SetError("RGBA mismatch at frame %d, pixel %zu, channel %u",frame,i,c);
                ok=false;
            }
    SDL_UnmapGPUTransferBuffer(device,download);
    return ok;
}

template<class Compare>
int run(Compare compare) {
    if (!SDL_Init(SDL_INIT_VIDEO)) { std::fprintf(stderr,"%s\n",SDL_GetError()); return 1; }
    auto* dev=SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_MSL|SDL_GPU_SHADERFORMAT_SPIRV|
                                  SDL_GPU_SHADERFORMAT_DXIL,false,nullptr);
    if (!dev) { std::fprintf(stderr,"%s\n",SDL_GetError()); SDL_Quit(); return 1; }
    SDL_GPUTextureCreateInfo t{};
    t.type=SDL_GPU_TEXTURETYPE_2D; t.format=SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    t.usage=SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    t.width=width; t.height=height; t.layer_count_or_depth=t.num_levels=1;
    auto* target=SDL_CreateGPUTexture(dev,&t);
    SDL_GPUTransferBufferCreateInfo b{SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, width * height * 4, 0};
    auto* download=SDL_CreateGPUTransferBuffer(dev,&b);
    bool ok=target && download && compare(dev,target,download);
    if (!ok) std::fprintf(stderr,"%s\n",SDL_GetError());
    if (download) SDL_ReleaseGPUTransferBuffer(dev,download);
    if (target) SDL_ReleaseGPUTexture(dev,target);
    SDL_DestroyGPUDevice(dev);
    SDL_Quit();
    return ok ? 0 : 1;
}
}
