#pragma once
#include "vortex/platform/sdl_texture.h"
#include "vortex/render/first_person/scene.h"
#include "vortex/gpu/perspective.h"
#include "vortex/gpu/presenter.h"
#include <tuple>
#include <type_traits>
#include <optional>

namespace vortex::presentation {
// One instance per view, main thread. The caller owns the renderer and
// presents the texture. A failed GPU request is retried on the next draw.
// The false specialization has no GPU linkage. Inspect metalOrGpu for fallback.
template <bool WithGpu = false> struct PerspectiveView : perspective::Scene {
private:
    struct NoDevice {};
    std::conditional_t<WithGpu, std::unique_ptr<gpu::Perspective>, NoDevice> gpu_;
    perspective::Frame cpu_;
    SDL_Renderer* owner_{};
    using RenderKey = std::tuple<double, double, double, double, double, double, double, double, double,
                                 double, double, std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t,
                                 std::uint32_t, std::uint32_t, Backend, std::uint64_t>;
    std::optional<RenderKey> rendered_;

public:
    std::string error;
    bool metalOrGpu = false;
    FrameTexture texture;
    void release() {
        rendered_.reset();
        texture.reset();
        if constexpr (WithGpu) gpu_.reset();
        owner_ = nullptr;
        metalOrGpu = false;
        error.clear();
    }
    bool draw(const perspective::Camera& view, Tint tint, SDL_Renderer* renderer, Backend backend) {
        if (owner_ != renderer) release();
        owner_ = renderer;
        if (!renderer ||
            !(view.width >= 1 && view.width <= 16384 && view.height >= 1 && view.height <= 16384) ||
            int(view.width) != view.width || int(view.height) != view.height) {
            release();
            return false;
        }
        const int w = int(view.width), h = int(view.height);
        if (lit) tint.lighting = &illumination.map();
        const RenderKey key{view.width,     view.height,    view.focal,
                            view.eye.x,     view.eye.y,     view.eye.z,
                            view.forward.x, view.forward.y, view.forward.z,
                            view.right.x,   view.right.y,   geometry,
                            motion,         images,         tint.lighting ? tint.lighting->revision : 0,
                            tint.hover,     tint.selected,  backend, atlas.selectionRevision};
        if (rendered_ == key && texture && error.empty()) return true;
        rendered_.reset();
        const auto device = [&]() -> SDL_GPUTexture* {
            if constexpr (WithGpu) {
                if (auto* handle = gpu::presenterDevice(renderer)) {
                    if (!gpu_) gpu_ = std::make_unique<gpu::Perspective>(handle);
                    if (gpu_->render(view, atlas, images, fixed, geometry, actors, motion, tint))
                        return gpu_->target();
                }
            }
            return nullptr;
        };
        const auto cpu = [&] {
            if (!workers_) workers_ = std::make_unique<first_person::RenderWorkers>();
            return cpu_.render(view, atlas, fixed, actors, tint, workers_.get()) ? &cpu_.rgba : nullptr;
        };
        if (!submit<WithGpu>(texture, metalOrGpu, error, renderer, w, h, backend, device, cpu, [&] {
                if constexpr (WithGpu) gpu_.reset();
            }))
            return false;
        rendered_ = key;
        return true;
    }
};
}
