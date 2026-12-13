#include "vortex/input/sdl_input.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_timer.h>
#ifdef SDL_PLATFORM_MACOS
#include <CoreGraphics/CoreGraphics.h>
#endif
#include <algorithm>
#include <initializer_list>

namespace vortex::input {

bool secondaryFunctionHeld()
{
#ifdef SDL_PLATFORM_MACOS
    // Virtual displays have no physical Fn key. Querying the host keyboard
    // there can block the event loop while CoreGraphics waits for a display.
    const char* driver = SDL_GetCurrentVideoDriver();
    if (!driver || SDL_strcmp(driver, "cocoa") != 0) return false;
    return (CGEventSourceFlagsState(kCGEventSourceStateHIDSystemState) &
            kCGEventFlagMaskSecondaryFn)!=0;
#else
    return false;
#endif
}

bool anyKeyHeld()
{
    int count=0;
    const auto* keys=SDL_GetKeyboardState(&count);
    return keys && std::any_of(keys,keys+count,[](bool key){return key;});
}

void resetKeyboard(Discard discard)
{
    SDL_ResetKeyboard();
    if (discard!=Discard::none) SDL_FlushEvents(SDL_EVENT_KEY_DOWN,SDL_EVENT_KEY_UP);
    if (discard==Discard::keysAndPointer) SDL_FlushEvents(SDL_EVENT_MOUSE_MOTION,SDL_EVENT_MOUSE_WHEEL);
}

bool TextInput::set(bool enabled) {
    if (active_==enabled) return true;
    if (enabled) {
        if (!window_) return SDL_SetError("Missing text input window");
        const bool start=!SDL_TextInputActive(window_);
        if (start && !SDL_StartTextInput(window_)) return false;
        owned_=start;
    } else {
        if (owned_ && !SDL_StopTextInput(window_)) return false;
        owned_=false;
    }
    active_=enabled;
    return true;
}

bool TextInput::rebindWindow(SDL_Window* window) {
    if (window_==window) return true;
    const bool resume=active_;
    const bool stopped=set(false);
    window_=window;
    owned_=active_=false;
    return set(resume) && stopped;
}

SDL_FPoint relativeMotionScale(SDL_Renderer* renderer,int renderWidth,int renderHeight,
                               int inputWidth,int inputHeight)
{
    float left,top,right,bottom;
    if (!renderer || renderWidth<=0 || renderHeight<=0 || inputWidth<=0 || inputHeight<=0 ||
        !SDL_RenderCoordinatesFromWindow(renderer,0,0,&left,&top) ||
        !SDL_RenderCoordinatesFromWindow(renderer,1,1,&right,&bottom)) return {1,1};
    return {(right-left)*inputWidth/renderWidth,(bottom-top)*inputHeight/renderHeight};
}

ModalEvent ModalKeyboard::handle(const SDL_Event& event,SDL_WindowID window,bool acceptDown)
{
    switch (event.type) {
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        if (event.window.windowID!=window) break;
        if (mode_==Focus::window) focus(false);
        else clear();
        return ModalEvent::focusLost;
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
        if (event.window.windowID!=window) break;
        if (mode_==Focus::window) focus(true);
        return ModalEvent::focusGained;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (event.button.windowID==window) return ModalEvent::pointer;
        break;
    case SDL_EVENT_MOUSE_MOTION:
        if (event.motion.windowID==window) return ModalEvent::pointer;
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        if (event.wheel.windowID==window) return ModalEvent::pointer;
        break;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP: {
        if (event.key.windowID!=window) break;
        const auto key=event.key.scancode;
        if (key<=SDL_SCANCODE_UNKNOWN || key>=SDL_SCANCODE_COUNT) return ModalEvent::invalidKey;
        const bool down=event.type==SDL_EVENT_KEY_DOWN;
        if (down && (!acceptDown || !focused_)) break;
        const bool held=held_[key];
        const bool pressed=update(key,down,event.key.repeat);
        if (!down) return ModalEvent::release;
        return pressed && !held ? ModalEvent::press : ModalEvent::repeat;
    }
    }
    return ModalEvent::ignored;
}

ReleaseGate::ReleaseGate(std::initializer_list<SDL_Scancode> keys,Mode mode) : mode_(mode)
{
    const auto* keyboard=SDL_GetKeyboardState(nullptr);
    for (const auto key:keys) {
        if (key<=SDL_SCANCODE_UNKNOWN || key>=SDL_SCANCODE_COUNT) continue;
        keys_.push_back(key);
        if (keyboard && keyboard[key]) blocked_=true;
    }
}

bool ReleaseGate::handle(const SDL_Event& event,SDL_WindowID window)
{
    if (event.type==SDL_EVENT_WINDOW_FOCUS_LOST && event.window.windowID==window) blocked_=true;
    if ((event.type!=SDL_EVENT_KEY_DOWN && event.type!=SDL_EVENT_KEY_UP) ||
        event.key.windowID!=window ||
        std::find(keys_.begin(),keys_.end(),event.key.scancode)==keys_.end()) return false;
    const bool down=event.type==SDL_EVENT_KEY_DOWN;
    const bool accepted=down && !blocked_ && !event.key.repeat;
    if (!down || mode_==Mode::eachPress) blocked_=down;
    return accepted;
}

bool ReleaseGate::held(const ModalKeyboard& keys) const
{
    return !blocked_ && std::any_of(keys_.begin(), keys_.end(), [&](auto key) { return keys[key]; });
}

SDLInput::SDLInput(SDL_Window* window, std::initializer_list<SDL_Scancode> keys, Uint8 button)
    : window_(window), button_(button)
{
    for (const auto key : keys)
        if (key >= SDL_SCANCODE_UNKNOWN && key < SDL_SCANCODE_COUNT) keys_.push_back(key);
}

SDLInput::~SDLInput()
{
    if (active_) releaseRelativeMouse();
}

SDL_WindowID SDLInput::windowId() const
{
    return SDL_GetWindowID(window_);
}

bool SDLInput::focused() const
{
    return SDL_GetKeyboardFocus()==window_;
}

SDLInput::Sample SDLInput::updateSampled(bool desired)
{
    Sample sample{updateCapture(desired)};
    if (sample.status==CaptureStatus::Ready) {
        takeRelativeMouse(&sample.dx,&sample.dy);
        sampleKeyboard();
    }
    return sample;
}

PumpStatus SDLInput::pumpTimed(const TimedControls& controls)
{
    const auto window=windowId();
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        handleEvent(event,ready_);
        if (closeRequested(event,window,controls.closeAnyWindow)) return PumpStatus::quit;
        if ((event.type==SDL_EVENT_KEY_DOWN || event.type==SDL_EVENT_KEY_UP) && event.key.windowID==window) {
            if (controls.intercept && controls.intercept(event.key)) return PumpStatus::quit;
            if (!ready_ || !controls.capture ||
                (event.key.repeat && !(controls.acceptRepeat && controls.acceptRepeat()))) continue;
            if (controls.advance) controls.advance(event.key.timestamp);
            if (controls.key && !controls.key(event.key.scancode,event.type==SDL_EVENT_KEY_DOWN))
                return PumpStatus::stopped;
        } else if (ready_ && controls.capture && event.type==SDL_EVENT_MOUSE_MOTION &&
                   event.motion.windowID==window) {
            if (controls.advance) controls.advance(event.motion.timestamp);
            if (controls.motion) controls.motion(event.motion.xrel*controls.scaleX,event.motion.yrel*controls.scaleY);
        } else if (ready_ && controls.capture &&
                   (event.type==SDL_EVENT_MOUSE_BUTTON_DOWN || event.type==SDL_EVENT_MOUSE_BUTTON_UP) &&
                   event.button.windowID==window) {
            if (controls.advance) controls.advance(event.button.timestamp);
            if (controls.button) controls.button(event.button.button,event.type==SDL_EVENT_MOUSE_BUTTON_DOWN);
        }
    }
    const bool resume=!ready_;
    const auto status=updateCapture(controls.capture);
    if (status==CaptureStatus::Failed) return PumpStatus::failed;
    const auto now=SDL_GetTicksNS();
    if (controls.reset && (resume || !ready_)) controls.reset(now);
    if (!ready_) return PumpStatus::waiting;
    if (controls.advance) controls.advance(now);
    return PumpStatus::ready;
}

void SDLInput::handleEvent(const SDL_Event& event, bool acceptPress)
{
    if ((event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP) &&
        event.button.windowID == windowId() && event.button.button == button_) {
        primary_.update(event.type==SDL_EVENT_MOUSE_BUTTON_DOWN,acceptPress && active_ && !reset_);
    }
    if (event.type == SDL_EVENT_KEY_UP && event.key.windowID == windowId() &&
        event.key.scancode >= SDL_SCANCODE_UNKNOWN && event.key.scancode < SDL_SCANCODE_COUNT)
        blockedKeys_[event.key.scancode] = false;
    if ((event.type == SDL_EVENT_WINDOW_FOCUS_GAINED || event.type == SDL_EVENT_WINDOW_FOCUS_LOST) &&
        event.window.windowID == windowId())
        invalidateContext();
}

void SDLInput::invalidateContext()
{
    reset_ = true;
    primary_.reset();
    ready_ = false;
}

void SDLInput::requestCaptureReset()
{
    reset_ = true;
}

void SDLInput::rebindWindow(SDL_Window* window)
{
    if (active_) releaseRelativeMouse();
    window_=window;
    active_=false;
    invalidateContext();
}

void SDLInput::releaseRelativeMouse()
{
    if (SDL_GetWindowRelativeMouseMode(window_)) SDL_SetWindowRelativeMouseMode(window_, false);
}

SDLInput::CaptureStatus SDLInput::updateCapture(bool desired)
{
    desired = desired && focused();
    ready_ = false;
    if (desired != active_ || reset_) {
        primary_.reset();
        if (!SDL_SetWindowRelativeMouseMode(window_, desired)) return CaptureStatus::Failed;
        active_ = desired;
        const auto buttons = SDL_GetMouseState(nullptr, nullptr) | SDL_GetGlobalMouseState(nullptr, nullptr);
        const auto mask = button_ >= 1 && button_ <= 32 ? SDL_MouseButtonFlags{1} << (button_ - 1) : 0;
        primary_.reset((buttons & mask)!=0);
        const bool* keys = SDL_GetKeyboardState(nullptr);
        for (const auto key : keys_) blockedKeys_[key] = desired && keys[key];
        reset_ = false;
    } else if (active_) {
        ready_ = true;
        return CaptureStatus::Ready;
    }
    primary_.take(false);
    SDL_GetRelativeMouseState(nullptr, nullptr);
    return CaptureStatus::Waiting;
}

bool SDLInput::ready() const
{
    return ready_;
}

void SDLInput::sampleKeyboard()
{
    keyboard_ = SDL_GetKeyboardState(nullptr);
    for (const auto key : keys_)
        if (!keyboard_[key]) blockedKeys_[key] = false;
}

bool SDLInput::keyDown(SDL_Scancode key) const
{
    return ready_ && keyboard_ && key >= SDL_SCANCODE_UNKNOWN && key < SDL_SCANCODE_COUNT &&
        keyboard_[key] && !blockedKeys_[key];
}

void SDLInput::takeRelativeMouse(float* x, float* y)
{
    if (ready_) {
        SDL_GetRelativeMouseState(x, y);
    } else {
        if (x) *x = 0;
        if (y) *y = 0;
    }
}

SDLInput::ButtonState SDLInput::takeButton()
{
    return primary_.take(ready_);
}

} // namespace vortex::input
