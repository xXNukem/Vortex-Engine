#pragma once

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_gamepad.h>
#include <array>
#include <memory>
#include <utility>

namespace vortex::input {

// Main-thread state at a cursor in the SDL event queue. Unlike a device
// sample this never observes input later in the batch. Feed already routed
// events after advancing the simulation to their timestamps. The host chooses
// window, focus, bindings, device and time policy. See tests/vortex/event_state.cpp.
class EventState {
public:
    struct Motion {
        double x{}, y{};
    }; // SDL relative units since takeMotion()
    enum class Source { events, device };

    // Own one gamepad until removal or destruction, before SDL_Quit.
    // Retry a failed open on another device. An existing device is retained.
    bool attach(SDL_JoystickID id) {
        if (pad_) return matches(id);
        pad_.reset(SDL_OpenGamepad(id));
        if (!pad_) return false;
        id_ = id;
        return true;
    }
    SDL_Gamepad* device() const { return pad_.get(); } // borrowed
    bool matches(SDL_JoystickID id) const { return pad_ && id_ == id; }
    void remove(SDL_JoystickID id) {
        if (!matches(id)) return;
        pad_.reset();
        buttons_.fill(false);
        axes_.fill(0);
    }
    // Raw SDL axis values. Device mode samples now for polling clients.
    int axis(SDL_GamepadAxis axis, Source source = Source::events) const {
        if (!pad_ || unsigned(axis) >= axes_.size()) return 0;
        return source == Source::events ? axes_[axis] : SDL_GetGamepadAxis(pad_.get(), axis);
    }
    bool button(int index, Source source = Source::events) const {
        if (!pad_ || unsigned(index) >= buttons_.size()) return false;
        return source == Source::events ? buttons_[index]
                                        : SDL_GetGamepadButton(pad_.get(), SDL_GamepadButton(index));
    }
    void gamepadEvent(const SDL_Event& event) {
        if (event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION && matches(event.gaxis.which) &&
            event.gaxis.axis < axes_.size())
            axes_[event.gaxis.axis] = event.gaxis.value;
        if ((event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || event.type == SDL_EVENT_GAMEPAD_BUTTON_UP) &&
            matches(event.gbutton.which) && event.gbutton.button < buttons_.size())
            buttons_[event.gbutton.button] = event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    }
    void keyboardMouseEvent(const SDL_Event& event) {
        if ((event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP) && !event.key.repeat &&
            event.key.scancode > 0 && event.key.scancode < SDL_SCANCODE_COUNT)
            keys_[event.key.scancode] = event.type == SDL_EVENT_KEY_DOWN;
        if (event.type == SDL_EVENT_MOUSE_MOTION) {
            motion_.x += event.motion.xrel;
            motion_.y += event.motion.yrel;
        }
        if ((event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP) &&
            event.button.button < mouse_.size())
            mouse_[event.button.button] = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
    }
    bool keyDown(int code) const { return unsigned(code) < keys_.size() && keys_[code]; }
    bool mouseDown(unsigned button) const { return button < mouse_.size() && mouse_[button]; }
    Motion takeMotion() { return std::exchange(motion_, Motion{}); }
    void discardVerticalMotion() { motion_.y = 0; }
    void clearKeyboardMouse() {
        motion_ = {};
        keys_.fill(false);
        mouse_.fill(false);
    }

private:
    std::unique_ptr<SDL_Gamepad, decltype(&SDL_CloseGamepad)> pad_{nullptr, SDL_CloseGamepad};
    SDL_JoystickID id_{};
    std::array<int, SDL_GAMEPAD_AXIS_COUNT> axes_{};
    std::array<bool, SDL_GAMEPAD_BUTTON_COUNT> buttons_{};
    std::array<bool, SDL_SCANCODE_COUNT> keys_{};
    std::array<bool, 33> mouse_{}; // one-based SDL button numbers in a 32-bit mask
    Motion motion_{};
};
}
