#include <vortex/input/event_state.h>
#include <SDL3/SDL.h>
#include <cstdio>

namespace {
#define CHECK(condition)                                                                                     \
    do {                                                                                                     \
        if (!(condition)) {                                                                                  \
            std::fprintf(stderr, "Failed at %d: %s\n", __LINE__, #condition);                                \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (false)

int test() {
    vortex::input::EventState input;
    SDL_Event e{};
    e.type = SDL_EVENT_KEY_DOWN;
    e.key.scancode = SDL_SCANCODE_W;
    input.keyboardMouseEvent(e);
    CHECK(input.keyDown(SDL_SCANCODE_W) && !input.keyDown(-1));
    e = {};
    e.type = SDL_EVENT_MOUSE_MOTION;
    e.motion.xrel = 1.5f;
    e.motion.yrel = -3;
    input.keyboardMouseEvent(e);
    input.discardVerticalMotion();
    input.keyboardMouseEvent(e);
    auto delta = input.takeMotion();
    CHECK(delta.x == 3 && delta.y == -3 && input.takeMotion().x == 0);
    e = {};
    e.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    e.button.button = SDL_BUTTON_X1;
    input.keyboardMouseEvent(e);
    CHECK(input.mouseDown(SDL_BUTTON_X1));
    input.clearKeyboardMouse();
    CHECK(!input.mouseDown(SDL_BUTTON_X1) && !input.keyDown(SDL_SCANCODE_W));
    SDL_VirtualJoystickDesc desc{};
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    auto id = SDL_AttachVirtualJoystick(&desc);
    if (!id) return 77;
    CHECK(input.attach(id) && input.matches(id));
    e = {};
    e.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
    e.gaxis.which = id + 1;
    e.gaxis.axis = SDL_GAMEPAD_AXIS_LEFTX;
    e.gaxis.value = -111;
    input.gamepadEvent(e);
    CHECK(input.axis(SDL_GAMEPAD_AXIS_LEFTX) == 0);
    e.gaxis.which = id;
    input.gamepadEvent(e);
    e = {};
    e.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    e.gbutton.which = id;
    e.gbutton.button = SDL_GAMEPAD_BUTTON_SOUTH;
    input.gamepadEvent(e);
    input.remove(id + 1);
    CHECK(input.axis(SDL_GAMEPAD_AXIS_LEFTX) == -111 && input.button(SDL_GAMEPAD_BUTTON_SOUTH));
    CHECK(!input.button(SDL_GAMEPAD_BUTTON_SOUTH, vortex::input::EventState::Source::device));
    input.remove(id);
    CHECK(!input.device() && input.attach(id));
    CHECK(input.axis(SDL_GAMEPAD_AXIS_LEFTX) == 0 && !input.button(SDL_GAMEPAD_BUTTON_SOUTH));
    input.remove(id);
    CHECK(SDL_DetachVirtualJoystick(id));
    return 0;
}
}
int main() {
    if (!SDL_Init(SDL_INIT_GAMEPAD)) return 77;
    const int result = test();
    SDL_Quit();
    return result;
}
