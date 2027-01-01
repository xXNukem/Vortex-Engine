#pragma once
#include <vortex/platform/sdl_presentation.h>

namespace vortex::presentation {
// SDL main thread. The renderer and its device must outlive the layers.
// bind borrows a sampled RGBA8 GPU texture from the same device. reset()
// BEFORE replacing or destroying that texture, including renderer resize.
// A failure leaves the object retryable. See tests/vortex/column_target.cpp.
class FrameLayers {
public:
    bool bind(SDL_Renderer*, SDL_GPUTexture*, int width, int height);
    void reset();
    // Invalidate borrowed references before a producer changes its extent.
    void resize(int width, int height);
    // Overlay pixels are straight alpha, packed 0xRRGGBBAA, borrowed for
    // this call. Rebinding the same target preserves its uploaded overlay.
    bool hasOverlay() const { return overlay_ && uploaded_; }
    bool upload(const std::vector<std::uint32_t>& pixels);
    // Queue in back-to-front order. Uses drawFrameTexture aspect semantics.
    bool queue(int width, int height, float aspect) const;

private:
    SDL_Renderer* renderer_{};
    SDL_GPUTexture* source_{};
    FrameTexture color_, overlay_;
    bool uploaded_{};
};

// Track one renderer from initialization through resize. Call on the main
// thread with the default viewport. The callback queues a complete scene
// for the given physical extent; it must tolerate replay without simulation.
// On GPU resize the old backbuffer is presented once here. The application
// still presents the final frame. False propagates SDL or callback failure.
class OutputExtent {
public:
    bool initialize(SDL_Renderer* renderer) { return SDL_GetRenderOutputSize(renderer, &width_, &height_); }
    template <class Queue> bool queue(SDL_Renderer* renderer, Queue draw) {
        int w, h;
        if (!SDL_GetRenderOutputSize(renderer, &w, &h)) return false;
        if (width_ > 0 && height_ > 0 && w > 0 && h > 0 && (w != width_ || h != height_) && isGpu(renderer)) {
            const SDL_Rect old{0, 0, width_, height_};
            if (!SDL_SetRenderViewport(renderer, &old)) return false;
            const auto restore = [renderer](void*) {
                SDL_SetRenderViewport(renderer, nullptr);
            };
            std::unique_ptr<void, decltype(restore)> guard(renderer, restore);
            if (!draw(width_, height_) || !SDL_RenderPresent(renderer)) return false;
            guard.release();
            if (!SDL_SetRenderViewport(renderer, nullptr)) return false;
        }
        if (w > 0 && h > 0) {
            width_ = w;
            height_ = h;
        }
        return draw(w, h);
    }

private:
    static bool isGpu(SDL_Renderer* renderer) {
#ifdef SDL_PROP_RENDERER_GPU_DEVICE_POINTER
        return SDL_GetPointerProperty(SDL_GetRendererProperties(renderer),
                                      SDL_PROP_RENDERER_GPU_DEVICE_POINTER, nullptr) != nullptr;
#else
        (void)renderer;
        return false;
#endif
    }
    int width_{}, height_{};
};
}
