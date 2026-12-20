#include "vortex/platform/sdl_presentation.h"

#include "vortex/core/graphics/frame_operations.h"
#include "vortex/core/graphics/indexed_material.h"

#include <SDL3/SDL_surface.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace vortex::presentation {

bool Display::valid(WindowOptions options) {
    return (options.title && options.width>0 && options.height>0) ||
        SDL_SetError("Invalid presentation window");
}

bool Display::open(WindowOptions options) {
    if (!valid(options)) return false;
    Display candidate;
    if (!SDL_CreateWindowAndRenderer(options.title,options.width,options.height,options.flags,
                                     &candidate.window_,&candidate.renderer_)) return false;
    swap(candidate);
    return true;
}

bool Display::openSurface(int width,int height,SDL_PixelFormat format) {
    if (width<1 || height<1) return SDL_SetError("Invalid presentation surface");
    Display candidate;
    candidate.surface_=SDL_CreateSurface(width,height,format);
    if (!candidate.surface_) return false;
    candidate.renderer_=SDL_CreateSoftwareRenderer(candidate.surface_);
    if (!candidate.renderer_) return false;
    swap(candidate);
    return true;
}

void Display::close() noexcept {
    if (renderer_) SDL_DestroyRenderer(std::exchange(renderer_,nullptr));
    if (window_) SDL_DestroyWindow(std::exchange(window_,nullptr));
    if (surface_) SDL_DestroySurface(std::exchange(surface_,nullptr));
}

DisplayInfo displayInfo(SDL_Window* window,DisplayExtent fallback,bool enumerate,DisplayBasis basis) {
    DisplayInfo result{fallback,basis==DisplayBasis::desktop ? fallback : DisplayExtent{},{},{}};
    if (!window) return result;
    const auto id=SDL_GetDisplayForWindow(window);
    const auto* desktop=id ? SDL_GetDesktopDisplayMode(id) : nullptr;
    if (!SDL_GetWindowSizeInPixels(window,&result.drawable.width,&result.drawable.height) ||
        !result.drawable.valid()) result.drawable={};
    if (result.drawable.valid()) result.desktop=result.drawable;
    if (desktop) {
        const auto size=DisplayExtent{desktop->w,desktop->h}.physical(desktop->pixel_density);
        if (size.valid()) result.desktop=size;
    }
    if (const auto* current=id ? SDL_GetCurrentDisplayMode(id) : nullptr) {
        result.current=DisplayExtent{current->w,current->h}.physical(current->pixel_density);
        result.refreshHz=current->refresh_rate;
    }
    result.maximum=basis==DisplayBasis::desktop ? result.desktop : result.current;
    if (id && enumerate) {
        int count=0;
        auto** modes=SDL_GetFullscreenDisplayModes(id,&count);
        if (modes) {
            for (int i=0;i<count;++i) {
                const auto* mode=modes[i];
                if (!mode) continue;
                const DisplayExtent extent{mode->w,mode->h};
                const auto size=basis==DisplayBasis::desktop ? extent.physical(double(mode->pixel_density)) :
                                                              extent.physical(mode->pixel_density);
                if (size.area()>result.maximum.area()) result.maximum=size;
            }
            SDL_free(modes);
        }
    }
    return result;
}

bool useDesktopFullscreen(SDL_Window* window) {
    if (!window) return SDL_SetError("Missing presentation window");
    return !SDL_GetWindowFullscreenMode(window) ||
           (SDL_SetWindowFullscreenMode(window,nullptr) && SDL_SetWindowFullscreen(window,true) &&
            SDL_SyncWindow(window));
}
bool logicalCanvas(SDL_Renderer* renderer,int width,int height) {
    return SDL_SetRenderLogicalPresentation(renderer,width,height,SDL_LOGICAL_PRESENTATION_LETTERBOX) &&
           SDL_SetRenderScale(renderer,1,1);
}

std::optional<int> syncInterval(SDL_Renderer* renderer) {
    int value;
    if (renderer && SDL_GetRenderVSync(renderer,&value)) return value;
    return {};
}

SyncChange changeSync(SDL_Renderer* renderer,int interval) {
    const bool applied=SDL_SetRenderVSync(renderer,interval);
    return {interval,applied,syncInterval(renderer)};
}

bool drawDebugText(SDL_Renderer* renderer,const char* text,float x,float y,float scale,SDL_Color ink) {
    if (!text || !std::isfinite(x) || !std::isfinite(y)) return SDL_SetError("Invalid debug text");
    return drawScaled(renderer,scale,scale,[&] {
        return SDL_SetRenderDrawColor(renderer,ink.r,ink.g,ink.b,ink.a) &&
               SDL_RenderDebugText(renderer,x/scale,y/scale,text);
    });
}

RenderState::RenderState(SDL_Renderer* renderer) : RenderState(renderer,BlendState::Ignore) {
    if(!valid()) throw std::runtime_error(SDL_GetError());
}

RenderState::RenderState(SDL_Renderer* renderer,BlendState blend) noexcept
    : renderer_(renderer),blend_(blend) {
    if(!SDL_GetRenderLogicalPresentation(renderer,&width_,&height_,&mode_) ||
       !SDL_GetRenderScale(renderer,&scaleX_,&scaleY_) ||
       !SDL_GetRenderDrawColor(renderer,&red_,&green_,&blue_,&alpha_) ||
       (blend==BlendState::Preserve && !SDL_GetRenderDrawBlendMode(renderer,&blendMode_)))
        renderer_=nullptr;
}

bool RenderState::restore() noexcept {
    if(!renderer_) return false;
    auto* renderer=renderer_;
    renderer_=nullptr;
    const bool logical=SDL_SetRenderLogicalPresentation(renderer,width_,height_,mode_);
    const bool scale=SDL_SetRenderScale(renderer,scaleX_,scaleY_);
    const bool color=SDL_SetRenderDrawColor(renderer,red_,green_,blue_,alpha_);
    const bool blend=blend_==BlendState::Ignore || SDL_SetRenderDrawBlendMode(renderer,blendMode_);
    return logical && scale && color && blend;
}

RenderState::~RenderState() { restore(); }

bool GlyphTextures::load(SDL_Renderer* renderer,const IndexedMaterial* images,std::size_t count) {
    if (!count) { clear();return true; }
    if (!renderer || !images) return SDL_SetError("Invalid glyph bank");
    std::vector<FrameTexture> incoming;
    std::vector<std::uint32_t> pixels;
    incoming.reserve(count);
    for (std::size_t i=0;i<count;++i) {
        const auto& image=images[i];
        if (!image.indices || !image.palette || image.width<=0 || image.height<=0 ||
            image.width>std::numeric_limits<int>::max()/int(sizeof(std::uint32_t)) ||
            std::size_t(image.height)>pixels.max_size()/image.width)
            return SDL_SetError("Invalid glyph image");
        auto texture=createFrameTexture(renderer,image.width,image.height,SDL_PIXELFORMAT_RGBA8888,
                                        SDL_TEXTUREACCESS_STATIC,SDL_SCALEMODE_NEAREST,SDL_BLENDMODE_BLEND);
        if (!texture) return false;
        pixels.resize(std::size_t(image.width)*image.height);
        image.write(pixels.data(),image.width);
        if (!SDL_UpdateTexture(texture.get(),nullptr,pixels.data(),image.width*int(sizeof(std::uint32_t))))
            return false;
        incoming.push_back(std::move(texture));
    }
    textures_=std::move(incoming);
    renderer_=renderer;
    return true;
}

bool GlyphTextures::draw(SDL_Renderer* renderer,std::size_t index,float x,float y,float scale,
                         SDL_Color color,bool inverted) const {
    if (renderer!=renderer_ || index>=textures_.size() || !std::isfinite(x) || !std::isfinite(y) ||
        !(scale>0) || !std::isfinite(scale)) return SDL_SetError("Invalid glyph placement");
    auto* texture=textures_[index].get();
    const SDL_FRect destination{x,y,texture->w*scale,texture->h*scale};
    if (!SDL_SetTextureColorMod(texture,color.r,color.g,color.b) ||
        !SDL_SetTextureAlphaMod(texture,color.a)) return false;
    return inverted ? SDL_RenderTextureRotated(renderer,texture,nullptr,&destination,180.,nullptr,SDL_FLIP_NONE)
                    : SDL_RenderTexture(renderer,texture,nullptr,&destination);
}

FrameTexture surfaceTexture(SDL_Renderer* renderer, FrameSurface surface, int targetWidth,
                            SDL_ScaleMode filter, SDL_BlendMode blend) {
    if (!renderer || !surface || targetWidth <= 0) {
        SDL_SetError("Invalid source surface, target width or renderer");
        return {};
    }
    while (surface->w / 2 >= targetWidth && surface->h >= 2) {
        surface.reset(SDL_ScaleSurface(surface.get(), surface->w / 2, surface->h / 2, filter));
        if (!surface) return {};
    }
    FrameTexture texture(SDL_CreateTextureFromSurface(renderer, surface.get()));
    if (!texture || !SDL_SetTextureScaleMode(texture.get(), filter) ||
        !SDL_SetTextureBlendMode(texture.get(), blend)) return {};
    return texture;
}

FrameTexture generatedTexture(SDL_Renderer* renderer, int width, int height,
                              std::uint32_t (*rgba)(int, int), SDL_ScaleMode filter, SDL_BlendMode blend) {
    std::vector<std::uint32_t> pixels;
    if (!renderer || !rgba || width <= 0 || height <= 0 || width > std::numeric_limits<int>::max() / 4 ||
        std::size_t(height) > pixels.max_size() / width) {
        SDL_SetError("Invalid generated texture");
        return {};
    }
    auto texture = createFrameTexture(renderer, width, height, SDL_PIXELFORMAT_RGBA8888,
                                      SDL_TEXTUREACCESS_STATIC, filter, blend);
    if (!texture) return {};
    pixels.resize(std::size_t(width) * height);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) pixels[std::size_t(y) * width + x] = rgba(x, y);
    if (!SDL_UpdateTexture(texture.get(), nullptr, pixels.data(), 4 * width)) return {};
    return texture;
}

FrameTexture createFrameTexture(SDL_Renderer* renderer,int width,int height,SDL_PixelFormat format,
                                SDL_TextureAccess access,SDL_ScaleMode filter,std::optional<SDL_BlendMode> blend) {
    FrameTexture texture(SDL_CreateTexture(renderer,format,access,width,height));
    if(!texture || !SDL_SetTextureScaleMode(texture.get(),filter) ||
       (blend && !SDL_SetTextureBlendMode(texture.get(),*blend))) return {};
    return texture;
}
bool FrameTarget::prepare(SDL_Renderer* renderer,int width,int height,FrameSource source,
                          std::optional<SDL_BlendMode> blend) {
    if (!renderer || width<=0 || height<=0 || width>std::numeric_limits<int>::max()/4 ||
        std::size_t(width)>std::numeric_limits<std::size_t>::max()/height)
        return SDL_SetError("Invalid frame dimensions or renderer");
    if (texture_ && renderer==renderer_ && texture_->w==width && texture_->h==height &&
        source==source_ && blend==blend_) return true;
    const bool gpu=source==FrameSource::Gpu;
    auto next=createFrameTexture(renderer,width,height,gpu ? SDL_PIXELFORMAT_RGBA32 : SDL_PIXELFORMAT_RGBA8888,
        gpu ? SDL_TEXTUREACCESS_TARGET : source==FrameSource::Static ? SDL_TEXTUREACCESS_STATIC :
        SDL_TEXTUREACCESS_STREAMING,SDL_SCALEMODE_NEAREST,blend);
    if (!next) return false;
    SDL_GPUTexture* target=nullptr;
    if (gpu) {
#ifdef SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER
        target=static_cast<SDL_GPUTexture*>(SDL_GetPointerProperty(
            SDL_GetTextureProperties(next.get()),SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER,nullptr));
#endif
        if (!target) return SDL_SetError("Renderer does not expose a GPU frame target");
    }
    texture_=std::move(next);
    renderer_=renderer;
    gpu_=target;
    source_=source;
    blend_=blend;
    return true;
}
bool FrameTarget::prepareLogical(SDL_Renderer* renderer,int width,int height,std::optional<SDL_BlendMode> blend) {
    return prepare(renderer,width,height,FrameSource::Stream,blend) && logicalCanvas(renderer,width,height);
}
void FrameTarget::reset() {
    texture_.reset();
    gpu_=nullptr;
    renderer_=nullptr;
}
SDL_GPUTexture* FrameTarget::beginGpu() const {
    if (!gpuTexture()) {
        SDL_SetError("Missing GPU frame target");
        return nullptr;
    }
    return SDL_FlushRenderer(renderer_) ? gpu_ : nullptr;
}
bool FrameTarget::accepts(const std::vector<std::uint32_t>* pixels) const {
    return (texture_ && (gpu_ ? !pixels : pixels && pixels->size()==std::size_t(texture_->w)*texture_->h)) ||
           SDL_SetError("Frame source or pixel count mismatch");
}
bool FrameTarget::queue(const std::vector<std::uint32_t>* pixels,int width,int height,float aspect) const {
    if (!accepts(pixels)) return false;
    if (!pixels) return drawFrameTexture(renderer_,texture_.get(),width,height,aspect);
    return queueFrameTexture(renderer_,texture_.get(),pixels->data(),texture_->w,width,height,aspect);
}
FrameSurface readFrame(SDL_Renderer* renderer,SDL_PixelFormat format,SDL_Texture* target) {
    if (!renderer) {
        SDL_SetError("Missing frame renderer");
        return {};
    }
    auto* saved=SDL_GetRenderTarget(renderer);
    const bool change=target && target!=saved;
    if (change && !SDL_SetRenderTarget(renderer,target)) return {};
    FrameSurface raw(SDL_RenderReadPixels(renderer,nullptr));
    if (change && !SDL_SetRenderTarget(renderer,saved)) return {};
    if (!raw || format==SDL_PIXELFORMAT_UNKNOWN || format==raw->format) return raw;
    return FrameSurface(SDL_ConvertSurface(raw.get(),format));
}

bool FrameTarget::save(const char* path,const std::vector<std::uint32_t>* pixels) const {
    FrameSurface rgba;
    if (pixels) {
        rgba.reset(SDL_CreateSurfaceFrom(texture_->w,texture_->h,SDL_PIXELFORMAT_RGBA8888,
            const_cast<std::uint32_t*>(pixels->data()),texture_->w*4));
    } else rgba=readFrame(renderer_,SDL_PIXELFORMAT_RGBA8888,texture_.get());
    return rgba && SDL_SaveBMP(rgba.get(),path);
}
bool FrameTarget::present(const std::vector<std::uint32_t>* pixels,const char* capture,
                          std::optional<SDL_Color> clear) const {
    if (!accepts(pixels) || (capture && !save(capture,pixels))) return false;
    return presentFrame(renderer_,[&]{return queue(pixels);},clear);
}
bool drawFrame(SDL_Renderer* r,SDL_Texture* t,const void* pixels,int pitch,const SDL_FRect* destination) {
    return SDL_UpdateTexture(t,nullptr,pixels,pitch) && SDL_RenderTexture(r,t,nullptr,destination);
}
bool drawFrameTexture(SDL_Renderer* renderer,SDL_Texture* texture,int outputWidth,int outputHeight,float aspect) {
    if (aspect == 0) return SDL_RenderTexture(renderer,texture,nullptr,nullptr);
    const auto frame=centeredFrame(outputWidth,outputHeight,aspect);
    if (frame.width == 0) return SDL_SetError("Invalid presentation viewport");
    // SDL software truncates a fractional extent while hardware rasterizes
    // pixel centres. Publish one integral rectangle to both paths, including
    // fits a single float ULP short of the full output.
    const float w=std::max(1.f,std::round(frame.width));
    const float h=std::max(1.f,std::round(frame.height));
    const SDL_FRect dst{std::floor((outputWidth-w)*.5f),std::floor((outputHeight-h)*.5f),w,h};
    return SDL_RenderTexture(renderer,texture,nullptr,&dst);
}
bool queueFrameTexture(SDL_Renderer* renderer,SDL_Texture* texture,const std::uint32_t* pixels,
                       int width,int outputWidth,int outputHeight,float aspect) {
    if (!pixels || width<=0 || width>std::numeric_limits<int>::max()/int(sizeof(*pixels)))
        return SDL_SetError("Invalid presentation pixels");
    return SDL_UpdateTexture(texture,nullptr,pixels,width*int(sizeof(*pixels))) &&
           drawFrameTexture(renderer,texture,outputWidth,outputHeight,aspect);
}
}
