#include <vortex/platform/frame_layers.h>
#include <SDL3/SDL.h>
#include <climits>

namespace vortex::presentation {
void FrameLayers::reset() {
    color_.reset();
    overlay_.reset();
    source_ = nullptr;
    renderer_ = nullptr;
    uploaded_ = false;
}
void FrameLayers::resize(int w, int h) {
    if (color_ && (color_->w != w || color_->h != h)) reset();
}
bool FrameLayers::bind(SDL_Renderer* renderer, SDL_GPUTexture* target, int w, int h) {
    if (!renderer || !target || w <= 0 || h <= 0 || w > INT_MAX / 4)
        return SDL_SetError("Invalid layer target");
    if (color_ && renderer_ == renderer && source_ == target && color_->w == w && color_->h == h) return true;
#if defined(SDL_PROP_TEXTURE_CREATE_GPU_TEXTURE_POINTER)
    const auto props = SDL_CreateProperties();
    if (!props) return false;
    FrameTexture color;
    if (SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, SDL_PIXELFORMAT_RGBA32) &&
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, w) &&
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, h) &&
        SDL_SetPointerProperty(props, SDL_PROP_TEXTURE_CREATE_GPU_TEXTURE_POINTER, target))
        color.reset(SDL_CreateTextureWithProperties(renderer, props));
    SDL_DestroyProperties(props);
    if (!color || !SDL_SetTextureScaleMode(color.get(), SDL_SCALEMODE_NEAREST) ||
        !SDL_SetTextureBlendMode(color.get(), SDL_BLENDMODE_NONE))
        return false;
    auto overlay = createFrameTexture(renderer, w, h, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_STREAMING,
                                      SDL_SCALEMODE_NEAREST, SDL_BLENDMODE_BLEND);
    if (!overlay) return false;
    renderer_ = renderer;
    source_ = target;
    color_ = std::move(color);
    overlay_ = std::move(overlay);
    uploaded_ = false;
    return true;
#else
    return SDL_SetError("This SDL version cannot wrap a GPU texture");
#endif
}
bool FrameLayers::upload(const std::vector<std::uint32_t>& pixels) {
    if (!overlay_ || pixels.size() != std::size_t(overlay_->w) * overlay_->h)
        return SDL_SetError("Invalid overlay dimensions");
    uploaded_ = SDL_UpdateTexture(overlay_.get(), nullptr, pixels.data(), overlay_->w * 4);
    return uploaded_;
}
bool FrameLayers::queue(int width, int height, float aspect) const {
    if (!uploaded_ || !color_ || !overlay_) return SDL_SetError("No uploaded overlay");
    return drawFrameTexture(renderer_, color_.get(), width, height, aspect) &&
           drawFrameTexture(renderer_, overlay_.get(), width, height, aspect);
}
}
