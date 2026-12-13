#pragma once

#include "vortex/core/math/constants.h"
#include "vortex/core/math/heading.h"
#include "vortex/world/actor_motion.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <vector>

namespace vortex {

// World XY, zero-based indices, heading in configured units (+X toward +Y).
// The caller owns this pose, or translates it to/from an authoritative record
// once per order. A signed phase can address a sequence with a negative start.
// A raw heading may retain full turns until steering turns the actor. This
// also preserves the original displacement rounding on an unsteered impulse.
struct RegionActorPose {
    Point position{};
    std::size_t sector{},polygon{};
    unsigned heading{};
    int phase{};
    bool mirrored{};
};

struct ActorRegion {
    std::size_t sector{},polygon{};
    Point origin{}; // World origin of the sector, for sector-local rounding.
};

enum class PoseSampling { continuous, roundedBeforeLookup, roundedLocalOnCommit };
enum class MirrorOnWrap { never, forward, both };

struct MovementCycle {
    PhaseTrigger trigger{PhaseTrigger::sampled};
    int first{},limit{1}; // Half-open signed phase interval.
    unsigned stride{1};
    // A view direction in radians reverses playback within a quarter-turn
    // of the post-contact heading. Omit it for unconditional forward playback.
    std::optional<double> viewAngle{};
    MirrorOnWrap mirror{MirrorOnWrap::never};
};

struct RegionActorOrder {
    std::optional<double> distance; // Signed world units. Empty skips collision and placement.
    std::optional<Point> target{};  // Empty retains the initial heading.
    bool allowCross{true};
    MovementCycle cycle{};
};

struct RegionActorStep {
    RegionMoveResult motion{};
    bool attempted{},displaced{},advanced{},reversed{},wrapped{};
};

// A steering policy receives the absolute shortest arc, in heading units.
// Select the turn amount and whether to translate on this order.
struct ActorTurn { double amount; bool approach; };

namespace actor_detail {
struct FaceTarget {
    ActorTurn operator()(double arc) const { return {arc,true}; }
};
struct NoPortals {
    std::size_t count() const { return 0; }
    void operator()(std::size_t,Point&) const {}
};
struct NoObjects {
    Point operator()(Point candidate,std::size_t,unsigned&) const { return candidate; }
};
struct NoAttempt {
    void operator()(const RegionActorPose&) const {}
};
inline bool finitePoint(Point p) { return std::isfinite(p.x) && std::isfinite(p.y); }
}

// Stateless motion over borrowed walls. Keep geometry and all callbacks valid
// for the synchronous call. Serialize writes to one actor and to any shared
// occupancy. Tests and example usage in tests/vortex/actor_system.cpp.
struct RegionActorMotion {
    const std::vector<Segment>& walls;
    SlideSettings slide;
    unsigned turnUnits{360};
    PoseSampling sampling{PoseSampling::continuous};

    // Turn toward the target, notify the attempt, sweep, apply portal
    // clearances, locate, correct objects, locate again, commit and animate.
    // locate(point, preferred sector) returns optional<ActorRegion>. A missing
    // location or forbidden crossing rejects translation. A correction can
    // update heading even on a later veto. 'displacement' uses the published,
    // quantized position. The caller sees the final pose once on return.
    //
    // portals.count() and portals(index, candidate) expose ordered constraints.
    // correct(candidate, sector, heading&) returns the corrected world point.
    // attempt(const pose&) sees the steered pose before collision. Invalid
    // commands throw invalid_argument. Throws leave the input pose unchanged,
    // including callback failures, but do not undo callback side effects.
    template<class Locate,class Turn=actor_detail::FaceTarget,class Portals=actor_detail::NoPortals,
             class Correct=actor_detail::NoObjects,class Attempt=actor_detail::NoAttempt>
    RegionActorStep advance(RegionActorPose& pose,const RegionActorOrder& order,Locate locate,
                            Turn turn={},Portals portals={},Correct correct={},Attempt attempt={}) const {
        const auto& cycle=order.cycle;
        const auto period=std::int64_t(cycle.limit)-cycle.first;
        if (!turnUnits || !actor_detail::finitePoint(pose.position) ||
            (order.distance && !std::isfinite(*order.distance)) ||
            (order.target && !actor_detail::finitePoint(*order.target)) ||
            (cycle.trigger!=PhaseTrigger::sampled &&
                (pose.phase<cycle.first || pose.phase>=cycle.limit || !cycle.stride || cycle.stride>period ||
                 (cycle.viewAngle && !std::isfinite(*cycle.viewAngle)))))
            throw std::invalid_argument("Invalid region actor order");

        auto next=pose;
        RegionActorStep result{{pose.position}};
        const bool approach = !order.target || steer(next, *order.target, turn);
        if (approach && order.distance) {
            attempt(static_cast<const RegionActorPose&>(next));
            result.attempted=true;
            const auto movement=headingDisplacement(next.heading,turnUnits,*order.distance);
            const auto initialHeading=next.heading;
            result.motion=moveInRegions(walls,pose.position,movement,slide,portals.count(),portals,
                pose.sector,order.allowCross,[&](Point p) {
                    return sampling==PoseSampling::roundedBeforeLookup ? Point{std::round(p.x),std::round(p.y)} : p;
                },locate,[&](Point p,std::size_t sector) {
                    p=correct(p,sector,next.heading);
                    if (!actor_detail::finitePoint(p))
                        throw std::invalid_argument("Invalid actor correction");
                    return p;
                },[&](Point p,const ActorRegion& location) {
                    next.sector=location.sector;
                    next.polygon=location.polygon;
                    if (sampling==PoseSampling::roundedLocalOnCommit) {
                        p.x=location.origin.x+std::round(p.x-location.origin.x);
                        p.y=location.origin.y+std::round(p.y-location.origin.y);
                    }
                    if (!actor_detail::finitePoint(p))
                        throw std::invalid_argument("Invalid actor position");
                    next.position=p;
                });
            result.motion.position=next.position;
            result.motion.objectContact|=next.heading!=initialHeading;
            result.displaced=next.position.x!=pose.position.x || next.position.y!=pose.position.y;
        }

        if (actor_detail::advancesPhase(cycle.trigger, result.attempted, result.displaced))
            animate(next, cycle, period, result);
        pose = next;
        return result;
    }

private:
    template<class Turn>
    bool steer(RegionActorPose& next, Point goal, Turn& turn) const {
        const double halfTurn = turnUnits * .5;
        const double target = std::atan2(goal.y - next.position.y, goal.x - next.position.x)
                            * halfTurn / math::pi;
        const double arc = std::remainder(target - next.heading, turnUnits);
        const auto response = turn(std::abs(arc));
        if (!(response.amount >= 0 && response.amount <= turnUnits))
            throw std::invalid_argument("Invalid actor turn");
        if (response.amount > 0) {
            const auto angle = std::llround(next.heading + std::copysign(response.amount, arc));
            next.heading = unsigned((angle + turnUnits) % turnUnits);
        }
        return response.approach;
    }

    void animate(RegionActorPose& next, const MovementCycle& cycle, std::int64_t period,
                 RegionActorStep& result) const {
        const double halfTurn = turnUnits * .5;
        result.advanced = true;
        result.reversed = cycle.viewAngle &&
            std::abs(std::remainder(*cycle.viewAngle * halfTurn / math::pi - next.heading, turnUnits))
                < halfTurn * .5;
        const auto stride = std::int64_t(cycle.stride);
        auto phase = std::int64_t(next.phase) + (result.reversed ? -stride : stride);
        result.wrapped = phase < cycle.first || phase >= cycle.limit;
        if (result.wrapped) {
            phase += result.reversed ? period : -period;
            if (cycle.mirror == MirrorOnWrap::both ||
                (cycle.mirror == MirrorOnWrap::forward && !result.reversed))
                next.mirrored = !next.mirrored;
        }
        next.phase = int(phase);
    }
};
}
