#include "vortex/platform/sdl_presentation.h"
#include <SDL3/SDL.h>
#include <cstdio>

namespace {
bool exercise(SDL_Renderer* renderer) {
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
    if(!SDL_GetRenderDrawBlendMode(renderer,&blend) || blend!=SDL_BLENDMODE_ADD) return false;
    auto tex=createFrameTexture(renderer,2,2);
    Uint32 pixels[]={0xff0000ff,0xff0000ff,0,0x00ff00ff,0x00ff00ff,0};
    SDL_FRect dst{2,0,4,4};
    if(!tex || !SDL_RenderClear(renderer) || !drawFrame(renderer,tex.get(),pixels,12,&dst)) return false;
    auto check=[&](int px,int py,Uint8 red,Uint8 green) {
        SDL_Rect area{px,py,1,1};
        auto* surface=SDL_RenderReadPixels(renderer,&area);
        if(!surface) return false;
        const bool ok=SDL_ReadSurfacePixel(surface,0,0,&r,&g,&b,&a) && r==red && g==green;
        SDL_DestroySurface(surface);
        return ok;
    };
    if(!check(0,0,10,20) || !check(2,0,255,0) || !check(2,3,0,255)) return false;
    Uint32 tight[]={0xff0000ff,0xff0000ff,0x00ff00ff,0x00ff00ff};
    return queueFrameTexture(renderer,tex.get(),tight,2,8,4,1) && check(5,3,0,255) && check(7,3,10,20);
}
}
int main() {
    auto* surface=SDL_CreateSurface(8,4,SDL_PIXELFORMAT_RGBA8888);
    auto* renderer=surface ? SDL_CreateSoftwareRenderer(surface) : nullptr;
    const bool ok=renderer && exercise(renderer);
    if(!ok) std::fprintf(stderr,"%s\n",SDL_GetError());
    SDL_DestroyRenderer(renderer);
    SDL_DestroySurface(surface);
    return ok ? 0 : 1;
}
