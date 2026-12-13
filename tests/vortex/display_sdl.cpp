#include "vortex/platform/sdl_presentation.h"
#include <SDL3/SDL.h>

#include <cstdio>
#include <exception>
#include <stdexcept>
#include <utility>

namespace {
using namespace vortex::presentation;
void check(bool valid,int line) {
    if (!valid) {
        std::fprintf(stderr,"Display SDL line %d, SDL error %s\n",line,SDL_GetError());
        throw std::runtime_error("Display check failed");
    }
}
#define CHECK(...) check((__VA_ARGS__),__LINE__)

SDL_Renderer* makeRenderer(SDL_Window* window) {
    return SDL_CreateRenderer(window,SDL_SOFTWARE_RENDERER);
}

SDL_Window* makeReplacement(SDL_Window*,SDL_Renderer** software) {
    SDL_Window* next=SDL_CreateWindow("Second display",128,96,0);
    if (!next) return nullptr;
    *software=makeRenderer(next);
    if (*software) return next;
    SDL_DestroyWindow(next);
    return nullptr;
}

void ownership() {
    Display display;
    CHECK(!display.open({nullptr,16,8}) && !display.openSurface(0,8));
    CHECK(display.openSurface(8,4,SDL_PIXELFORMAT_RGBA32));
    auto* surface=display.surface();
    auto* original=display.renderer();
    CHECK(surface && original && !display.window() && SDL_SetRenderDrawColor(original,21,5,8,255));
    CHECK(SDL_RenderClear(original) && SDL_RenderPresent(original));
    Uint8 r,g,b,a;
    CHECK(SDL_ReadSurfacePixel(surface,7,3,&r,&g,&b,&a) && r==21 && g==5 && b==8 && a==255);
    const WindowOptions spec{"Vortex",96,64,SDL_WINDOW_HIDDEN};
    SDL_WindowID attempted=0;
    CHECK(!display.open(spec,[&](SDL_Window* w)->SDL_Renderer* {
        attempted=SDL_GetWindowID(w);
        return nullptr;
    }));
    CHECK(attempted && !SDL_GetWindowFromID(attempted) && display.surface()==surface && display.renderer()==original);
    bool threw=false;
    try {
        display.open(spec,[&](SDL_Window* w)->SDL_Renderer* {
            attempted=SDL_GetWindowID(w);
            throw std::runtime_error("factory failed");
        });
    } catch (const std::runtime_error&) { threw=true; }
    CHECK(threw && !SDL_GetWindowFromID(attempted) && display.surface()==surface);
    CHECK(display.open(spec) && !display.surface());
    const auto id=SDL_GetWindowID(display.window());
    CHECK(id && display.renderer()==SDL_GetRenderer(display.window()));
    Display moved(std::move(display));
    CHECK(!display.window() && !display.renderer() && SDL_GetWindowID(moved.window())==id);
    CHECK(!moved.openSurface(0,8) && SDL_GetWindowID(moved.window())==id);
    CHECK(display.open(spec,makeRenderer));
    const auto previous=SDL_GetWindowID(display.window());
    display=std::move(moved);
    CHECK(!SDL_GetWindowFromID(previous) && !moved.window() && SDL_GetWindowID(display.window())==id);
    display.close();
    display.close();
    CHECK(!SDL_GetWindowFromID(id) && !display.renderer());
}

void exercise(SDL_Window*& window,SDL_Renderer*& renderer) {
    const auto fallback=displayInfo(nullptr,{17,14});
    CHECK(!fallback.drawable.valid() && fallback.desktop.width==17 && fallback.maximum.height==14);
    CHECK(window && renderer && !useDesktopFullscreen(nullptr) && useDesktopFullscreen(window));
    const auto info=displayInfo(window);
    const auto active=displayInfo(window,{},false,DisplayBasis::current);
    CHECK(active.maximum.area()==info.current.area() && active.refreshHz==info.refreshHz);
    CHECK(info.maximum.area()>=info.desktop.area() && info.drawable.width==96 && info.drawable.height==64);
    CHECK(!syncInterval(nullptr) && !changeSync(nullptr,1).accepted());
    CHECK(changeSync(renderer,1).verified() && syncInterval(renderer)==1);
    CHECK(changeSync(renderer,SDL_RENDERER_VSYNC_DISABLED).accepted());
    CHECK(SyncChange{0,false,0}.accepted() && !SyncChange{0,false,0}.verified());
    CHECK(!SyncChange{1,false,1}.accepted() && !SyncChange{1,true,0}.verified());

    CHECK(SDL_SetRenderDrawColor(renderer,4,8,15,16));
    RenderState state(renderer);
    CHECK(logicalCanvas(renderer,24,16));
    FrameTarget target;
    CHECK(target.prepare(renderer,24,16));
    int order=0;
    auto* before=window;
    auto* live=renderer;
    const auto id=SDL_GetWindowID(before);
    auto discard=[&] {
        CHECK(target && SDL_GetRenderer(window)==renderer);
        target.reset();
        ++order;
    };
    auto create=[&](SDL_Window* w) {
        CHECK(order==1 && !target && !state.valid() && !renderer && before==w);
        ++order;
        return makeRenderer(w);
    };
    auto rebind=[&](SDL_Window* w) {
        CHECK(order==3 && !target && w==window && w!=before && SDL_GetWindowFromID(id)==before);
        CHECK(renderer==SDL_GetRenderer(window) && state.valid());
        ++order;
    };
    auto refuse=[](SDL_Window*,SDL_Renderer**)->SDL_Window* {return nullptr;};
    CHECK(replaceRenderer(window,renderer,state,discard,create,rebind,refuse)==RendererChange::rejected);
    CHECK(order==0 && window==before && renderer==live && target && state.valid());

    struct ReleaseFailed {};
    SDL_WindowID attempted = 0;
    const auto interrupt = [&] {
        int count = 0;
        auto** windows = SDL_GetWindows(&count);
        CHECK(windows);
        for (int i = 0; i < count; ++i)
            if (windows[i] != before) attempted = SDL_GetWindowID(windows[i]);
        SDL_free(windows);
        throw ReleaseFailed{};
    };
    try {
        replaceRenderer(window, renderer, state, interrupt, create, rebind, makeReplacement);
        CHECK(false);
    } catch (const ReleaseFailed&) {
        CHECK(attempted && !SDL_GetWindowFromID(attempted));
        CHECK(window == before && renderer == live && target && state.valid());
    }

    CHECK(replaceRenderer(window,renderer,state,discard,create,rebind)==RendererChange::ready);
    CHECK(order==2 && window==before && state.valid() && target.prepare(renderer,24,16));
    CHECK(replaceRenderer(window,renderer,state,discard,create,rebind,makeReplacement)==RendererChange::ready);
    CHECK(order==4 && !SDL_GetWindowFromID(id) && state.restore());
    Uint8 r,g,b,a;
    CHECK(SDL_GetRenderDrawColor(renderer,&r,&g,&b,&a) && r==4 && g==8 && b==15 && a==16);
    RenderState current(renderer);
    CHECK(target.prepare(renderer,30,20));
    auto fail=[](SDL_Window*)->SDL_Renderer* {return nullptr;};
    CHECK(replaceRenderer(window,renderer,current,discard,fail,rebind)==RendererChange::failed);
    CHECK(window && !renderer && !current.valid() && order==5);
    renderer=makeRenderer(window);
    CHECK(renderer);
}
}

int main() {
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER,"dummy",SDL_HINT_OVERRIDE);
    if (!SDL_Init(SDL_INIT_VIDEO)) return 77;
    int status=0;
    try {
        ownership();
        Display display;
        CHECK(display.open({"Vortex display",96,64},makeRenderer));
        auto [window,renderer]=display.handles();
        exercise(window,renderer);
        CHECK(renderer==display.renderer() && window==display.window());
    } catch (const std::exception&) { status=1; }
    SDL_Quit();
    return status;
}
