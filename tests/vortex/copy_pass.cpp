#include <SDL3/SDL.h>
#include <cstring>

// Replace only the pass boundary in this standalone test. Buffer allocation,
// transfers, cancellation, submission, synchronization and readback use SDL.
static bool reject;
static int ends;
static SDL_GPUCopyPass* begin(SDL_GPUCommandBuffer* commands) {
    if (reject) {
        SDL_SetError("controlled transfer rejection");
        return nullptr;
    }
    return SDL_BeginGPUCopyPass(commands);
}
static void end(SDL_GPUCopyPass* pass) {
    ++ends;
    SDL_EndGPUCopyPass(pass);
}
static int cancellations;
static bool cancel(SDL_GPUCommandBuffer* commands) {
    ++cancellations;
    return SDL_CancelGPUCommandBuffer(commands);
}
#define SDL_CancelGPUCommandBuffer cancel
#include "../../src/vortex/gpu/submit_commands.h"
#undef SDL_CancelGPUCommandBuffer
#define SDL_BeginGPUCopyPass begin
#define SDL_EndGPUCopyPass end
#include "../../src/vortex/gpu/upload_instances.h"
#undef SDL_EndGPUCopyPass
#undef SDL_BeginGPUCopyPass

int main() {
    if (!SDL_Init(SDL_INIT_VIDEO)) return 77;
    auto* device=SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_MSL | SDL_GPU_SHADERFORMAT_SPIRV |
                                     SDL_GPU_SHADERFORMAT_DXIL,false,nullptr);
    if (!device) { SDL_Quit(); return 77; }
    SDL_GPUTransferBuffer* staging=nullptr;
    SDL_GPUBuffer* instances=nullptr;
    Uint32 capacity=0;
    const Uint32 words[]={0xabcdef01,0x76543210};
    auto upload=[&](SDL_GPUCommandBuffer* commands) {
        return vortex::gpu::detail::uploadInstances(device,commands,staging,instances,
                                                    capacity,words,sizeof(words));
    };
    SDL_GPUTransferBufferCreateInfo info{SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, sizeof(words), 0};
    auto* download=SDL_CreateGPUTransferBuffer(device,&info);
    auto run=[&] {
        reject=true;
        const bool rejected=!vortex::gpu::detail::submitCommands(device,upload) && ends==0 &&
                            std::strcmp(SDL_GetError(),"controlled transfer rejection")==0;
        if (!rejected || cancellations!=1) return false;
        reject=false;
        if (!vortex::gpu::detail::submitCommands(device,upload) || cancellations!=1) return false;
        auto* commands=SDL_AcquireGPUCommandBuffer(device);
        if (!commands) return false;
        if (!vortex::gpu::recordCopyPass(commands,[&](SDL_GPUCopyPass* pass) {
            SDL_GPUBufferRegion source{instances,0,sizeof(words)};
            SDL_GPUTransferBufferLocation dest{download,0};
            SDL_DownloadFromGPUBuffer(pass,&source,&dest);
        })) {
            SDL_CancelGPUCommandBuffer(commands);
            return false;
        }
        auto* fence=SDL_SubmitGPUCommandBufferAndAcquireFence(commands);
        if (!fence) return false;
        const bool ready=SDL_WaitForGPUFences(device,true,&fence,1);
        SDL_ReleaseGPUFence(device,fence);
        if (!ready || ends!=2) return false;
        const auto* data=SDL_MapGPUTransferBuffer(device,download,false);
        if (!data) return false;
        const bool match=std::memcmp(data,words,sizeof(words))==0;
        SDL_UnmapGPUTransferBuffer(device,download);
        return match;
    };
    const bool ok=download && run();
    if (download) SDL_ReleaseGPUTransferBuffer(device,download);
    if (staging) SDL_ReleaseGPUTransferBuffer(device,staging);
    if (instances) SDL_ReleaseGPUBuffer(device,instances);
    SDL_DestroyGPUDevice(device);
    SDL_Quit();
    return ok ? 0 : 1;
}
