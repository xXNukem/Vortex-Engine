#pragma once

#include <SDL3/SDL_events.h>
#include "vortex/core/rational_time.h"
#include <SDL3/SDL_scancode.h>
#include <SDL3/SDL_video.h>
#include <array>
#include <initializer_list>
#include <vector>


namespace vortex::input {

// A window-filtered sampled clock. The application supplies event timestamps
// in the same units as sample() and applies its own focus policy synchronously.
class WindowClock : public ActiveClock {
public:
    WindowClock(SDL_WindowID window,bool active,std::uint64_t now) : ActiveClock(active,now),window_(window) {}
    template<class Changed>
    void handle(const SDL_Event& event,std::uint64_t now,Changed changed) {
        if ((event.type!=SDL_EVENT_WINDOW_FOCUS_GAINED && event.type!=SDL_EVENT_WINDOW_FOCUS_LOST) ||
            event.window.windowID!=window_) return;
        const bool gained=event.type==SDL_EVENT_WINDOW_FOCUS_GAINED;
        focus(gained,now);
        changed(gained);
    }
private:
    SDL_WindowID window_;
};

// Main-thread modal keyboard state independent of capture. Forward only events
// for the host window. Losing focus discards all held keys. Repeats update the
// held state but never produce a press transition.
class ModalKeyboard {
public:
    explicit ModalKeyboard(bool focused) : focused_(focused) {}
    bool focused() const { return focused_; }
    void clear() { held_.fill(false); }
    void focus(bool active) { focused_=active; if(!active) clear(); }
    bool update(SDL_Scancode key,bool down,bool repeat) {
        if(key<=SDL_SCANCODE_UNKNOWN || key>=SDL_SCANCODE_COUNT) return false;
        held_[key]=focused_ && down;
        return held_[key] && !repeat;
    }
    bool operator[](SDL_Scancode key) const { return key>SDL_SCANCODE_UNKNOWN && key<SDL_SCANCODE_COUNT && held_[key]; }
private:
    bool focused_;
    std::array<bool,SDL_SCANCODE_COUNT> held_{};
};

// Use on the SDL main thread and destroy before the borrowed window.
class SDLInput {
public:
    enum class CaptureStatus { Failed, Waiting, Ready };

    struct ButtonState {
        bool held;
        bool pressed;
    };

    // The listed keys are suppressed while held across capture transitions.
    SDLInput(SDL_Window* window, std::initializer_list<SDL_Scancode> keys, Uint8 button);
    ~SDLInput();
    SDLInput(const SDLInput&) = delete;
    SDLInput& operator=(const SDLInput&) = delete;

    SDL_WindowID windowId() const;

    // Forward releases and focus events even when the host consumes presses.
    void handleEvent(const SDL_Event& event, bool acceptPress);
    // Clears readiness and pending presses immediately, then resets capture on update.
    void invalidateContext();
    // Schedules the reset without clearing the state of the current frame.
    void requestCaptureReset();
    // For a blocking host UI. Invalidate the context before resuming input updates.
    void releaseRelativeMouse();
    void rebindWindow(SDL_Window* window);

    // Call after dispatching events. Waiting frames discard relative motion.
    CaptureStatus updateCapture(bool desired);
    bool ready() const;
    // Sample once before querying scancodes in a ready frame.
    void sampleKeyboard();
    bool keyDown(SDL_Scancode key) const;
    void takeRelativeMouse(float* x, float* y);
    ButtonState takeButton();

private:
    SDL_Window* window_;
    std::vector<SDL_Scancode> keys_;
    Uint8 button_;
    const bool* keyboard_ = nullptr;
    std::array<bool, SDL_SCANCODE_COUNT> blockedKeys_{};
    bool active_ = false;
    bool reset_ = false;
    bool ready_ = false;
    bool held_ = false;
    bool pressed_ = false;
    bool suppressed_ = false;
};

} // namespace vortex::input
