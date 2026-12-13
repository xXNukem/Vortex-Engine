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

bool requiresSoftwareWindow(SDL_Renderer* renderer) {
#ifdef SDL_PLATFORM_WINDOWS
    const auto* api=presenterApi(renderer);
    return api && std::string_view(api)=="D3D12";
#else
    (void)renderer;
    return false;
#endif
}

SDL_Window* createSoftwarePresentationWindow(SDL_Window* old, SDL_Renderer** software) {
    if (!old || !software) {
        SDL_SetError("A source window and renderer output are required");
        return nullptr;
    }
    *software=nullptr;
    const auto flags=SDL_GetWindowFlags(old);
    const bool fullscreen=(flags & SDL_WINDOW_FULLSCREEN)!=0;
    const bool maximized=(flags & SDL_WINDOW_MAXIMIZED)!=0;
    const auto* mode=SDL_GetWindowFullscreenMode(old);
    const SDL_DisplayMode savedMode=mode ? *mode : SDL_DisplayMode{};
    const bool relative=SDL_GetWindowRelativeMouseMode(old);
    const bool mouseGrab=SDL_GetWindowMouseGrab(old);
    const bool keyboardGrab=SDL_GetWindowKeyboardGrab(old);
    // Obtain the restore bounds as well as the actual fullscreen display.
    const SDL_DisplayID display=SDL_GetDisplayForWindow(old);
    if (fullscreen && !SDL_SetWindowFullscreen(old,false)) return nullptr;
    std::unique_ptr<SDL_Window,decltype(&SDL_DestroyWindow)> fresh(nullptr,SDL_DestroyWindow);
    std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)> renderer(nullptr, SDL_DestroyRenderer);
    auto fail=[&]() -> SDL_Window* {
        const std::string error=SDL_GetError();
        renderer.reset();
        fresh.reset();
        if (maximized) SDL_MaximizeWindow(old);
        if (fullscreen) SDL_SetWindowFullscreen(old,true);
        SDL_SetError("%s",error.c_str());
        return nullptr;
    };
    int x,y,w,h;
    if ((fullscreen && !SDL_SyncWindow(old)) ||
        (maximized && (!SDL_RestoreWindow(old) || !SDL_SyncWindow(old))) ||
        !SDL_GetWindowPosition(old,&x,&y) ||
        !SDL_GetWindowSize(old,&w,&h)) return fail();
    constexpr auto style=SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY |
        SDL_WINDOW_BORDERLESS | SDL_WINDOW_ALWAYS_ON_TOP;
    fresh.reset(SDL_CreateWindow(SDL_GetWindowTitle(old),w,h,(flags & style) | SDL_WINDOW_HIDDEN));
    if (!fresh || !SDL_SetWindowPosition(fresh.get(),x,y) ||
        (maximized && !SDL_MaximizeWindow(fresh.get()))) return fail();
    if (fullscreen) {
        if (SDL_GetDisplayForWindow(fresh.get())!=display &&
            !SDL_SetWindowPosition(fresh.get(),SDL_WINDOWPOS_CENTERED_DISPLAY(display),
                                   SDL_WINDOWPOS_CENTERED_DISPLAY(display))) return fail();
        if (!SDL_SetWindowFullscreenMode(fresh.get(),mode ? &savedMode : nullptr) ||
            !SDL_SetWindowFullscreen(fresh.get(),true)) return fail();
    }
    renderer.reset(SDL_CreateRenderer(fresh.get(), SDL_SOFTWARE_RENDERER));
    if (!renderer || (!(flags & SDL_WINDOW_HIDDEN) && !SDL_ShowWindow(fresh.get())) ||
        (mouseGrab && !SDL_SetWindowMouseGrab(fresh.get(),true)) ||
        (keyboardGrab && !SDL_SetWindowKeyboardGrab(fresh.get(),true)) ||
        (relative && !SDL_SetWindowRelativeMouseMode(fresh.get(),true))) return fail();
    *software=renderer.release();
    return fresh.release();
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
