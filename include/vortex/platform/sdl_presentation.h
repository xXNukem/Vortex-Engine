#pragma once

#include "vortex/core/graphics/display_layout.h"

#include <SDL3/SDL_render.h>
#include <SDL3/SDL_timer.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

struct SDL_GPUTexture;
namespace vortex { struct IndexedMaterial; }

namespace vortex::presentation {
#ifdef SDL_PLATFORM_MACOS
void setMetalDrawableCount(SDL_Renderer*,unsigned count);
#endif

// Read physical pixel sizes on the SDL main thread. Desktop falls back
// to the drawable, then fallback. Current and refreshHz are zero if unknown.
// Maximum starts with the selected mode and visits fullscreen modes in
// order of enumeration, keeping the first largest area. Desktop uses double
// precision for mode density, current keeps SDL's native float arithmetic.
struct DisplayInfo {
    DisplayExtent desktop,maximum,drawable,current;
    float refreshHz{};
};
enum class DisplayBasis { desktop,current };
DisplayInfo displayInfo(SDL_Window*,DisplayExtent fallback={},bool enumerate=true,
                        DisplayBasis basis=DisplayBasis::desktop);
// Return an exclusive window to desktop fullscreen, leaving other windows
// unchanged. Returns false on SDL failure, with the error available to caller.
bool useDesktopFullscreen(SDL_Window* window);
bool logicalCanvas(SDL_Renderer*,int width,int height);

// Optional owner for a window/renderer pair or an offscreen software view.
// Window sizes are logical units. Surface sizes are physical pixels. SDL
// initialization and driver hints belong to the application. Use only on
// the SDL main thread and destroy before SDL_Quit. Release dependent frame
// targets, scenes and input before closing or replacing their display.
//
// Opening is transactional. A failed factory or SDL call releases the
// candidate and preserves the previous display. SDL errors return false,
// factory exceptions propagate. A custom factory borrows the new window,
// returning its newly owned renderer or null. handles() borrows references
// to the current pair for replaceRenderer and compatible rebinding APIs.
// Never assign unrelated handles or release the borrowed resources manually.
// See display_sdl.cpp and examples/room/devices.cpp.
struct WindowOptions {
    const char* title;
    int width,height;
    SDL_WindowFlags flags{};
};
class Display {
public:
    Display()=default;
    Display(const Display&)=delete;
    Display& operator=(const Display&)=delete;
    Display(Display&& other) noexcept { swap(other); }
    Display& operator=(Display&& other) noexcept {
        if (&other!=this) { close();swap(other); }
        return *this;
    }
    ~Display() { close(); }

    bool open(WindowOptions options);
    template<class Factory>
    bool open(WindowOptions options,Factory create) {
        if (!valid(options)) return false;
        Display candidate;
        candidate.window_=SDL_CreateWindow(options.title,options.width,options.height,options.flags);
        if (!candidate.window_) return false;
        candidate.renderer_=create(candidate.window_);
        if (!candidate.renderer_) return false;
        swap(candidate);
        return true;
    }
    bool openSurface(int width,int height,SDL_PixelFormat format=SDL_PIXELFORMAT_RGBA8888);
    void close() noexcept;
    SDL_Window* window() const { return window_; }
    SDL_Renderer* renderer() const { return renderer_; }
    SDL_Surface* surface() const { return surface_; }
    struct Handles { SDL_Window*& window; SDL_Renderer*& renderer; };
    Handles handles() { return {window_,renderer_}; }
private:
    static bool valid(WindowOptions);
    void swap(Display& other) noexcept {
        std::swap(window_,other.window_);
        std::swap(renderer_,other.renderer_);
        std::swap(surface_,other.surface_);
    }
    SDL_Window* window_{};
    SDL_Renderer* renderer_{};
    SDL_Surface* surface_{};
};

struct SurfaceDeleter { void operator()(SDL_Surface* p) const { SDL_DestroySurface(p); } };
using FrameSurface=std::unique_ptr<SDL_Surface,SurfaceDeleter>;
// Synchronous read of the current view, or of a borrowed target texture.
// The view in effect before the call is restored even if the read fails.
// The default output has RGBA bytes, UNKNOWN keeps the native format.
// The caller owns the returned copy. Main thread only. A null result
// indicates an SDL error, including a failed attempt to restore the view.
FrameSurface readFrame(SDL_Renderer*,SDL_PixelFormat format=SDL_PIXELFORMAT_RGBA32,SDL_Texture* target=nullptr);

struct TextureDeleter { void operator()(SDL_Texture* p) const { SDL_DestroyTexture(p); } };
using FrameTexture=std::unique_ptr<SDL_Texture,TextureDeleter>;
// Main thread. Borrow renderer and pixel generator during creation. Consume
// the supplied surface, halving while its width remains at least twice the
// requested width. Null results preserve SDL errors. Release before renderer.
// See vortex_presentation_sdl.
FrameTexture surfaceTexture(SDL_Renderer*, FrameSurface, int targetWidth, SDL_ScaleMode, SDL_BlendMode);
FrameTexture generatedTexture(SDL_Renderer*, int width, int height, std::uint32_t (*rgba)(int, int),
                              SDL_ScaleMode, SDL_BlendMode);

// Caller owns texture and renderer, and presents after drawing. Main thread only.
// Omit blend to preserve SDL's default for the format.
FrameTexture createFrameTexture(SDL_Renderer*,int width,int height,
    SDL_PixelFormat format=SDL_PIXELFORMAT_RGBA8888, SDL_TextureAccess access=SDL_TEXTUREACCESS_STREAMING,
    SDL_ScaleMode filter=SDL_SCALEMODE_NEAREST,std::optional<SDL_BlendMode> blend=SDL_BLENDMODE_NONE);
// Upload a complete framebuffer with byte pitch, then draw into destination
// (null fills the viewport). Returns false with the SDL error on failure.
bool drawFrame(SDL_Renderer*,SDL_Texture*,const void* pixels,int pitch,const SDL_FRect* destination=nullptr);
// Draw a resident texture into a centred viewport of the given aspect.
// Round the extent to whole pixels. An odd spare pixel goes right or below.
// Zero aspect fills the current viewport. This function never uploads data.
// Both functions borrow renderer and texture on the SDL main thread. The
// queued variant uploads tightly packed RGBA once. Present after return.
bool drawFrameTexture(SDL_Renderer*,SDL_Texture*,int outputWidth,int outputHeight,float aspect);
bool queueFrameTexture(SDL_Renderer*, SDL_Texture*,const std::uint32_t* pixels,int width,
                       int outputWidth,int outputHeight,float aspect);

// Clear, record an application-selected view, then present once on success.
// A missing clear colour preserves the renderer's current colour. This does
// not change logical size or restore state. Use RenderState for a modal view.
// An optional observer receives (success, duration in ns) synchronously
// after each attempted present. Failed clear or recording skips both calls.
// Without an observer no clock is read.
template<class Record,class Observe=std::nullptr_t>
bool presentFrame(SDL_Renderer* renderer,Record record,
                  std::optional<SDL_Color> clear=SDL_Color{0,0,0,255},Observe observe=nullptr) {
    if ((clear && !SDL_SetRenderDrawColor(renderer,clear->r,clear->g,clear->b,clear->a)) ||
        !SDL_RenderClear(renderer) || !record()) return false;
    if constexpr (std::is_same_v<Observe,std::nullptr_t>) return SDL_RenderPresent(renderer);
    else {
        const auto start=SDL_GetTicksNS();
        const bool ok=SDL_RenderPresent(renderer);
        observe(ok,SDL_GetTicksNS()-start);
        return ok;
    }
}

// Main-thread, renderer-local RGBA frame. Stream and Static receive tightly
// packed 0xRRGGBBAA words. Gpu exposes a borrowed RGBA8 target on a mixed SDL
// renderer. The owner must reset or destroy the frame before the renderer.
// Matching prepare() calls retain the texture. A resize or source change
// publishes a replacement only after complete setup. On failure SDL_GetError
// describes the error and the previous texture remains available for retry.
enum class FrameSource { Stream, Static, Gpu };
class FrameTarget {
public:
    bool prepare(SDL_Renderer*,int width,int height,FrameSource source=FrameSource::Stream,
                 std::optional<SDL_BlendMode> blend=SDL_BLENDMODE_NONE);
    // Set logical coordinates and unit scale for a letterboxed movie or modal
    // view. Preserve SDL's default texture blend unless supplied explicitly.
    // The caller's RenderState guard restores renderer state, even on failure.
    bool prepareLogical(SDL_Renderer*,int width,int height,std::optional<SDL_BlendMode> blend={});
    void reset();
    SDL_Texture* texture() const { return texture_.get(); }
    explicit operator bool() const { return texture_!=nullptr; }
    // Flush preceding renderer work once before writing any GPU frames on
    // this renderer. A related target can then be borrowed with gpuTexture().
    SDL_GPUTexture* beginGpu() const;
    SDL_GPUTexture* gpuTexture() const { return texture_ ? gpu_ : nullptr; }

    // Queue one upload and draw, or draw an already submitted GPU image with
    // no upload. Supply null pixels exactly for Gpu. Output dimensions are
    // required for a nonzero display aspect. present() also optionally saves
    // the original frame as a BMP, clears, draws and presents once.
    bool queue(const std::vector<std::uint32_t>* pixels=nullptr,int outputWidth=0,
               int outputHeight=0,float aspect=0) const;
    bool present(const std::vector<std::uint32_t>* pixels=nullptr,const char* capture=nullptr,
                 std::optional<SDL_Color> clear=SDL_Color{0,0,0,255}) const;
private:
    bool accepts(const std::vector<std::uint32_t>*) const;
    bool save(const char*,const std::vector<std::uint32_t>*) const;
    FrameTexture texture_;
    SDL_Renderer* renderer_{};
    SDL_GPUTexture* gpu_{};
    FrameSource source_{};
    std::optional<SDL_BlendMode> blend_;
};

// Temporary render coordinates for a synchronous draw on the renderer
// thread. Restore precisely the previous transform on completion, failure
// or exception. Color, blend and other application state remain untouched.
// A clip replaces the previous rectangle in current logical coordinates.
// The callback may nest clips and scales, and must keep the renderer alive.
enum class ScaleMode { absolute,relative };

template<class Draw>
bool drawScaled(SDL_Renderer* renderer,float x,float y,Draw draw,ScaleMode mode=ScaleMode::absolute) {
    float sx,sy;
    if (!SDL_GetRenderScale(renderer,&sx,&sy)) return false;
    if (mode==ScaleMode::relative) { x*=sx; y*=sy; }
    if (!std::isfinite(x) || !std::isfinite(y) || x<=0 || y<=0) return SDL_SetError("Invalid drawing scale");
    if (!SDL_SetRenderScale(renderer,x,y)) return false;
    bool ok;
    try { ok=draw(); }
    catch (...) { SDL_SetRenderScale(renderer,sx,sy);throw; }
    return SDL_SetRenderScale(renderer,sx,sy) && ok;
}

template<class Draw>
bool drawClipped(SDL_Renderer* renderer,const SDL_Rect& clip,Draw draw) {
    SDL_Rect bounds;
    const bool enabled=SDL_RenderClipEnabled(renderer);
    if (enabled && !SDL_GetRenderClipRect(renderer,&bounds)) return false;
    if (!SDL_SetRenderClipRect(renderer,&clip)) return false;
    const auto restore=[&]{return SDL_SetRenderClipRect(renderer,enabled ? &bounds : nullptr);};
    bool ok;
    try { ok=draw(); }
    catch (...) { restore();throw; }
    return restore() && ok;
}

// ASCII fallback. Position is in unscaled logical units. Use the same
// per-draw scale for arbitrary text and a single missing glyph.
bool drawDebugText(SDL_Renderer*,const char* text,float x,float y,float scale,SDL_Color ink);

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

// SDL main thread. A replacement factory must create both new handles or
// return null without consuming the old window. Rejection leaves all existing
// handles and the guard intact. Release application textures before destroying
// their renderer. Rebind input to a fresh window before retiring its predecessor.
// For same-window recreation SDL requires destruction first. A failed create
// leaves the window live, the renderer null and the state guard disarmed.
// All callbacks are synchronous. If release throws, discard the new pair
// and propagate the exception. The caller continues to own the current pair.
using WindowFactory=SDL_Window* (*)(SDL_Window*,SDL_Renderer**);
enum class RendererChange { rejected, failed, ready };
template<class Release,class Create,class Rebind>
RendererChange replaceRenderer(SDL_Window*& window,SDL_Renderer*& renderer,RenderState& state,
                               Release release,Create create,Rebind rebind,WindowFactory factory=nullptr) {
    if (!window || !renderer || !state.valid()) {
        SDL_SetError("Missing renderer, window or saved state");
        return RendererChange::rejected;
    }
    SDL_Renderer* software=nullptr;
    using Window=std::unique_ptr<SDL_Window,decltype(&SDL_DestroyWindow)>;
    Window next(factory ? factory(window,&software) : nullptr,SDL_DestroyWindow);
    if (factory && (!next || !software)) return RendererChange::rejected;
    // On a failed release the renderer must retire before its candidate window.
    std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)> candidate(software, SDL_DestroyRenderer);
    release();
    state.rebind(nullptr);
    SDL_DestroyRenderer(renderer);
    renderer=nullptr;
    if (next) {
        Window retired(window,SDL_DestroyWindow);
        window=next.release();
        renderer=candidate.release();
        state.rebind(renderer);
        rebind(window);
    } else {
        renderer=create(window);
        state.rebind(renderer);
    }
    return renderer ? RendererChange::ready : RendererChange::failed;
}

// Always read back after a change. Interactive changes can require a verified
// interval. Restoring a saved preference may accept a driver that is already
// unsynchronised but cannot set that interval. Null or unqueryable renderers
// have no reported interval. SDL owns the renderer, used on its main thread.
struct SyncChange {
    int requested;
    bool applied;
    std::optional<int> interval;
    bool verified() const { return applied && interval==requested; }
    bool accepted() const {
        return applied || (requested==SDL_RENDERER_VSYNC_DISABLED && interval==requested);
    }
};
std::optional<int> syncInterval(SDL_Renderer*);
SyncChange changeSync(SDL_Renderer*,int interval);

// Renderer-local, nearest-filtered glyphs. The SDL main thread owns the
// textures and must release them before destroying their renderer. Loading
// borrows the indexed materials for the call only, uploads each once, and
// commits the whole set on success. A zero count clears the set. SDL errors
// return false, allocation errors propagate. Either permits a later retry.
// Coverage: tests/vortex/presentation_sdl.cpp.
class GlyphTextures {
public:
    bool load(SDL_Renderer*,const IndexedMaterial* images,std::size_t count);
    void clear() { textures_.clear();renderer_=nullptr; }
    std::size_t size() const { return textures_.size(); }
    int width(std::size_t index) const { return textures_.at(index)->w; }
    // Top-left destination and positive scale in renderer logical units.
    // Color modulates RGBA. Inversion rotates 180 degrees about the center.
    bool draw(SDL_Renderer*,std::size_t index,float x,float y,float scale,SDL_Color color,
              bool inverted=false) const;
private:
    SDL_Renderer* renderer_{};
    std::vector<FrameTexture> textures_;
};

} // namespace vortex::presentation
