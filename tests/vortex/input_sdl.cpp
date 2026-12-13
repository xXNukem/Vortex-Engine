#include "vortex/input/sdl_input.h"

#include <SDL3/SDL.h>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using vortex::input::SDLInput;
using CaptureStatus = SDLInput::CaptureStatus;
using Window = std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)>;

void check(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

SDL_Event buttonEvent(SDL_EventType type, SDL_WindowID window, Uint8 button = SDL_BUTTON_LEFT)
{
    SDL_Event event{};
    event.type = type;
    event.button.windowID = window;
    event.button.button = button;
    return event;
}

void checkButton(SDLInput& input, bool held, bool pressed, const char* message)
{
    const auto button = input.takeButton();
    check(held == button.held && pressed == button.pressed, message);
}

void testButtonEvents(SDLInput& input)
{
    const auto down = buttonEvent(SDL_EVENT_MOUSE_BUTTON_DOWN, input.windowId());
    const auto up = buttonEvent(SDL_EVENT_MOUSE_BUTTON_UP, input.windowId());
    input.handleEvent(buttonEvent(SDL_EVENT_MOUSE_BUTTON_DOWN, input.windowId() + 1), true);
    input.handleEvent(buttonEvent(SDL_EVENT_MOUSE_BUTTON_DOWN, input.windowId(), SDL_BUTTON_RIGHT), true);
    checkButton(input, false, false, "Foreign window or unrelated button affected input");

    input.handleEvent(down, false);
    input.handleEvent(down, true);
    checkButton(input, false, false, "UI press armed after gameplay resumed");
    input.handleEvent(up, false);
    input.handleEvent(down, true);
    checkButton(input, true, true, "New press after a modal release was lost");
    input.handleEvent(down, true);
    checkButton(input, true, false, "Held button retriggered its press edge");
    input.handleEvent(up, false);
    checkButton(input, false, false, "Release was ignored in a modal context");

    input.handleEvent(down, true);
    input.handleEvent(up, true);
    checkButton(input, false, true, "Same-pump tap lost its press edge");
    checkButton(input, false, false, "Same-pump tap was returned twice");
}

SDL_Event keyEvent(SDL_WindowID id,SDL_Scancode code,bool down,bool repeat=false)
{
    SDL_Event event{};
    event.type=down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    event.key.windowID=id;
    event.key.scancode=code;
    event.key.repeat=repeat;
    return event;
}

void push(SDL_Event event,Uint64 stamp)
{
    event.common.timestamp=stamp;
    check(SDL_PushEvent(&event),"Cannot enqueue synthetic input");
}

void testText(SDL_Window* window)
{
    using namespace vortex::input;
    Window other(SDL_CreateWindow("Text entry",48,48,SDL_WINDOW_HIDDEN),SDL_DestroyWindow);
    check(other && !SDL_TextInputActive(other.get()),"Unexpected active text input");
    {
        TextInput scope(nullptr);
        check(!scope.set(true) && scope.rebindWindow(window),"Missing window handling");
        check(scope.set(true) && scope.set(true) && SDL_TextInputActive(window),"Text start");
        check(scope.rebindWindow(other.get()) && !SDL_TextInputActive(window) && SDL_TextInputActive(other.get()),
              "Text session did not follow replacement window");
    }
    check(!SDL_TextInputActive(other.get()) && SDL_StartTextInput(window),"Text release");
    {
        TextInput borrowed(window);
        check(borrowed.set(true),"Text borrow");
    }
    check(SDL_TextInputActive(window) && SDL_StopTextInput(window),"Preexisting session stolen");
}

void testModal(SDL_WindowID id)
{
    using namespace vortex::input;
    ModalKeyboard keys(true);
    ReleaseGate initial({SDL_SCANCODE_E,SDL_SCANCODE_SPACE},ReleaseGate::Mode::onEntry);
    ReleaseGate confirm({SDL_SCANCODE_E,SDL_SCANCODE_SPACE},ReleaseGate::Mode::eachPress);
    const auto down=keyEvent(id,SDL_SCANCODE_E,true);
    const auto up=keyEvent(id,SDL_SCANCODE_SPACE,false);
    check(keys.handle(down,id+1)==ModalEvent::ignored && !confirm.handle(down,id+1),"Foreign modal input");
    check(keys.handle(down,id)==ModalEvent::press && keys.any({SDL_SCANCODE_SPACE,SDL_SCANCODE_E}),
          "Physical key alias");
    check(initial.handle(down,id) && initial.held(keys) && confirm.handle(down,id) && !confirm.handle(down,id),
          "Modal entry and repeated confirmation differ");
    check(keys.handle(down,id)==ModalEvent::repeat,"Duplicate down became an edge");
    check(keys.handle(buttonEvent(SDL_EVENT_MOUSE_BUTTON_UP,id),id)==ModalEvent::pointer,"Lost pointer release");
    check(keys.handle(keyEvent(id,SDL_SCANCODE_UNKNOWN,true),id)==ModalEvent::invalidKey,"Unknown key accepted");
    check(keys.handle(keyEvent(id,SDL_SCANCODE_E,false),id,false)==ModalEvent::release &&
          !keys[SDL_SCANCODE_E],"Release consumed by modal");
    check(keys.handle(down,id,false)==ModalEvent::ignored && !keys[SDL_SCANCODE_E],"Rejected down was held");
    check(!confirm.handle(up,id) && confirm.handle(down,id),"Alternate release failed to rearm");
    SDL_Event loss{};
    loss.type=SDL_EVENT_WINDOW_FOCUS_LOST;
    loss.window.windowID=id;
    keys.handle(down,id);
    check(keys.handle(loss,id)==ModalEvent::focusLost && !keys[SDL_SCANCODE_E],"Focus retained modal keys");
    check(!initial.handle(loss,id) && !initial.handle(down,id) && !initial.handle(up,id) &&
          initial.handle(down,id),"Focus did not require a release");
    ModalKeyboard external(true,ModalKeyboard::Focus::external);
    check(external.handle(loss,id)==ModalEvent::focusLost && external.focused() &&
          keys.handle(down,id)==ModalEvent::ignored,"External and window focus modes");
    loss.type=SDL_EVENT_WINDOW_FOCUS_GAINED;
    check(keys.handle(loss,id)==ModalEvent::focusGained && keys.handle(down,id)==ModalEvent::press,
          "Window did not resume tracking");
}

void testPlayback(SDL_WindowID id)
{
    using namespace vortex::input;
    auto clear=[] {
        SDL_Event pending{};
        while (SDL_PollEvent(&pending)) {}
    };
    clear();
    SDL_Event loss{},gain{},close{};
    loss.type=SDL_EVENT_WINDOW_FOCUS_LOST;
    gain.type=SDL_EVENT_WINDOW_FOCUS_GAINED;
    close.type=SDL_EVENT_WINDOW_CLOSE_REQUESTED;
    loss.window.windowID=gain.window.windowID=close.window.windowID=id;
    check(closeRequested(close,id) && !closeRequested(close,id+1) && closeRequested(close,id+1,true),
          "Close scope");
    const auto down=keyEvent(id,SDL_SCANCODE_E,true);
    const auto up=keyEvent(id,SDL_SCANCODE_E,false);
    std::string log;
    auto focus=[&](bool active){log+=active?'g':'l';};
    auto listen=[&](const SDL_Event& e) {
        if (e.type==SDL_EVENT_WINDOW_FOCUS_LOST || e.type==SDL_EVENT_WINDOW_FOCUS_GAINED) log+='e';
        if (e.type==SDL_EVENT_KEY_DOWN) log+='k';
        return true;
    };
    auto update=[&](double dt){check(dt>=0,"Backwards time");log+='a';};
    auto render=[&](){log+='r';return true;};
    auto never=[] {return false;};
    WindowClock clock(id,true,SDL_GetTicksNS());
    push(loss,1);
    int frames=0;
    ModalTiming sampled;
    sampled.delayMs=0;
    sampled.focus=FocusTiming::sampled;
    auto status=clock.play(sampled,[&]{return frames>=2;},listen,update,[&] {
        if (++frames==1) {push(gain,2);push(down,3);}
        return render();
    },focus);
    check(status==PumpStatus::ready && frames==2 && log=="lergekar","Focus/update/presentation order");

    clear();
    log.clear();
    push(loss,4);
    sampled.advancePaused=true;
    sampled.drawLast=false;
    bool complete=false;
    status=clock.play(sampled,[&]{return complete;},listen,[&](Uint64 dt,Uint64 stamp) {
        check(!clock.active() && !dt && stamp<=SDL_GetTicksNS(),"Paused host time");
        complete=true;
        log+='a';
    },render,focus);
    check(status==PumpStatus::ready && log=="lea","Paused update or unexpected last draw");

    clear();
    log.clear();
    push(gain,5);
    unsigned attempts=0;
    status=clock.play({10000000},[&]{return ++attempts>2;},listen,[&](double dt) {
        check(dt==.01,"Fixed modal interval"); log+='t';
    },[&]{log+='r';return false;},focus);
    check(status==PumpStatus::failed && log=="getr","Fixed focus resume or present failure");

    clear();
    log.clear();
    push(down,6);push(up,7);
    auto stop=[&](const SDL_Event& e) {
        if (e.type==SDL_EVENT_KEY_DOWN) {log+='k'; return false;}
        if (e.type==SDL_EVENT_KEY_UP) log+='u';
        return true;
    };
    status=clock.play({},never,stop,update,render,focus);
    check(status==PumpStatus::stopped && log=="k" && SDL_HasEvent(SDL_EVENT_KEY_UP),"Immediate stop");
    clear();
    log.clear();
    sampled.drain=true;
    push(down,8);push(close,9);push(up,10);
    status=clock.play(sampled,never,stop,update,render,focus);
    check(status==PumpStatus::quit && log=="ku" && !SDL_HasEvent(SDL_EVENT_KEY_UP),"Drain or quit priority");

    clear();
    log.clear();
    push(close,11);push(up,12);push(down,13);push(up,14);
    status=pollWindow(id,[&](const SDL_Event& event) {
        if (event.type==SDL_EVENT_WINDOW_CLOSE_REQUESTED) log+='q';
        return stop(event);
    },false,CloseDelivery::forward);
    check(status==PumpStatus::quit && log=="quk" && SDL_HasEvent(SDL_EVENT_KEY_UP),
          "Forward close through the next modal boundary");
    clear();
    log.clear();
    push(down,15);push(close,16);
    status=pollWindow(id,stop,false,CloseDelivery::forward);
    check(status==PumpStatus::stopped && log=="k" && SDL_HasEvent(SDL_EVENT_WINDOW_CLOSE_REQUESTED),
          "Later close belongs to next poll");
    clear();
    log.clear();
    push(down,17);push(close,18);
    close.window.windowID=id+1;
    push(close,19);
    status=clock.play({},never,[&](const SDL_Event& event) {
        if (event.type==SDL_EVENT_KEY_DOWN) clock.rebindWindow(id+1);
        if (event.type==SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
            check(event.window.windowID==id,"Closed replacement was dispatched");
            log+='o';
        }
        return true;
    },update,render,focus);
    check(status==PumpStatus::quit && log=="o","Replacement inside a modal batch");
    clear();
}

void testTimed(SDL_Window* window)
{
    using namespace vortex::input;
    using Renderer=std::unique_ptr<SDL_Renderer,decltype(&SDL_DestroyRenderer)>;
    Renderer renderer(SDL_CreateRenderer(window,"software"),SDL_DestroyRenderer);
    check(renderer && SDL_SetRenderLogicalPresentation(renderer.get(),40,40,SDL_LOGICAL_PRESENTATION_LETTERBOX),
          "Logical input renderer");
    const auto scale=relativeMotionScale(renderer.get(),40,40,10,20);
    const auto unscaled=relativeMotionScale(nullptr,40,40,10,20);
    check(scale.x==.125f && scale.y==.25f && unscaled.x==1 && unscaled.y==1,"Window to logical scale");
    SDLInput input(window,{},0);
    const auto id=input.windowId();
    std::string order;
    std::vector<Uint64> timestamps;
    TimedControls controls;
    controls.advance=[&](Uint64 now){order+='a';timestamps.push_back(now);};
    controls.reset=[&](Uint64){order+='r';};
    controls.key=[&](SDL_Scancode key,bool down){
        order+=down ? 'k':'u';
        return key!=SDL_SCANCODE_F12;
    };
    controls.intercept=[](const SDL_KeyboardEvent& key){return key.scancode==SDL_SCANCODE_ESCAPE;};
    controls.scaleX=2;
    controls.scaleY=.5f;
    controls.motion=[&](float x,float y){check(x==5 && y==-1,"Motion scale"); order+='m';};
    controls.button=[&](Uint8 button,bool down){check(button==SDL_BUTTON_RIGHT && down,"Button order");order+='b';};
    SDL_FlushEvents(SDL_EVENT_FIRST,SDL_EVENT_LAST);
    check(input.pumpTimed(controls)==PumpStatus::waiting && order=="r","Activation must reset");
    push(keyEvent(id,SDL_SCANCODE_A,true),10);
    check(input.pumpTimed(controls)==PumpStatus::ready && order=="rra","Guarded resume");
    order.clear();
    timestamps.clear();
    push(keyEvent(id+1,SDL_SCANCODE_W,true),11);
    push(keyEvent(id,SDL_SCANCODE_W,true),12);
    push(keyEvent(id,SDL_SCANCODE_W,true,true),13);
    SDL_Event motion{};
    motion.type=SDL_EVENT_MOUSE_MOTION;
    motion.motion.windowID=id;
    motion.motion.xrel=2.5f;
    motion.motion.yrel=-2;
    push(motion,14);
    push(buttonEvent(SDL_EVENT_MOUSE_BUTTON_DOWN,id,SDL_BUTTON_RIGHT),15);
    push(keyEvent(id,SDL_SCANCODE_W,false),16);
    check(input.pumpTimed(controls)==PumpStatus::ready && order=="akamabaua","Timed dispatch order");
    timestamps.pop_back(); // final SDL_GetTicksNS sample
    check(timestamps==std::vector<Uint64>{12,14,15,16},"Input advanced at a different timestamp");
    controls.acceptRepeat=[] { return true; };
    order.clear();
    push(keyEvent(id,SDL_SCANCODE_W,true,true),17);
    push(keyEvent(id,SDL_SCANCODE_F12,true),18);
    push(keyEvent(id,SDL_SCANCODE_ESCAPE,true),19);
    check(input.pumpTimed(controls)==PumpStatus::stopped && order=="akak","Stop or modal repeat order");
    check(input.pumpTimed(controls)==PumpStatus::quit && order=="akak","Queued interception advanced simulation");
    // Drain SDL's per-poll sentinel before pushing a second batch.
    SDL_Event event{};
    while (SDL_PollEvent(&event)) {}
    event.type=SDL_EVENT_WINDOW_FOCUS_LOST;
    event.window.windowID=id;
    order.clear();
    push(event,20);
    push(keyEvent(id,SDL_SCANCODE_W,true),21);
    check(input.pumpTimed(controls)==PumpStatus::waiting && order=="r","Lost focus delivered stale input");
    check(input.pumpTimed(controls)==PumpStatus::ready && order=="rra","Resumed with simulation debt");
    controls.capture=false;
    check(input.pumpTimed(controls)==PumpStatus::waiting && !SDL_GetWindowRelativeMouseMode(window),
          "Opt-out retained capture");
    push(keyEvent(id,SDL_SCANCODE_S,true),22);
    push(motion,23);
    resetKeyboard(Discard::keys);
    check(!SDL_HasEvent(SDL_EVENT_KEY_DOWN) && SDL_HasEvent(SDL_EVENT_MOUSE_MOTION),"Key-only discard");
    resetKeyboard(Discard::keysAndPointer);
    check(!SDL_HasEvent(SDL_EVENT_MOUSE_MOTION) && !anyKeyHeld(),"Pointer discard and keyboard reset");
    check(input.updateSampled(true).status==CaptureStatus::Waiting,"Sampled activation");
    const auto sample=input.updateSampled(true);
    check(sample.status==CaptureStatus::Ready && !input.keyDown(SDL_SCANCODE_S),"Sampled keyboard");
}

void testCapture(SDL_Window* window)
{
    vortex::input::WindowClock clock(SDL_GetWindowID(window),true,1);
    std::vector<bool> changes;
    const auto notify=[&](bool focused){changes.push_back(focused);};
    SDL_Event event{};
    event.type=SDL_EVENT_WINDOW_FOCUS_LOST;
    event.window.windowID=SDL_GetWindowID(window)+1;
    clock.handle(event,3,notify);
    check(clock.sample(5)==4 && changes.empty(),"Unrelated window stopped the clock");
    event.window.windowID=SDL_GetWindowID(window);
    clock.handle(event,6,notify);
    check(clock.sample(80)==0,"Inactive clock advanced");
    event.type=SDL_EVENT_WINDOW_FOCUS_GAINED;
    clock.handle(event,100,notify);
    check(clock.sample(107)==7 && changes==std::vector<bool>{false,true},"Focus resume jumped");
    clock.rebindWindow(SDL_GetWindowID(window)+1);
    event.type=SDL_EVENT_WINDOW_FOCUS_LOST;
    clock.handleSampled(event);
    check(clock.sample(110)==3,"Old window changed session focus");
    ++event.window.windowID;
    clock.handleSampled(event,notify);
    check(clock.sample(210)==0,"Sampled inactive interval");
    event.type=SDL_EVENT_WINDOW_FOCUS_GAINED;
    clock.handleSampled(event,notify);
    check(clock.sample(213)==3 && changes==std::vector<bool>{false,true,false,true},
          "Sampled resume must include exactly one interval");
    vortex::input::ModalKeyboard modal(false);
    check(!modal.update(SDL_SCANCODE_E,true,false),"Unfocused press");
    modal.focus(true);
    check(modal.update(SDL_SCANCODE_E,true,false) && modal[SDL_SCANCODE_E],"Modal press");
    check(!modal.update(SDL_SCANCODE_E,true,true) && modal[SDL_SCANCODE_E],"Modal repeat");
    modal.focus(false);
    check(!modal[SDL_SCANCODE_E],"Lost focus retained held key");
    SDLInput input(window, {SDL_SCANCODE_W}, SDL_BUTTON_LEFT);
    check(input.updateCapture(false) == CaptureStatus::Waiting, "Inactive capture was ready");
    check(input.updateCapture(true) == CaptureStatus::Waiting, "Initial activation did not wait");
    check(SDL_GetWindowRelativeMouseMode(window), "Relative mode was not enabled");
    check(input.updateCapture(true) == CaptureStatus::Ready && input.ready(), "Capture did not become ready");
    input.sampleKeyboard();
    check(!input.keyDown(SDL_SCANCODE_W), "Idle scancode reported held");
    testButtonEvents(input);

    const auto down = buttonEvent(SDL_EVENT_MOUSE_BUTTON_DOWN, input.windowId());
    input.handleEvent(down, true);
    input.invalidateContext();
    check(!input.ready(), "Invalidation left input ready before the next capture update");
    checkButton(input, false, false, "Invalidation retained a press");
    check(input.updateCapture(true) == CaptureStatus::Waiting, "Invalidation did not wait");
    check(input.updateCapture(true) == CaptureStatus::Ready, "Capture did not recover from invalidation");
    checkButton(input, false, false, "Stale button state survived invalidation");

    input.requestCaptureReset();
    check(input.ready(), "Deferred reset changed readiness before capture update");
    input.handleEvent(down, true);
    checkButton(input, false, false, "Deferred reset armed a queued button press");
    check(input.updateCapture(true) == CaptureStatus::Waiting, "Deferred reset did not wait");
    check(input.updateCapture(true) == CaptureStatus::Ready, "Capture did not recover from deferred reset");

    input.releaseRelativeMouse();
    check(!SDL_GetWindowRelativeMouseMode(window), "Blocking UI did not release relative mode");
    input.invalidateContext();
    check(input.updateCapture(true) == CaptureStatus::Waiting, "Blocking UI exit skipped transition");
    check(SDL_GetWindowRelativeMouseMode(window), "Relative mode did not resume after blocking UI");
    check(input.updateCapture(true) == CaptureStatus::Ready, "Blocking UI exit left input unready");

    SDL_Event focus{};
    focus.type = SDL_EVENT_WINDOW_FOCUS_LOST;
    focus.window.windowID = input.windowId() + 1;
    input.handleEvent(focus, false);
    check(input.ready(), "Another window's focus event invalidated input");
    focus.window.windowID = input.windowId();
    input.handleEvent(focus, false);
    check(!input.ready(), "Focus event did not immediately invalidate input");

    Window other(SDL_CreateWindow("Other Vortex test window", 80, 80, 0), SDL_DestroyWindow);
    check(other && SDL_GetKeyboardFocus() == other.get(), "Dummy driver did not move focus to the second window");
    check(input.updateCapture(true) == CaptureStatus::Waiting, "Unfocused capture was ready");
    check(!SDL_GetWindowRelativeMouseMode(window), "Focus loss left relative mode enabled");
    other.reset();
    SDL_HideWindow(window);
    SDL_ShowWindow(window);
    check(SDL_GetKeyboardFocus() == window, "Dummy driver did not restore focus");
    focus.type = SDL_EVENT_WINDOW_FOCUS_GAINED;
    input.handleEvent(focus, false);
    check(input.updateCapture(true) == CaptureStatus::Waiting, "Focus gain did not discard the transition frame");
    check(input.updateCapture(true) == CaptureStatus::Ready, "Capture did not recover after focus gain");
}
} // namespace

int main()
{
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::cerr << "SDL dummy video unavailable (" << SDL_GetError() << ")\n";
        return 77;
    }
    try {
        check(!vortex::input::secondaryFunctionHeld(), "Dummy video reported a physical Fn modifier");
        Window window(SDL_CreateWindow("Vortex input test", 80, 80, 0), SDL_DestroyWindow);
        if (!window || SDL_GetKeyboardFocus() != window.get() ||
            !SDL_SetWindowRelativeMouseMode(window.get(), true)) {
            std::cerr << "Focused SDL relative capture unavailable (" << SDL_GetError() << ")\n";
            window.reset();
            SDL_Quit();
            return 77;
        }
        check(SDL_SetWindowRelativeMouseMode(window.get(), false), "Relative mode setup could not reset");
        testCapture(window.get());
        check(!SDL_GetWindowRelativeMouseMode(window.get()), "Input destruction did not release capture");
        testText(window.get());
        testModal(SDL_GetWindowID(window.get()));
        testPlayback(SDL_GetWindowID(window.get()));
        testTimed(window.get());
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        SDL_Quit();
        return 1;
    }
    SDL_Quit();
}
