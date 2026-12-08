#pragma once

#include <SDL3/SDL_render.h>
#include <memory>
#include <optional>
#include <cstdint>

namespace vortex::presentation {
#ifdef SDL_PLATFORM_MACOS
void setMetalDrawableCount(SDL_Renderer*,unsigned count);
#endif

struct TextureDeleter { void operator()(SDL_Texture* p) const { SDL_DestroyTexture(p); } };
using FrameTexture=std::unique_ptr<SDL_Texture,TextureDeleter>;
// Caller owns texture and renderer, and presents after drawing. Main thread only.
// Omit blend to preserve SDL's default for the format.
FrameTexture createFrameTexture(SDL_Renderer*,int width,int height,
    SDL_PixelFormat format=SDL_PIXELFORMAT_RGBA8888, SDL_TextureAccess access=SDL_TEXTUREACCESS_STREAMING,
    SDL_ScaleMode filter=SDL_SCALEMODE_NEAREST,std::optional<SDL_BlendMode> blend=SDL_BLENDMODE_NONE);
// Upload a complete framebuffer with byte pitch, then draw into destination
// (null fills the viewport). Returns false with the SDL error on failure.
bool drawFrame(SDL_Renderer*,SDL_Texture*,const void* pixels,int pitch,const SDL_FRect* destination=nullptr);
bool queueFrameTexture(SDL_Renderer*, SDL_Texture*,const std::uint32_t* pixels,int width,
                       int outputWidth,int outputHeight,float aspect);
// Saves logical presentation, scale and draw color. The borrowed renderer outlives the guard.
enum class BlendState { Ignore, Preserve };
class RenderState {
public:
    explicit RenderState(SDL_Renderer* renderer);

    // Checked capture for callers that report SDL errors without exceptions.
    RenderState(SDL_Renderer* renderer, BlendState blend) noexcept;
    bool valid() const { return renderer_!=nullptr; }
    // Restore once. Rebind only when replacing a renderer on the same thread.
    bool restore() noexcept;
    void rebind(SDL_Renderer* replacement) noexcept { renderer_=replacement; }

    RenderState(const RenderState&) = delete;
    RenderState& operator=(const RenderState&) = delete;

    ~RenderState();

private:
    SDL_Renderer* renderer_;
    BlendState blend_;
    SDL_BlendMode blendMode_{};
    int width_ = 0;
    int height_ = 0;
    float scaleX_ = 1;
    float scaleY_ = 1;
    SDL_RendererLogicalPresentation mode_ = SDL_LOGICAL_PRESENTATION_DISABLED;
    Uint8 red_ = 0;
    Uint8 green_ = 0;
    Uint8 blue_ = 0;
    Uint8 alpha_ = 255;
};

} // namespace vortex::presentation
