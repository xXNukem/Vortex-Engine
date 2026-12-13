#pragma once

#include "vortex/core/geometry/box_contact.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <stdexcept>
#include <utility>

namespace vortex::input {
// Portable logical input (Vortex::Core). Own one instance per control.
// Synchronous on the simulation thread. See tests/vortex/pointer.cpp.
struct ButtonState { bool held{},pressed{}; };
// One logical button, including a derived keyboard chord. A rejected down
// remains suppressed until release. A tap survives up until taken once.
class ButtonLatch {
public:
    bool update(bool down,bool accepted=true) {
        const bool edge=down && accepted && !held_ && !suppressed_;
        if (down && !accepted) suppress();
        if (!down) suppressed_=false;
        held_=down;
        if (edge) pressed_=true;
        return edge;
    }
    void suppress() { suppressed_=true; pressed_=false; }
    void reset(bool held=false) { held_=suppressed_=held; pressed_=false; }
    ButtonState take(bool enabled=true) {
        const bool pressed=std::exchange(pressed_,false);
        return {enabled && !suppressed_ && held_,enabled && !suppressed_ && pressed};
    }
private:
    bool held_{},pressed_{},suppressed_{};
};

// Apply bindings once per update after ButtonLatch or synthetic input.
// On entry and after suspend, ignore a held button until a new press or a
// release. A tap can trigger even if released within the batch. During a
// delay, remember presses only while held. Drive from one simulation thread.
enum class RepeatMode { press,held };
class ButtonRepeat {
public:
    void suspend() { blocked_=true;pending_=false; }
    unsigned remaining() const { return remaining_; }
    void cancelDelay() { remaining_=0; }
    // attempt() returns an optional number of complete updates to skip.
    // Rejection (empty optional) retries while held. Acceptance in press
    // mode consumes the edge, including across mode changes. Suspension
    // preserves the delay. The callback must not re-enter this binding.
    template<class Attempt>
    bool submit(ButtonState button,RepeatMode mode,Attempt attempt) {
        if (button.pressed) { blocked_=false;pending_=true; }
        else if (!button.held) { blocked_=false;pending_=false; }
        if (remaining_) { --remaining_;return false; }
        if (blocked_ || (mode==RepeatMode::press ? !pending_ : !button.held && !button.pressed))
            return false;
        const std::optional<unsigned> delay=attempt();
        if (!delay) return false;
        remaining_=*delay;
        if (mode==RepeatMode::press) suspend();
        return true;
    }
private:
    unsigned remaining_{};
    bool blocked_=true,pending_{};
};

// Accumulate relative motion in caller units between simulation samples.
// Signed truncation retains the sub-unit remainder. A positive integer period
// wraps the pending delta with fmod. Other periods throw invalid_argument.
// Non-finite deltas are ignored.
class RelativeAxis {
public:
    explicit RelativeAxis(int period) : period_(period) {
        if (period<=0) throw std::invalid_argument("Invalid relative axis period");
    }
    void reset() { pending_=0; }
    void add(double delta) {
        if (std::isfinite(delta)) pending_=std::fmod(pending_+delta,period_);
    }
    int take() {
        const int whole=int(pending_);
        pending_-=whole;
        return whole;
    }
private:
    int period_;
    double pending_{};
};

// First matching logical rectangle in publication order. The bounds callback
// supplies BoxBounds for each ordinal. Empty sets and misses return nullopt.
template<class Bounds>
std::optional<std::size_t> firstRegion(Point point,std::size_t count,Bounds bounds,
                                       BoxBoundary x=BoxBoundary::closed,BoxBoundary y=BoxBoundary::closed) {
    for (std::size_t i=0;i<count;++i)
        if (bounds(i).contains(point,x,y)) return i;
    return {};
}

template<class Area>
BoxBounds regionBounds(const Area& area) {
    return {{double(area.left),double(area.top)},{double(area.right),double(area.bottom)}};
}

// Integer-pixel variant. Borrow indexed records with left/top/right/bottom
// inclusive bounds for the call only. Fractional motion is truncated first.
template<class Areas>
std::optional<std::size_t> firstRegion(std::array<int,2> pixel,const Areas& areas) {
    return firstRegion({double(pixel[0]),double(pixel[1])},areas.size(),
                       [&](std::size_t i){return regionBounds(areas[i]);});
}

struct PointerTrigger {
    std::optional<unsigned> event; // no filter accepts all event codes
    bool releaseOnly{};
};
struct PointerLimits { float left,top,right,bottom; };

// Relative pointer in logical pixels, retaining fractional motion across
// updates. Invalid, inverted or non-int-representable limits throw at setup.
// A drag transition changes bounds on the next motion, never retroactively.
// A non-finite motion sample leaves the position unchanged.
class Pointer {
public:
    Pointer(float x,float y,PointerLimits normal,std::optional<PointerLimits> dragging={})
        : x_(x),y_(y),normal_(normal),drag_(dragging.value_or(normal)) {
        if (!valid(normal_) || !valid(drag_) || !regionBounds(normal_).contains({x,y}))
            throw std::invalid_argument("Invalid pointer bounds");
    }
    std::array<int,2> position() const { return {int(x_),int(y_)}; }
    bool dragging() const { return dragging_; }
    void drag(bool active) { dragging_=active; }
    std::array<int,2> move(float dx,float dy) {
        if (!std::isfinite(dx) || !std::isfinite(dy)) return position();
        const auto bounds=dragging_ ? drag_ : normal_;
        x_=std::clamp(x_+dx,bounds.left,bounds.right);
        y_=std::clamp(y_+dy,bounds.top,bounds.bottom);
        return position();
    }
    // Visit every overlapping match in order. Each record adds a PointerTrigger
    // named trigger to its inclusive bounds. Keep records stable throughout
    // dispatch. All handlers see the same hit position, even on a drag change.
    template<class Areas,class Handler>
    void dispatch(const Areas& areas,unsigned event,bool release,Handler handle) const {
        const Point pixel{std::trunc(x_),std::trunc(y_)};
        for (const auto& area:areas) {
            const auto& trigger=area.trigger;
            if ((trigger.releaseOnly && !release) || (trigger.event && *trigger.event!=event) ||
                !regionBounds(area).contains(pixel)) continue;
            handle(area);
        }
    }
private:
    static bool valid(PointerLimits bounds) {
        const auto box=regionBounds(bounds);
        return box.low.x<=box.high.x && box.low.y<=box.high.y &&
               box.low.x>=std::numeric_limits<int>::min() && box.low.y>=std::numeric_limits<int>::min() &&
               box.high.x<=std::numeric_limits<int>::max() && box.high.y<=std::numeric_limits<int>::max();
    }
    float x_,y_;
    PointerLimits normal_,drag_;
    bool dragging_{};
};
}
