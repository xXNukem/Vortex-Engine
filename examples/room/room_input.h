#pragma once
#include "room.h"
#include <vortex/input/sdl_input.h>

#include <stdexcept>

// Accept a space tap from the real SDL queue, or synthesize the same command
// locally for a headless run without a window.
struct RoomInput {
    explicit RoomInput(SDL_WindowID id=0) : window(id) {}
    SDL_WindowID window;
    vortex::input::ModalKeyboard keys{true};
    vortex::input::ButtonLatch launch;
    vortex::input::ButtonRepeat binding;
    bool accepted{};
    void handle(const SDL_Event& event) {
        using vortex::input::ModalEvent;
        const auto result=keys.handle(event,window);
        if (result==ModalEvent::focusLost) {launch.reset();binding.suspend();}
        else if ((result==ModalEvent::press || result==ModalEvent::release) && event.key.scancode==SDL_SCANCODE_SPACE)
            launch.update(result==ModalEvent::press);
    }
    bool operator()(Order order) {
        if (order!=Order::launch) return true;
        if (!window) {
            SDL_Event tap{};
            tap.type=SDL_EVENT_KEY_DOWN;
            tap.key.scancode=SDL_SCANCODE_SPACE;
            handle(tap);
            if (keys.handle(tap,window)!=vortex::input::ModalEvent::repeat)
                throw std::runtime_error("Duplicate SDL press");
            tap.type=SDL_EVENT_KEY_UP;
            handle(tap);
        }
        accepted=binding.submit(launch.take(),vortex::input::RepeatMode::press,[]{return 0u;});
        return accepted;
    }
};
