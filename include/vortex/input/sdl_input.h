#pragma once

#include "vortex/core/rational_time.h"
#include "vortex/input/pointer.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_render.h>
#include <SDL3/SDL_scancode.h>
#include <SDL3/SDL_timer.h>
#include <SDL3/SDL_video.h>

#include <array>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <type_traits>
#include <vector>

namespace vortex::input {

// Main-thread SDL device queries. Fn has no SDL scancode on macOS. Sample it
// only with the Cocoa video driver. All other drivers and platforms return false.
bool secondaryFunctionHeld();
bool anyKeyHeld();
// Reset the SDL keyboard for all windows, optionally discarding the matching
// queued input (including generated releases). Quit/window events are kept.
enum class Discard { none, keys, keysAndPointer };
void resetKeyboard(Discard discard=Discard::none);
// Main-thread conversion of relative window motion to logical input units.
// Recompute after a viewport/scale change. The borrowed renderer supplies
// the window-to-render transform, excluding its origin. Missing renderer,
// invalid dimensions or failed conversion fall back to unit scale.
SDL_FPoint relativeMotionScale(SDL_Renderer* renderer,int renderWidth,int renderHeight,
                               int inputWidth,int inputHeight);

// A modal text entry scope on the SDL main thread. Borrow an existing
// session or start and own one. Stop only an owned session. When switching
// windows, call rebindWindow before releasing the old one. A failed start
// returns false and may be retried. The last window outlives the scope.
class TextInput {
public:
    explicit TextInput(SDL_Window* window) : window_(window) {}
    TextInput(const TextInput&)=delete;
    TextInput& operator=(const TextInput&)=delete;
    ~TextInput() { set(false); }
    bool set(bool enabled);
    bool rebindWindow(SDL_Window* window);
private:
    SDL_Window* window_;
    bool active_{},owned_{};
};

enum class PumpStatus { ready,waiting,failed,quit,stopped };
inline bool closeRequested(const SDL_Event& event,SDL_WindowID window,bool anyWindow=false) {
    return event.type==SDL_EVENT_QUIT || (event.type==SDL_EVENT_WINDOW_CLOSE_REQUESTED &&
           (anyWindow || event.window.windowID==window));
}

// Poll on the main thread. The window reference may change between events.
// A close of this window or a global quit takes priority over a callback
// stop. Dispatch foreign input in queue order. By default consume closes
// and stop at the first one. Forward sends them to the application too and
// continues until the callback returns false. With drain, poll the complete
// batch even after stop/quit. Exceptions propagate with the event consumed.
enum class CloseDelivery { consume,forward };
template<class Event>
PumpStatus pollWindow(const SDL_WindowID& window,Event&& event,bool drain,CloseDelivery delivery) {
    PumpStatus result=PumpStatus::ready;
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        const bool close=closeRequested(e,window);
        if (close) result=PumpStatus::quit;
        if ((close && delivery==CloseDelivery::consume) || !event(e)) {
            if (result!=PumpStatus::quit) result=PumpStatus::stopped;
            if (!drain) break;
        }
    }
    return result;
}
template<class Event>
PumpStatus pollWindow(const SDL_WindowID& window,Event event,bool drain=false) {
    return pollWindow(window,event,drain,CloseDelivery::consume);
}

enum class FocusTiming { atEvent, sampled };
struct ModalTiming {
    // Zero for elapsed seconds. A nonzero interval produces one fixed step
    // at entry and when due, skipping inactive and early draws.
    std::uint64_t periodNs{};
    std::uint32_t delayMs=1;
    FocusTiming focus=FocusTiming::atEvent;
    bool advancePaused{}; // Deliver zero seconds on inactive elapsed frames.
    bool drawLast=true;   // Draw the step that completes the sequence.
    bool drain{};         // Finish polling the batch on stop or quit.
};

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
    // Sampled focus convention: the last event in a batch owns the whole
    // interval since the last sample, including the first resumed interval.
    // Use this only with sample(), polling even while unfocused.
    template<class Changed>
    void handleSampled(const SDL_Event& event,Changed changed) {
        handle(event,lastSample(),changed);
    }
    void handleSampled(const SDL_Event& event) { handleSampled(event,[](bool){}); }
    // Blocking, optional sequence player. Construct the clock in SDL
    // nanoseconds. Each iteration tests done, polls (focus then event),
    // advances in seconds, then presents once. An advance callback taking
    // two arguments receives (elapsed, host time) in SDL nanoseconds, useful
    // for deadlines that continue while paused. Rebinding the window takes
    // effect at the next event, even in this batch. Delay after elapsed draws or
    // during a fixed-step wait. False from event stops before advancing.
    // False from present reports failure. A successful end returns ready.
    // Callbacks and event data are borrowed synchronously on the SDL main
    // thread. No pause, skip or input binding is imposed on the application.
    // See tests/vortex/input_sdl.cpp for order, focus and stop semantics.
    template<class Done,class Event,class Advance,class Present,class Focus>
    PumpStatus play(ModalTiming timing,Done done,Event event,Advance advance,Present present,Focus changed) {
        while (!done()) {
            const auto result=pollWindow(window_,[&](SDL_Event& e) {
                if (timing.focus==FocusTiming::sampled) handleSampled(e,std::ref(changed));
                else handle(e,SDL_GetTicksNS(),std::ref(changed));
                return event(e);
            },timing.drain);
            if (result!=PumpStatus::ready) return result;
            const auto now=SDL_GetTicksNS();
            if (timing.periodNs && !ready(now,timing.periodNs)) {
                SDL_Delay(timing.delayMs);
                continue;
            }
            const auto dt=timing.periodNs ? timing.periodNs : sample(now);
            if (active() || timing.advancePaused) {
                if constexpr (std::is_invocable_v<Advance,std::uint64_t,std::uint64_t>)
                    advance(dt,now);
                else advance(double(dt)/1e9);
            }
            if (!timing.drawLast && done()) break;
            if (!present()) return PumpStatus::failed;
            if (!timing.periodNs) SDL_Delay(timing.delayMs);
        }
        return PumpStatus::ready;
    }
    // A replacement window can continue the same session and timebase.
    void rebindWindow(SDL_WindowID window) { window_=window; }
private:
    SDL_WindowID window_;
};

enum class ModalEvent { ignored, focusLost, focusGained, pointer, invalidKey, press, repeat, release };

// Main-thread modal keyboard state independent of capture. update() accepts
// already filtered keys. handle() filters window events and additionally
// treats duplicate downs as repeats. Both retain repeated keys as held.
class ModalKeyboard {
public:
    enum class Focus { window, external };
    explicit ModalKeyboard(bool focused,Focus mode=Focus::window) : focused_(focused),mode_(mode) {}
    bool focused() const { return focused_; }
    void clear() { held_.fill(false); }
    void focus(bool active) { focused_=active; if(!active) clear(); }
    bool update(SDL_Scancode key,bool down,bool repeat) {
        if(key<=SDL_SCANCODE_UNKNOWN || key>=SDL_SCANCODE_COUNT) return false;
        held_[key]=focused_ && down;
        return held_[key] && !repeat;
    }
    bool operator[](SDL_Scancode key) const { return key>SDL_SCANCODE_UNKNOWN && key<SDL_SCANCODE_COUNT && held_[key]; }
    bool any(std::initializer_list<SDL_Scancode> keys) const {
        for (auto key:keys) if ((*this)[key]) return true;
        return false;
    }
    // Loss always clears held keys. In window mode, press tracking follows
    // this window's focus. Use external for a separately gated UI context.
    // A false acceptDown skips presses while still processing releases.
    // See input_sdl.cpp for duplicate, foreign-window and pointer handling.
    ModalEvent handle(const SDL_Event& event,SDL_WindowID window,bool acceptDown=true);
private:
    bool focused_;
    Focus mode_;
    std::array<bool,SDL_SCANCODE_COUNT> held_{};
};

// Modal action aliases sharing one release gate. Construction samples the
// keyboard. A held key at entry or focus loss blocks all aliases until a
// release of any one of them. Optionally require release after each press.
// Feed each event once, including when gameplay policy ignores the action.
class ReleaseGate {
public:
    enum class Mode { onEntry, eachPress };
    ReleaseGate(std::initializer_list<SDL_Scancode> keys,Mode mode);
    // True for an unblocked, non-repeating down in the specified window.
    bool handle(const SDL_Event& event,SDL_WindowID window);
    bool held(const ModalKeyboard& keys) const;
private:
    std::vector<SDL_Scancode> keys_;
    Mode mode_;
    bool blocked_{};
};

// Optional event-timed alternative to polling. All callbacks are synchronous
// and borrowed only for the pump. Supply the game's own time advancement and
// reset policies (SDL nanoseconds). Missing callbacks are skipped. Returning
// true from intercept requests quit even while capture is waiting. Returning
// false from key stops immediately after advancing to the event timestamp.
struct TimedControls {
    std::function<void(Uint64)> advance,reset;
    std::function<bool(const SDL_KeyboardEvent&)> intercept;
    std::function<bool()> acceptRepeat;
    std::function<bool(SDL_Scancode,bool)> key;
    std::function<void(float,float)> motion;
    std::function<void(Uint8,bool)> button;
    float scaleX{1},scaleY{1};
    bool capture{true},closeAnyWindow{};
};

// Use on the SDL main thread and destroy before the borrowed window.
class SDLInput {
public:
    enum class CaptureStatus { Failed, Waiting, Ready };
    using ButtonState=vortex::input::ButtonState;
    struct Sample { CaptureStatus status; float dx{},dy{}; };

    // The listed keys are suppressed while held across capture transitions.
    SDLInput(SDL_Window* window, std::initializer_list<SDL_Scancode> keys, Uint8 button);
    ~SDLInput();
    SDLInput(const SDLInput&) = delete;
    SDLInput& operator=(const SDLInput&) = delete;

    SDL_WindowID windowId() const;
    bool focused() const;

    // Choose one path per frame. updateSampled follows host event forwarding:
    // update capture, discard transition motion, then sample keyboard and
    // relative pointer counts once. Read keyDown/takeButton after Ready.
    Sample updateSampled(bool desired);
    // pumpTimed owns the SDL queue, including removal of foreign events.
    // It routes this window's events only. While ready, advance before each
    // accepted key/motion/button in queue order, scaling motion by scaleX/Y.
    // Reset on waiting frames and before first resumed advance. Finally sample
    // SDL_GetTicksNS and advance if ready. Failure permits retry next frame.
    // Early quit/stop leaves later events queued. See tests/vortex/input_sdl.cpp.
    PumpStatus pumpTimed(const TimedControls& controls);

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
    ButtonLatch primary_;
};

} // namespace vortex::input
