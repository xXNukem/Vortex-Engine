#include <cmath>
#include "vortex/platform/sdl_presentation.h"
#include <vortex/core/graphics/frame_operations.h>
#include <vortex/core/graphics/indexed_material.h>

#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <utility>
#include <vector>

namespace {
bool textures(SDL_Renderer* renderer) {
    using namespace vortex::presentation;
    const auto paint = [](int x, int y) -> std::uint32_t { return x || y ? 0x123456ffu : 0xabcdef00u; };
    if (generatedTexture(renderer, -1, 3, paint, SDL_SCALEMODE_LINEAR, SDL_BLENDMODE_ADD)) return false;
    auto generated = generatedTexture(renderer, 2, 1, paint, SDL_SCALEMODE_LINEAR, SDL_BLENDMODE_ADD);
    FrameSurface source{SDL_CreateSurface(16, 8, SDL_PIXELFORMAT_RGBA32)};
    auto reduced = surfaceTexture(renderer, std::move(source), 3, SDL_SCALEMODE_LINEAR, SDL_BLENDMODE_ADD);
    SDL_ScaleMode filter{};
    SDL_BlendMode blend{};
    return generated && reduced && generated->w == 2 && generated->h == 1 &&
           reduced->w == 4 && reduced->h == 2 && SDL_GetTextureScaleMode(reduced.get(), &filter) &&
           filter == SDL_SCALEMODE_LINEAR && SDL_GetTextureBlendMode(generated.get(), &blend) &&
           blend == SDL_BLENDMODE_ADD;
}

bool coordinates(SDL_Renderer* renderer) {
    using namespace vortex::presentation;
    const SDL_Rect outer{0,1,3,2},inner{1,1,1,1};
    const auto match=[&](float x,float y,const SDL_Rect* clip) {
        float a,b;
        SDL_Rect rect;
        return SDL_GetRenderScale(renderer,&a,&b) && x==a && y==b &&
            (clip ? SDL_RenderClipEnabled(renderer) && SDL_GetRenderClipRect(renderer,&rect) &&
                    SDL_RectsEqual(&rect,clip) : !SDL_RenderClipEnabled(renderer));
    };
    if (!match(1,1,nullptr) || !SDL_SetRenderScale(renderer,2,1) ||
        drawScaled(renderer,0,1,[]{return true;}) || !match(2,1,nullptr)) return false;
    bool called=false;
    if (!drawClipped(renderer,outer,[&] {
        if (!match(2,1,&outer) || !drawDebugText(renderer,"A",0,1,2,{0,255,255,255})) return false;
        const bool ok=drawScaled(renderer,.5f,2,[&] {
            return drawClipped(renderer,inner,[&] {
                called=match(1,2,&inner);
                return false;
            });
        },ScaleMode::relative);
        if (!called || ok || !match(2,1,&outer)) return false;
        try {
            drawClipped(renderer,inner,[&] {
                return drawScaled(renderer,1,1,[]() -> bool {throw 12;});
            });
        } catch (int value) {
            return value==12 && match(2,1,&outer);
        }
        return false;
    }) || !match(2,1,nullptr)) return false;
    return SDL_SetRenderScale(renderer,1,1);
}

bool glyphs(SDL_Renderer* renderer,SDL_Surface* target) {
    using vortex::presentation::GlyphTextures;
    std::array<std::uint32_t,256> palette{};
    palette[0]=0xff00ffff;
    palette[1]=0xffffffff;
    palette[2]=0x00ff00ff;
    std::uint8_t indices[]{0,1,2,1};
    vortex::IndexedMaterial images[]{{indices,2,2,palette.data(),nullptr,0},{}};
    GlyphTextures bank;
    if (!bank.load(renderer,images,1) || bank.width(0)!=2) return false;
    // Failed replacement, invalid index and invalid scale preserve the bank.
    if (bank.load(renderer,images,2) || bank.size()!=1 ||
        bank.draw(renderer,1,0,0,1,{}) || bank.draw(renderer,0,0,0,0,{})) return false;
    SDL_ClearError();
    palette.fill(0);
    indices[2]=0;
    if (!SDL_SetRenderDrawColor(renderer,7,9,11,255) || !SDL_RenderClear(renderer) ||
        !bank.draw(renderer,0,0,0,2,{217,190,20,255}) ||
        !bank.draw(renderer,0,4,0,1,{255,255,255,255},true) ||
        !bank.draw(renderer,0,6,0,1,{255,255,255,0}) || !SDL_FlushRenderer(renderer)) return false;
    const auto sample=[&](int x,int y,int red,int green,int blue) {
        Uint8 r,g,b,a;
        return SDL_ReadSurfacePixel(target,x,y,&r,&g,&b,&a) && r==red && g==green && b==blue;
    };
    return sample(1,1,7,9,11) && sample(2,1,217,190,20) && sample(1,2,0,190,0) &&
           sample(4,0,255,255,255) && sample(5,0,0,255,0) && sample(5,1,7,9,11) &&
           sample(7,1,7,9,11) && bank.load(renderer,nullptr,0) && bank.size()==0;
}

bool readback(SDL_Renderer* renderer) {
    using namespace vortex::presentation;
    auto first=createFrameTexture(renderer,5,3,SDL_PIXELFORMAT_RGBA32,SDL_TEXTUREACCESS_TARGET);
    auto second=createFrameTexture(renderer,2,4,SDL_PIXELFORMAT_RGBA32,SDL_TEXTUREACCESS_TARGET);
    auto stream=createFrameTexture(renderer,8,4);
    if (!first || !second || !stream || readFrame(nullptr) || !SDL_SetRenderTarget(renderer,first.get()) ||
        !SDL_SetRenderDrawColor(renderer,7,9,11,255) || !SDL_RenderClear(renderer) ||
        !SDL_SetRenderTarget(renderer,second.get()) || !SDL_SetRenderDrawColor(renderer,23,17,5,255) ||
        !SDL_RenderClear(renderer)) return false;
    auto rgba=readFrame(renderer,SDL_PIXELFORMAT_RGBA8888,first.get());
    auto current=readFrame(renderer);
    if (SDL_GetRenderTarget(renderer)!=second.get() || !rgba || rgba->format!=SDL_PIXELFORMAT_RGBA8888 ||
        rgba->w!=5 || rgba->h!=3 || !current || current->w!=2 || current->h!=4 ||
        current->format!=SDL_PIXELFORMAT_RGBA32 || !readFrame(renderer,SDL_PIXELFORMAT_UNKNOWN) ||
        readFrame(renderer,SDL_PIXELFORMAT_RGBA32,stream.get()) || SDL_GetRenderTarget(renderer)!=second.get() ||
        !SDL_SetRenderTarget(renderer,nullptr)) return false;
    first.reset();second.reset();
    Uint8 r,g,b,a;
    return SDL_ReadSurfacePixel(rgba.get(),4,2,&r,&g,&b,&a) && r==7 && g==9 && b==11 && a==255 &&
        SDL_ReadSurfacePixel(current.get(),1,3,&r,&g,&b,&a) && r==23 && g==17 && b==5 && a==255;
}

bool restoreRenderState(SDL_Renderer* renderer) {
    using namespace vortex::presentation;
    if(!SDL_SetRenderDrawColor(renderer,10,20,30,40) ||
       !SDL_SetRenderScale(renderer,2,3)) return false;
    {
        RenderState guard(renderer);
        if(!SDL_SetRenderLogicalPresentation(renderer,4,4,SDL_LOGICAL_PRESENTATION_LETTERBOX) ||
           !SDL_SetRenderScale(renderer,1,1) || !SDL_SetRenderDrawColor(renderer,0,0,0,255)) return false;
    }
    Uint8 r,g,b,a;
    float x,y;
    int w,h;
    SDL_RendererLogicalPresentation mode;
    if(!SDL_GetRenderDrawColor(renderer,&r,&g,&b,&a) || r!=10 || g!=20 || b!=30 || a!=40 ||
       !SDL_GetRenderScale(renderer,&x,&y) || x!=2 || y!=3 ||
       !SDL_GetRenderLogicalPresentation(renderer,&w,&h,&mode) || mode!=SDL_LOGICAL_PRESENTATION_DISABLED ||
       !SDL_SetRenderScale(renderer,1,1)) return false;
    if(!SDL_SetRenderDrawBlendMode(renderer,SDL_BLENDMODE_ADD)) return false;
    {
        RenderState state(renderer,BlendState::Preserve);
        if(!state.valid() || !SDL_SetRenderDrawBlendMode(renderer,SDL_BLENDMODE_NONE)) return false;
    }
    SDL_BlendMode blend;
    return SDL_GetRenderDrawBlendMode(renderer, &blend) && blend == SDL_BLENDMODE_ADD;
}

bool drawFrames(SDL_Renderer* renderer) {
    using namespace vortex::presentation;
    auto tex=createFrameTexture(renderer,2,2);
    Uint32 pixels[]={0xff0000ff,0xff0000ff,0,0x00ff00ff,0x00ff00ff,0};
    SDL_FRect dst{2,0,4,4};
    if(!tex || !SDL_RenderClear(renderer) || !drawFrame(renderer,tex.get(),pixels,12,&dst)) return false;
    auto check=[&](int px,int py,Uint8 red,Uint8 green) {
        SDL_Rect area{px,py,1,1};
        FrameSurface surface{SDL_RenderReadPixels(renderer, &area)};
        Uint8 r, g, b, a;
        return surface && SDL_ReadSurfacePixel(surface.get(), 0, 0, &r, &g, &b, &a) &&
               r == red && g == green;
    };
    if(!check(0,0,10,20) || !check(2,0,255,0) || !check(2,3,0,255)) return false;
    Uint32 tight[]={0xff0000ff,0xff0000ff,0x00ff00ff,0x00ff00ff};
    if (!queueFrameTexture(renderer,tex.get(),tight,2,8,4,1) || !check(5,3,0,255) || !check(7,3,10,20))
        return false;
    // The second draw uses the same resident texture without another upload.
    tight[0]=0;
    if (!SDL_RenderClear(renderer) || !drawFrameTexture(renderer,tex.get(),8,4,1) ||
        !check(1,0,10,20) || !check(2,0,255,0) || !check(5,3,0,255) || !check(6,3,10,20)) return false;
    if (!drawFrameTexture(renderer,tex.get(),0,0,0) || !check(0,0,255,0) || !check(7,3,0,255)) return false;
    // A fit one float ULP short used to lose the last scanline in software.
    if (!SDL_RenderClear(renderer) ||
        !drawFrameTexture(renderer,tex.get(),8,4,std::nextafter(2.f,3.f)) ||
        !check(7,3,0,255) || !check(7,1,255,0)) return false;
    FrameTarget output;
    if (output.beginGpu() || output.queue() || output.prepare(renderer,0,1) ||
        !output.prepare(renderer,2,2)) return false;
    auto* held=output.texture();
    std::vector<std::uint32_t> image{0xff0000ff,0xff0000ff,0x00ff00ff,0x00ff00ff};
    const std::vector<std::uint32_t> partial(3);
    if (!output.prepare(renderer,2,2) || held!=output.texture() || output.queue() ||
        output.queue(&partial) || output.prepare(renderer,-1,4) ||
        output.prepare(renderer,8,2,FrameSource::Gpu) || output.texture()!=held ||
        !output.queue(&image,8,4,1) || !check(3,3,0,255)) return false;
    if (!output.prepare(renderer,4,1,FrameSource::Static,std::nullopt) ||
        output.texture()==held || output.beginGpu() || !output.present(&image) ||
        !check(2,2,255,0) || !check(6,1,0,255)) return false;
    {
        RenderState state(renderer);
        if (!output.prepareLogical(renderer,2,2) || !output.present(&image)) return false;
        int recordings=0,submissions=0;
        const auto observe=[&](bool ok,Uint64) { submissions+=ok ? 1 : -1; };
        if (presentFrame(renderer,[&]{++recordings;return false;},{},observe) ||
            recordings!=1 || submissions!=0 ||
            !presentFrame(renderer,[&]{++recordings;return output.queue(&image);}) ||
            recordings!=2 || submissions!=0 ||
            !presentFrame(renderer,[]{return true;},SDL_Color{12,34,56,255},observe) ||
            submissions!=1 || !check(4,2,12,34)) return false;
    }
    output.reset();
    if (output || output.gpuTexture() || output.present(&image)) return false;
    const auto portrait=vortex::centeredFrame(81,107,2);
    const auto wide=vortex::centeredFrame(101,60,4,3);
    return portrait.x==0 && portrait.y==33.25f && portrait.height==40.5f &&
           wide.x==10.5f && wide.y==0 && wide.width==80 && wide.height==60 &&
           vortex::centeredFrame(1,0,1).width == 0 && !drawFrameTexture(renderer,tex.get(),8,4,-1);
}
}
int main() {
    vortex::presentation::Display display;
    const bool ready = display.openSurface(8, 4, SDL_PIXELFORMAT_RGBA8888);
    auto* renderer = display.renderer();
    const bool ok = ready && textures(renderer) && coordinates(renderer) && glyphs(renderer, display.surface()) &&
                    readback(renderer) && restoreRenderState(renderer) && drawFrames(renderer);
    if (!ok) std::fprintf(stderr, "%s\n", SDL_GetError());
    return ok ? 0 : 1;
}
