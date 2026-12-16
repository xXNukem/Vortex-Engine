#include "room_input.h"
#include "room_view.h"
#include <vortex/core/graphics/color.h>
#include <vortex/core/frame_metrics.h>
#include <vortex/core/graphics/indexed_text.h>
#include <vortex/audio/sdl_player.h>
#include <vortex/platform/sdl_presentation.h>
#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
using namespace vortex;
void require(bool ok,const char* operation) {
    if (!ok) throw std::runtime_error(std::string(operation)+" "+SDL_GetError());
}

// A second host for the same room, using the SDL main queue, software
// presentation and real dummy devices. No original data or hardware needed.
void play(presentation::Display& display,bool vertical) {
    Room room(vertical);
    RoomView observer(room.settings);
    auto* renderer=display.renderer();
    const auto paint = [](int x, int y) -> std::uint32_t { return x == y ? 0xabcdef00u : 0xffffffffu; };
    const auto pattern = presentation::generatedTexture(renderer, 4, 4, paint, SDL_SCALEMODE_NEAREST,
                                                        SDL_BLENDMODE_BLEND);
    require(pattern && pattern->w == 4 && pattern->h == 4, "generated pattern");
    const auto id=SDL_GetWindowID(display.window());
    const auto info=presentation::displayInfo(display.window());
    const CanvasProfile profile{128,80,80,1.6,128};
    const auto canvas=profile.project(1.6,1,info.drawable);
    presentation::RenderState restore(renderer);
    presentation::FrameTarget output;
    require(output.prepareLogical(renderer,canvas.width,canvas.height),"logical target");
    const std::uint8_t mask[]{1,1,1,0,1,0};
    std::array<std::uint32_t,256> colors{};
    colors[1]=0x100b06ff;
    const IndexedMaterial marker{mask,3,2,colors.data(),nullptr,0};
    presentation::GlyphTextures glyphs;
    require(glyphs.load(renderer,&marker,1),"resident glyph");
    GlyphRun label{"++",[](auto,auto){return GlyphMetrics{4};}};

    audio::OutputStream queue;
    audio::ChannelPlayer<2> cues({1,0});
    audio::QueuedSounds<1> sounds;
    std::string error;
    if (!queue.openQueue(16000,1,error) ||
        !cues.open(16000,1,{{{.125f,-.125f},1,{}}},error) ||
        !sounds.load(0,8000,{0,.2f,-.2f,0},1,1,error)) throw std::runtime_error(error);
    const std::array<audio::ChannelCue,2> chord{{{0,0},{1,0}}};

    RoomInput input(id);
    SDL_Event tap{};
    tap.key.windowID=id;
    tap.key.scancode=SDL_SCANCODE_SPACE;
    for (auto type:{SDL_EVENT_KEY_DOWN,SDL_EVENT_KEY_UP}) {
        tap.type=type;
        require(SDL_PushEvent(&tap),"post action");
    }
    FrameMetrics<2> metrics([]() -> std::uint64_t {return SDL_GetTicksNS();},1000000);
    PresentRate rate(1000000);
    WindowCounter updates(.001);
    ActiveIntervals intervals;
    unsigned observed=0;
    unsigned tick=0;
    input::WindowClock clock(id,true,SDL_GetTicksNS());
    const auto status=clock.play({1000000},
        [&]{return tick==18;},
        [&](const SDL_Event& event){input.handle(event);return true;},
        [&](double seconds) {
            if (const auto count=updates.record(intervals.beginFrame(true) ? seconds : 0)) observed+=*count;
            room.advance(tick++,[&](Order order) {
                if (order==Order::tryDoor) require(sounds.play(0),"one-shot");
                if (order==Order::launch) require(cues.cues(chord),"two channels");
                return input(order);
            });
            require(queue.enqueue(&room.pcm,1) && queue.queuedFrames()==tick,"queued PCM");
        },
        [&] {
            metrics.beginFrame();
            const auto& pixels=[&]() -> const auto& {
                FrameMetrics<2>::Scope draw(&metrics,0);
                return observer.draw(room);
            }();
            const bool ok=presentation::presentFrame(renderer,[&] {
                if (!output.queue(&pixels) || !presentation::drawClipped(renderer,{50,2,6,2},[&] {
                    return label.visit(50,2,1,3,[&](auto,float x,float y) {
                        return glyphs.draw(renderer,0,x,y,1,{255,255,255,255});
                    });
                })) return false;
                auto frame=presentation::readFrame(renderer);
                Uint8 r,g,b,a;
                return frame && SDL_ReadSurfacePixel(frame.get(),60,40,&r,&g,&b,&a) &&
                    packOpaqueRgb(r,g,b)==pixels[40*observer.width+60] &&
                    SDL_ReadSurfacePixel(frame.get(),54,2,&r,&g,&b,&a) && packOpaqueRgb(r,g,b)==colors[1];
            },{},[&](bool shown,Uint64 duration) {
                FrameMetrics<2>::addSample(&metrics,1,duration);
                if (shown) rate.recordPresent(SDL_GetTicksNS());
            });
            metrics.finish();
            return ok;
        },
        [&](bool active){if (!active) intervals.suspend();cues.pause(!active);});
    require(observed==tick-1 && rate.value()>0 && metrics.snapshot().fps>0,"frame metrics");
    require(status==input::PumpStatus::ready && input.accepted && room.impacts==1 && queue.resume(),"device script");
    queue.close();
    require(!queue.ready(),"device close");
}

void run() {
    presentation::Display display;
    const auto software=[](SDL_Window* window){return SDL_CreateRenderer(window,"software");};
    require(display.open({"Vortex",RoomView::width,RoomView::height},software),"software renderer");
    play(display,false);
    auto [window,renderer]=display.handles();
    presentation::RenderState previous(renderer);
    const auto change=presentation::replaceRenderer(window,renderer,previous,[]{},software,[](SDL_Window*){});
    require(change==presentation::RendererChange::ready && previous.restore(),"renderer restart");
    play(display,true);
}
}

int main() try {
    require(SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER,"dummy",SDL_HINT_OVERRIDE),"dummy video");
    require(SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER,"dummy",SDL_HINT_OVERRIDE),"dummy audio");
    require(SDL_Init(SDL_INIT_VIDEO),"video");
    run();
    SDL_Quit();
} catch (const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    SDL_Quit();
    return 1;
}
