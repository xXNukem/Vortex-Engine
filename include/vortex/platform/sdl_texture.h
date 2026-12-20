#pragma once
#include "vortex/core/graphics/texture.h"
#include "vortex/platform/sdl_presentation.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <memory>
#include <string>

namespace vortex::presentation {

enum class Backend { Automatic, CPU, GPU };

// Main SDL thread. Renderer outlives each returned view. Pixel inputs are
// immutable and borrowed only until return. Empty mask means opaque.
inline FrameTexture thumbnail(SDL_Renderer* renderer, const Texture& texture,
                              const std::vector<std::uint8_t>& mask, int limit) {
    FrameTexture result;
    if (!renderer || limit < 1 || !validTexture(texture) ||
        (!mask.empty() && mask.size() != texture.pixels.size()))
        return result;

    const bool masked = !mask.empty();
    FrameSurface source;
    if (masked) {
        source.reset(SDL_CreateSurface(texture.width, texture.height, SDL_PIXELFORMAT_RGBA32));
        if (source) {
            for (int y = 0; y < texture.height; ++y) {
                auto* row = static_cast<Uint8*>(source->pixels) + y * source->pitch;
                const auto first = std::size_t(y) * texture.width;
                composeMask(row, texture.pixels.data() + first, mask.data() + first, texture.width);
            }
        }
    } else {
        source.reset(SDL_CreateSurfaceFrom(texture.width, texture.height, SDL_PIXELFORMAT_RGB24,
                                           const_cast<vortex::Rgb*>(texture.pixels.data()),
                                           texture.width * 3));
    }
    const int longest = std::max(texture.width, texture.height);
    FrameSurface small;
    if (source && longest > limit)
        small.reset(SDL_ScaleSurface(source.get(), std::max(1, texture.width * limit / longest),
                                     std::max(1, texture.height * limit / longest),
                                     masked ? SDL_SCALEMODE_NEAREST : SDL_SCALEMODE_LINEAR));
    if (auto* surface = longest > limit ? small.get() : source.get())
        result.reset(SDL_CreateTextureFromSurface(renderer, surface));
    if (result && masked) SDL_SetTextureScaleMode(result.get(), SDL_SCALEMODE_NEAREST);

    return result;
}

inline bool upload(FrameTexture& out, SDL_Renderer* renderer, int width, int height,
                   const std::vector<std::uint32_t>& pixels) {
    if (!renderer || width < 1 || height < 1 || width > 16384 || height > 16384 ||
        pixels.size() != std::size_t(width) * height) {
        out.reset();
        return false;
    }
    if (!out || out->w != width || out->h != height || SDL_GetRendererFromTexture(out.get()) != renderer)
        out = createFrameTexture(renderer, width, height, SDL_PIXELFORMAT_RGBA8888,
                                 SDL_TEXTUREACCESS_STREAMING, SDL_SCALEMODE_NEAREST, std::nullopt);
    if (out && SDL_UpdateTexture(out.get(), nullptr, pixels.data(), width * 4)) return true;
    out.reset();
    return false;
}

// Borrow the device attachment. Release the handle before resizing the
// underlying target, changing renderer or destroying its owner.
inline bool attach(FrameTexture& out, SDL_Renderer* renderer, int w, int h, SDL_GPUTexture* target) {
    const auto matches = [&] {
        return out && SDL_GetRendererFromTexture(out.get()) == renderer && out->w == w && out->h == h &&
               SDL_GetPointerProperty(SDL_GetTextureProperties(out.get()),
                                      SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER, nullptr) == target;
    };
    if (target && matches()) return true;
    out.reset();
    if (!target || !renderer || w <= 0 || h <= 0) return false;
    const auto props = SDL_CreateProperties();
    if (props &&
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, SDL_PIXELFORMAT_RGBA32) &&
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, w) &&
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, h) &&
        SDL_SetPointerProperty(props, SDL_PROP_TEXTURE_CREATE_GPU_TEXTURE_POINTER, target))
        out.reset(SDL_CreateTextureWithProperties(renderer, props));
    SDL_DestroyProperties(props);
    if (matches() && SDL_SetTextureScaleMode(out.get(), SDL_SCALEMODE_NEAREST)) return true;
    out.reset();
    return SDL_SetError("Cannot expose GPU color attachment");
}

// Synchronous on the renderer thread. The two render operations supply
// borrowed targets only. Retire the view before destroying a failed target.
// An explicit GPU request can fall back for display, but never silently.
template <bool WithGpu, class DeviceFrame, class CpuFrame, class Retire>
bool submit(FrameTexture& out, bool& onDevice, std::string& diagnostic, SDL_Renderer* renderer, int width,
            int height, Backend backend, DeviceFrame device, CpuFrame cpu, Retire retire) {
    diagnostic.clear();
    if (!renderer || width < 1 || height < 1 || width > 16384 || height > 16384) {
        out.reset();
        retire();
        onDevice = false;
        return SDL_SetError("Invalid presentation target");
    }
    if (out && (out->w != width || out->h != height)) out.reset();
    if (backend != Backend::CPU) {
        if constexpr (WithGpu) {
            onDevice = true;
            SDL_ClearError();
            if (SDL_FlushRenderer(renderer) && attach(out, renderer, width, height, device())) return true;
            diagnostic = SDL_GetError();
            out.reset();
            retire();
        }
        if (diagnostic.empty() && (WithGpu || backend == Backend::GPU)) diagnostic = "GPU unavailable";
    }
    if (onDevice) out.reset();
    onDevice = false;
    const auto* pixels = cpu();
    if (pixels && upload(out, renderer, width, height, *pixels)) return true;
    out.reset();
    return false;
}
}
