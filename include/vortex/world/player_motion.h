#pragma once

#include "vortex/core/math/constants.h"
#include "vortex/world/actor_motion.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <stdexcept>
#include <vector>

namespace vortex {

// Continuous movement with discrete posture/stride samples. Units are world
// coordinates, seconds and radians. Forward is (cos,sin), right is (sin,-cos).
// turnRate is radians/second. Apply turnImpulse (e.g. pointer counts)
// multiplied by impulseScale in the same expression as the continuous turn.
struct PlanarInput { double forward,right,turnRate,turnImpulse,impulseScale{1}; };
struct WalkRate { double speed; unsigned phaseStep; };
struct WalkCycle { double interval,tolerance; unsigned length,restart; };
// Bind the caller's elapsed time in [0,interval), sample origin and phase.
// Preserve these values across partial intervals. Start with zero elapsed.
struct WalkState { double& elapsed; double& startX; double& startY; unsigned& phase; };

// Pose is a copyable record with double x, y and angle. Borrow the optional
// wall set while this view is in use, and serialize pose/clock writes.
// Callbacks run synchronously. See tests/vortex/actor_system.cpp.
template<class Pose>
struct PlanarMotion {
    using Constraint=std::function<void(const Pose&,Pose&)>;
    const std::vector<Segment>* walls{};
    SlideSettings slide{};

    // Apply the impulse once, normalize the input vector, sample speed per
    // subinterval, resolve the proposed XY, sweep walls, then apply final
    // constraints. Only actual displacement advances the cycle. Wrap discards
    // overshoot and counts one event. The tick policy runs after each sample.
    // Missing constraints or walls skip that stage. Invalid timing or cycles
    // or non-finite controls throw invalid_argument. If walls are provided,
    // slideCircle requires positive radius and a nonzero contact budget,
    // otherwise movement stops at its start. Rate and constraint callbacks
    // must supply finite values. Callback failures retain completed steps.
    template<class Rate,class Tick>
    unsigned advance(Pose& pose,WalkState state,PlanarInput input,double seconds,WalkCycle cycle,
                     Rate rate,Tick tick,const Constraint& propose={},const Constraint& constrain={}) const {
        if (!std::isfinite(seconds) || seconds<0 || !std::isfinite(cycle.interval) ||
            !std::isfinite(input.turnRate) || !std::isfinite(input.turnImpulse) ||
            !std::isfinite(input.impulseScale) || !std::isfinite(input.forward) || !std::isfinite(input.right) ||
            !(state.elapsed>=0 && state.elapsed<cycle.interval) ||
            !(cycle.tolerance>=0 && cycle.tolerance<cycle.interval) ||
            state.phase>=cycle.length || cycle.restart>=cycle.length)
            throw std::invalid_argument("Invalid walking interval");
        pose.angle=std::remainder(pose.angle+input.turnRate*seconds+
                                  input.turnImpulse*input.impulseScale,2*math::pi);
        const double magnitude=std::max(1.,std::hypot(input.forward,input.right));
        const double forward=input.forward/magnitude,right=input.right/magnitude;
        unsigned events=0;
        WalkRate current{};
        advanceTimedMotion(state.elapsed,seconds,cycle.interval,cycle.tolerance,[]{return true;},[&](double dt) {
            if (state.elapsed==0) { state.startX=pose.x; state.startY=pose.y; }
            const auto before=pose;
            current=rate();
            const auto c=std::cos(pose.angle),s=std::sin(pose.angle);
            const double distance=current.speed*dt;
            const Point delta{(c*forward+s*right)*distance,(s*forward-c*right)*distance};
            auto candidate=pose;
            candidate.x+=delta.x;
            candidate.y+=delta.y;
            const auto point=resolve(before,candidate,propose);
            pose.x=point.x;
            pose.y=point.y;
            if (constrain) constrain(before,pose);
        },[&] {
            if (pose.x!=state.startX || pose.y!=state.startY) {
                if (current.phaseStep>=cycle.length-state.phase) {
                    state.phase=cycle.restart;
                    ++events;
                } else state.phase+=current.phaseStep;
            }
            tick();
        });
        return events;
    }

    // A signed axial impulse shares the wall solver but translates the sample
    // origin by its accepted amount, excluding this movement from the stride.
    // A final constraint can then correct the pose independently.
    void impulse(Pose& pose,WalkState state,double distance,const Constraint& propose={},
                 const Constraint& constrain={}) const {
        if (!std::isfinite(distance)) throw std::invalid_argument("Invalid motion impulse");
        const auto before=pose;
        auto candidate=pose;
        candidate.x+=distance*std::cos(pose.angle);
        candidate.y+=distance*std::sin(pose.angle);
        const auto point=resolve(before,candidate,propose);
        state.startX+=point.x-pose.x;
        state.startY+=point.y-pose.y;
        pose.x=point.x;
        pose.y=point.y;
        if (constrain) constrain(before,pose);
    }
private:
    Point resolve(const Pose& before,Pose& candidate,const Constraint& propose) const {
        const Point start{before.x,before.y};
        if (propose) propose(before,candidate);
        if (!walls) return {candidate.x,candidate.y};
        return slideCircle(*walls,start,{candidate.x-start.x,candidate.y-start.y},slide);
    }
};

// An alternative to sampled gait. Count markers along accepted travel,
// including multiple crossings in a single update. First and repeat spacing
// use world units. The first comparison of each update uses distanceSlack,
// subsequent whole strides use cycleSlack in fractions of a stride.
// Keep one cursor per traveller, updated on the simulation thread.
class StrideCadence {
public:
    StrideCadence(double first,double repeat,double distanceSlack=0,double cycleSlack=0)
        : threshold_(first),spacing_(repeat),distanceSlack_(distanceSlack),cycleSlack_(cycleSlack) {
        if (!std::isfinite(first) || !std::isfinite(repeat) ||
            !(distanceSlack>=0 && distanceSlack<first && distanceSlack<repeat) ||
            !(cycleSlack>=0 && cycleSlack<1)) throw std::invalid_argument("Invalid stride spacing");
    }
    // Ignore nonpositive or nonfinite travel. A count beyond uint64 saturates.
    std::uint64_t advance(double distance) {
        if (!std::isfinite(distance) || distance<=0) return 0;
        const double total=travel_+distance;
        if (total+distanceSlack_<threshold_) { travel_=total; return 0; }
        const double beyond=std::max(0.,total-threshold_);
        threshold_=spacing_;
        const double extra=std::floor(beyond/spacing_+cycleSlack_);
        if (extra>=std::ldexp(1.,64)) {
            travel_=std::isfinite(beyond) ? std::fmod(beyond,spacing_) : 0;
            return std::numeric_limits<std::uint64_t>::max();
        }
        travel_=std::max(0.,beyond-extra*spacing_);
        return static_cast<std::uint64_t>(extra+1);
    }
    std::uint64_t advance(Point before,Point after) {
        return advance(std::hypot(after.x-before.x,after.y-before.y));
    }
private:
    double threshold_,spacing_,distanceSlack_,cycleSlack_,travel_{};
};

// Two fixed-point channels share the existing axis solver. Heading is a
// caller-defined key. The signed per-axis increments can reverse without
// restarting the fractional slope. yFirst selects equal-component priority.
struct ChannelOrder { unsigned heading,steps; int dx,dy; };
struct ChannelSlope { int x,y; bool yFirst; };

// Optional integer gait track. Each interval samples one offset. Crossing
// marker toggles the alternate flag, including multiple crossings in one
// update. Empty elapsed means rest: rewind phase, keep the fractional
// remainder and move the offset one unit toward rest. Zero means hold.
struct StrideTrack {
    std::optional<unsigned> elapsed;
    unsigned interval,marker;
    const int* offsets;
    unsigned length;
    int rest;
};

// One instance per moving actor. Keep the direction source stable per key,
// or resetDirections() when it changes. Hold the track shape constant until
// replacing the instance. The pose, offsets and callbacks are borrowed for
// advance() only. Use on the simulation thread. See actor_system.cpp.
class ChannelMotion {
public:
    explicit ChannelMotion(int initialOffset=0) : offset_(initialOffset) {}
    void resetDirections() { first_={}; second_={}; }
    int offset() const { return offset_; }
    bool alternate() const { return alternate_; }

    // Direction(key) supplies a ChannelSlope on a change of heading. The
    // passage, environment and sample callbacks follow moveChannels. A stop
    // ends traversal, then the supplied full gait interval is consumed.
    template<class Coordinate,class Direction,class Passage,class Drift,class Sample>
    void advance(Coordinate& x,Coordinate& y,ChannelOrder first,ChannelOrder second,unsigned drift,
                 Direction direction,Passage passage,Drift environment,Sample sample,
                 std::optional<StrideTrack> stride={}) {
        if (stride && (!stride->offsets || stride->marker>=stride->length ||
            phase_>=stride->length || remainder_>=stride->interval))
            throw std::invalid_argument("Invalid stride track");
        auto a=first_.prepare(first,direction);
        auto b=second_.prepare(second,direction);
        moveChannels(x,y,a,b,drift,passage,environment,sample);
        if (stride) animate(*stride);
    }
private:
    struct Cursor {
        std::optional<unsigned> heading;
        IncrementalLine line;
        bool yFirst{},axial{};
        template<class Direction>
        MotionChannel prepare(ChannelOrder order,Direction& direction) {
            if (heading!=order.heading) {
                const auto slope=direction(order.heading);
                yFirst=slope.yFirst;
                axial=!slope.x || !slope.y;
                line=IncrementalLine(yFirst ? slope.y : slope.x,yFirst ? slope.x : slope.y);
                heading=order.heading;
            }
            return {line,yFirst,axial,order.dx,order.dy,order.steps};
        }
    };
    void animate(StrideTrack stride) {
        if (!stride.elapsed) {
            phase_=0;
            offset_+=(stride.rest>offset_)-(stride.rest<offset_);
            return;
        }
        const auto ticks=std::uint64_t(remainder_)+*stride.elapsed;
        const auto steps=ticks/stride.interval;
        remainder_=unsigned(ticks%stride.interval);
        if (!steps) return;
        const auto sinceMarker=(std::uint64_t(phase_)+stride.length-stride.marker)%stride.length;
        if (((sinceMarker+steps)/stride.length)&1) alternate_=!alternate_;
        phase_=unsigned((phase_+steps)%stride.length);
        offset_=stride.offsets[phase_];
    }
    Cursor first_,second_;
    unsigned phase_{},remainder_{};
    bool alternate_{};
    int offset_;
};
}
