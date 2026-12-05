#include "vortex/gpu/presenter.h"
#include "vortex/gpu/diagnostics.h"
#include <SDL3/SDL.h>
#include <memory>
#include <string>
#include <string_view>

namespace vortex::gpu {
namespace {
constexpr char apiProperty[]="vortex.gpu.presenter.api";
}

const char* presenterApi(SDL_Renderer* renderer) {
    return renderer ? SDL_GetStringProperty(SDL_GetRendererProperties(renderer),apiProperty,nullptr) : nullptr;
}

SDL_GPUDevice* presenterDevice(SDL_Renderer* renderer) {
#ifdef SDL_PROP_RENDERER_GPU_DEVICE_POINTER
    return renderer ? static_cast<SDL_GPUDevice*>(SDL_GetPointerProperty(
        SDL_GetRendererProperties(renderer),SDL_PROP_RENDERER_GPU_DEVICE_POINTER,nullptr)) : nullptr;
#else
    (void)renderer;
    return nullptr;
#endif
}

SDL_Renderer* createPresenter(SDL_Window* window, SDL_GPUShaderFormat formats,
                              bool (*validate)(SDL_Renderer*)) {
#ifndef SDL_PROP_RENDERER_CREATE_GPU_SHADERS_MSL_BOOLEAN
    (void)window;
    (void)formats;
    (void)validate;
    SDL_SetError("Mixed GPU presentation requires SDL 3.4");
    return nullptr;
#else
    const auto props=SDL_CreateProperties();
    if (!props) return nullptr;
    const bool configured=SDL_SetPointerProperty(props,SDL_PROP_RENDERER_CREATE_WINDOW_POINTER,window) &&
        SDL_SetStringProperty(props,SDL_PROP_RENDERER_CREATE_NAME_STRING,"gpu") &&
        SDL_SetBooleanProperty(props,SDL_PROP_RENDERER_CREATE_GPU_SHADERS_MSL_BOOLEAN,formats & SDL_GPU_SHADERFORMAT_MSL) &&
        SDL_SetBooleanProperty(props,SDL_PROP_RENDERER_CREATE_GPU_SHADERS_DXIL_BOOLEAN,formats & SDL_GPU_SHADERFORMAT_DXIL) &&
        SDL_SetBooleanProperty(props,SDL_PROP_RENDERER_CREATE_GPU_SHADERS_SPIRV_BOOLEAN,formats & SDL_GPU_SHADERFORMAT_SPIRV);
    traceOperation("create SDL GPU renderer");
    std::unique_ptr<SDL_Renderer,decltype(&SDL_DestroyRenderer)> candidate(
        configured ? SDL_CreateRendererWithProperties(props) : nullptr,SDL_DestroyRenderer);
    SDL_DestroyProperties(props);
    if (!candidate) {
        traceOperation("create SDL GPU renderer failed",nullptr,SDL_GetError());
        return nullptr;
    }
    auto* device=presenterDevice(candidate.get());
    traceOperation("validate presenter",device);
    if (!device || !(SDL_GetGPUShaderFormats(device) & formats))
        SDL_SetError("GPU presenter does not support the requested shader formats");
    else if (!validate || validate(candidate.get())) {
        const char* driver=SDL_GetGPUDeviceDriver(device);
        const std::string_view name=driver ? driver : "";
        const char* api=name=="metal" ? "Metal" : name=="direct3d12" ? "D3D12" : name=="vulkan" ? "Vulkan" : driver;
        if (api && SDL_SetStringProperty(SDL_GetRendererProperties(candidate.get()),apiProperty,api))
            return candidate.release();
    }
    const std::string error=SDL_GetError();
    traceOperation("discard rejected presenter",device,error.c_str());
    candidate.reset();
    traceOperation("rejected presenter destroyed");
    SDL_SetError("%s",error.c_str());
    return nullptr;
#endif
}
}
