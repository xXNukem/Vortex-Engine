#include "overlay_faults.h"
#include <SDL3/SDL.h>
#include <cstdlib>
#include <dlfcn.h>

namespace {
using overlay_faults::Boundary;
Boundary selected{};
bool armed=false;
unsigned skipCalls=0;
bool samplerCreated=false;
SDL_GPUCommandBuffer* awaitingCancel=nullptr;
SDL_Window* rejectedWindow=nullptr;
unsigned cancellations=0;
thread_local Uint64 textureArea{};

template<class Function>
Function fromSDL(const char* name) {
    auto symbol=dlsym(RTLD_NEXT,name);
    if (!symbol) std::abort();
    return reinterpret_cast<Function>(symbol);
}

bool reject(Boundary boundary) {
    if (!armed || boundary!=selected) return false;
    if (skipCalls) { --skipCalls; return false; }
    armed=false;
    SDL_SetError("controlled overlay failure");
    return true;
}
}

void overlay_faults::arm(Boundary boundary,unsigned skip) {
    skipCalls=skip;
    selected=boundary;
    armed=true;
    samplerCreated=false;
    awaitingCancel=nullptr;
    rejectedWindow=nullptr;
    cancellations=0;
}

bool overlay_faults::consumed() {
    // Mapping happens before command acquisition. Submission consumes the
    // command buffer even on failure. Only failed pass begins must cancel.
    const bool mustCancel=selected==Boundary::copy || selected==Boundary::render;
    return !armed && !awaitingCancel && !rejectedWindow && cancellations==unsigned(mustCancel);
}

unsigned long long overlay_faults::texturePixels() { return textureArea; }

extern "C" SDL_GPUTexture* SDLCALL SDL_CreateGPUTexture(SDL_GPUDevice* device,const SDL_GPUTextureCreateInfo* info) {
    static auto real=fromSDL<decltype(&SDL_CreateGPUTexture)>("SDL_CreateGPUTexture");
    auto* texture=real(device,info);
    if (texture) textureArea=Uint64(info->width)*info->height;
    return texture;
}

extern "C" bool SDLCALL SDL_ShowWindow(SDL_Window* window) {
    if (reject(Boundary::showWindow)) {
        rejectedWindow = window;
        return false;
    }
    static auto real = fromSDL<decltype(&SDL_ShowWindow)>("SDL_ShowWindow");
    return real(window);
}

extern "C" void SDLCALL SDL_DestroyWindow(SDL_Window* window) {
    if (window && window == rejectedWindow && !SDL_GetRenderer(window)) rejectedWindow = nullptr;
    static auto real = fromSDL<decltype(&SDL_DestroyWindow)>("SDL_DestroyWindow");
    real(window);
}

extern "C" SDL_GPUSampler* SDLCALL SDL_CreateGPUSampler(SDL_GPUDevice* device,const SDL_GPUSamplerCreateInfo* info) {
    static auto real=fromSDL<decltype(&SDL_CreateGPUSampler)>("SDL_CreateGPUSampler");
    auto* sampler=real(device,info);
    if (armed && selected==Boundary::pipelineAfterSampler && sampler) samplerCreated=true;
    return sampler;
}
extern "C" SDL_GPUGraphicsPipeline* SDLCALL SDL_CreateGPUGraphicsPipeline(
    SDL_GPUDevice* device,const SDL_GPUGraphicsPipelineCreateInfo* info) {
    if (samplerCreated && reject(Boundary::pipelineAfterSampler)) return nullptr;
    static auto real=fromSDL<decltype(&SDL_CreateGPUGraphicsPipeline)>("SDL_CreateGPUGraphicsPipeline");
    return real(device,info);
}
extern "C" void* SDLCALL SDL_MapGPUTransferBuffer(SDL_GPUDevice* d,SDL_GPUTransferBuffer* b,bool cycle) {
    if (reject(Boundary::map)) return nullptr;
    static auto real=fromSDL<decltype(&SDL_MapGPUTransferBuffer)>("SDL_MapGPUTransferBuffer");
    return real(d,b,cycle);
}
extern "C" SDL_GPUCopyPass* SDLCALL SDL_BeginGPUCopyPass(SDL_GPUCommandBuffer* cmd) {
    if (reject(Boundary::copy)) { awaitingCancel=cmd; return nullptr; }
    static auto real=fromSDL<decltype(&SDL_BeginGPUCopyPass)>("SDL_BeginGPUCopyPass");
    return real(cmd);
}
extern "C" SDL_GPURenderPass* SDLCALL SDL_BeginGPURenderPass(SDL_GPUCommandBuffer* cmd,
    const SDL_GPUColorTargetInfo* colors,Uint32 count,const SDL_GPUDepthStencilTargetInfo* depth) {
    if (reject(Boundary::render)) { awaitingCancel=cmd; return nullptr; }
    static auto real=fromSDL<decltype(&SDL_BeginGPURenderPass)>("SDL_BeginGPURenderPass");
    return real(cmd,colors,count,depth);
}
extern "C" bool SDLCALL SDL_CancelGPUCommandBuffer(SDL_GPUCommandBuffer* cmd) {
    if (cmd==awaitingCancel) { ++cancellations; awaitingCancel=nullptr; }
    static auto real=fromSDL<decltype(&SDL_CancelGPUCommandBuffer)>("SDL_CancelGPUCommandBuffer");
    return real(cmd);
}
extern "C" bool SDLCALL SDL_SubmitGPUCommandBuffer(SDL_GPUCommandBuffer* cmd) {
    if (cmd==awaitingCancel) std::abort();
    if (reject(Boundary::submit)) {
        // Explicit discard models a consumed command that never reached the GPU.
        if (!SDL_CancelGPUCommandBuffer(cmd)) std::abort();
        return false;
    }
    static auto real=fromSDL<decltype(&SDL_SubmitGPUCommandBuffer)>("SDL_SubmitGPUCommandBuffer");
    return real(cmd);
}
