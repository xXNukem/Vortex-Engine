#pragma once
#include "vortex/core/frame_sequence.h"
#include "vortex/core/geometry/slide.h"
#include "vortex/core/geometry/incremental_line.h"
#include "vortex/core/geometry/neighborhood.h"
#include <limits>
#include <optional>
#include <vector>

namespace vortex {
struct GridPosition { int x{},y{}; };
struct GridActorPose {
    GridPosition position;
    unsigned heading{},phase{};
};
struct GridMove {
    int dx,dy;                // Signed direction, in the actor's coordinate system.
    int step;                 // Coordinate units per accepted axis.
    unsigned repetitions;
    bool yFirst;              // Prioritize Y on equal components.
    std::optional<unsigned> heading{}; // Native orientation selected by the command.
};
enum class ActorContact { none, terrain, occupied };
enum class PhaseTrigger { sampled, attempt, displacement };
struct GridMoveResult {
    ActorContact contact{};
    GridPosition contactPosition{};
    unsigned completed{},phaseSteps{};
    GridActorPose pose{};
};

// A synchronous view of caller-owned row-major occupation (-1 means vacant).
// Positions use nonnegative integral world units. The table outlives the view.
// move commits both axes together, before attempting the next repetition.
// The axis query sees the tentative pose. The space query sees the vacated
// cell index. A successful placement may be mirrored into a native record.
class ActorGrid {
public:
    ActorGrid(int width,int height,int units,std::vector<int>& occupants)
        : width_(width),height_(height),units_(units),occupants_(occupants) {
        if (width<=0 || height<=0 || units<=0 || width>std::numeric_limits<int>::max()/height ||
            occupants.size()!=std::size_t(width)*height) throw std::invalid_argument("Invalid actor grid");
    }
    // Square proximity in cells around a world position.
    bool occupiedNear(GridPosition position,int radius) const {
        const int from=cell(position);
        if (from<0) return false;
        return anyNeighbor(width_,height_,from%width_,from/width_,radius,true,
            [&](int x,int y){return occupants_[y*width_+x]>=0;});
    }
    bool claim(int id,GridPosition position) {
        const int to=cell(position);
        if (id<0 || to<0 || occupants_[to]>=0) return false;
        occupants_[to]=id;
        return true;
    }
    // Authoritative placement for loading/relocating a native record. Use
    // claim to admit an actor only if vacant, and move for ordered collision.
    void place(int id,std::optional<GridPosition> old,GridPosition position) {
        const int to=cell(position);
        if (to<0) throw std::out_of_range("Actor outside grid");
        if (old) occupants_.at(cell(*old))=-1;
        occupants_[to]=id;
    }
    template<class Passage,class Occupied,class Publish>
    GridMoveResult move(int id,GridActorPose& actor,GridMove order,Passage passage,Occupied occupied,
                        PhaseTrigger animation,unsigned frames,Publish publish) {
        if (order.step<0 || (animation!=PhaseTrigger::sampled && (!frames || actor.phase>=frames)))
            throw std::invalid_argument("Invalid actor move");
        IncrementalLine line(order.yFirst ? order.dy : order.dx,order.yFirst ? order.dx : order.dy);
        if (order.heading) actor.heading=*order.heading;
        GridMoveResult result;
        for (unsigned i=0;i<order.repetitions;++i) {
            const auto before=actor.position;
            auto next=before;
            const int from=cell(before);
            if (from<0) throw std::out_of_range("Actor outside grid");
            const bool clear=line.advance([&](bool secondary,int sign) {
                const bool vertical=secondary!=order.yFirst;
                auto& axis=vertical ? next.y : next.x;
                const auto attempt=std::int64_t(axis)+sign*std::int64_t(order.step);
                if (attempt<std::numeric_limits<int>::min() || attempt>std::numeric_limits<int>::max()) return false;
                axis=static_cast<int>(attempt);
                return cell(next)>=0 && passage(next,vertical,sign);
            });
            const int to=cell(next);
            if (!clear) result.contact=ActorContact::terrain;
            else if ((to!=from && occupants_[to]>=0) || occupied(next,from))
                result.contact=ActorContact::occupied;
            const bool moved=result.contact==ActorContact::none;
            if (moved) {
                place(id,before,next);
                actor.position=next;
                ++result.completed;
            }
            if (animation==PhaseTrigger::attempt ||
                (animation==PhaseTrigger::displacement && moved && (next.x!=before.x || next.y!=before.y))) {
                actor.phase=stepLoop(actor.phase,frames);
                ++result.phaseSteps;
            }
            publish(actor);
            if (!moved) { result.contactPosition=next; break; }
        }
        result.pose=actor;
        return result;
    }
    template<class Passage,class Occupied>
    GridMoveResult move(int id,GridActorPose& actor,GridMove order,Passage passage,Occupied occupied,
                        PhaseTrigger animation,unsigned frames) {
        return move(id,actor,order,passage,occupied,animation,frames,[](const auto&){});
    }
private:
    int cell(GridPosition p) const {
        if (p.x<0 || p.y<0 || p.x/units_>=width_ || p.y/units_>=height_) return -1;
        return p.y/units_*width_+p.x/units_;
    }
    int width_,height_,units_;
    std::vector<int>& occupants_;
};

// One budgeted integer-line step with per-axis commits. The second probe
// uses the attempted first coordinate even when the first move was vetoed.
// A veto on a purely axial channel consumes the rest of that channel's budget.
template<class Coordinate,class Probe>
void advanceAxisChannel(IncrementalLine& line,bool yFirst,bool axial,Coordinate& x,Coordinate& y,
                        int dx,int dy,unsigned& remaining,Probe probe) {
    if (!remaining) return;
    --remaining;
    auto& first=yFirst ? y : x;
    auto& second=yFirst ? x : y;
    std::int64_t attempted=first;
    line.advance([&](bool secondary,int) {
        if (secondary) probe(!yFirst,second,attempted,yFirst ? dx : dy);
        else {
            attempted=probe(yFirst,first,second,yFirst ? dy : dx);
            if (axial && first!=attempted) remaining=0;
        }
        return true;
    });
}

// Two ordered motion channels may be followed by one environmental step on
// each iteration. Coordinates use native 32-bit grid units. Channel line
// cursors are borrowed so a heading retains its fractional axis error.
// A blocked axial channel retires early. The environmental query returns
// an optional axis displacement. Sample can stop on a game event.
struct MotionChannel { IncrementalLine& line; bool yFirst,axial; int dx,dy; unsigned remaining; };
struct AxisDisplacement { bool vertical; int delta; };
template<class Coordinate,class Passage>
std::int64_t attemptAxis(bool vertical,Coordinate& axis,std::int64_t cross,int delta,Passage passage) {
    static_assert(std::is_integral_v<Coordinate> && sizeof(Coordinate)<=4);
    const auto attempt=std::int64_t(axis)+delta;
    if (passage(vertical,attempt,cross,delta) && attempt>=std::numeric_limits<Coordinate>::min() &&
        attempt<=std::numeric_limits<Coordinate>::max()) axis=Coordinate(attempt);
    return attempt;
}
template<class Coordinate,class Passage,class Drift,class Sample>
void moveChannels(Coordinate& x,Coordinate& y,MotionChannel first,MotionChannel second,unsigned drift,
                  Passage passage,Drift environment,Sample sample) {
    const auto probe=[&](bool vertical,Coordinate& axis,std::int64_t cross,int delta) {
        return attemptAxis(vertical,axis,cross,delta,passage);
    };
    const auto step=[&](MotionChannel& c) {
        advanceAxisChannel(c.line,c.yFirst,c.axial,x,y,c.dx,c.dy,c.remaining,probe);
    };
    while (first.remaining || second.remaining || drift) {
        step(first);
        step(second);
        if (drift) {
            --drift;
            if (const auto move=environment(x,y))
                probe(move->vertical,move->vertical ? y : x,move->vertical ? x : y,move->delta);
            else if (!first.remaining && !second.remaining) drift=0;
        }
        if (!sample()) break;
    }
}

enum class PassageChoice { proceed,reject,cross };
struct PassageResult { Point position; std::size_t region; bool blocked; };
// Probe neighboring passages in source order. A policy can constrain the
// tentative point. The first veto rolls back the full displacement. The first
// crossing commits the adjusted point and the corresponding neighboring region.
template<class Neighbors,class Probe>
PassageResult resolvePassages(Point before,Point proposed,std::size_t region,const Neighbors& neighbors,
                              std::size_t faceCount,Probe probe) {
    const auto count=std::min(neighbors.size(),faceCount);
    for (std::size_t i=0;i<count;++i) {
        switch (probe(i,proposed)) {
        case PassageChoice::reject: return {before,region,true};
        case PassageChoice::cross: return {proposed,std::size_t(neighbors[i]),false};
        case PassageChoice::proceed: break;
        }
    }
    return {proposed,region,false};
}

// Sweep static geometry, apply ordered portal clearances to the resulting
// proposal, and sweep the corrected path again if any portal displaced it.
template<class Correct>
Point sweepActor(const std::vector<Segment>& walls,Point start,Point motion,SlideSettings settings,
                 std::size_t connections,Correct correct) {
    const auto swept=slideCircle(walls,start,motion,settings);
    auto next=swept;
    for (std::size_t i=0;i<connections;++i) correct(i,next);
    if (next.x!=swept.x || next.y!=swept.y)
        return slideCircle(walls,start,{next.x-start.x,next.y-start.y},settings);
    return next;
}

// Advance a swept proposal through a region lookup, object correction and
// final lookup. The caller chooses rounding before lookup and crossing policy.
// Commit receives only a valid corrected position and its final location.
template<class Point,class Region,class Locate,class Correct,class Commit>
bool placeInRegions(Point proposed,Region origin,bool allowCross,Locate locate,Correct correct,Commit commit) {
    auto location=locate(proposed,origin);
    if (!location || (!allowCross && location->sector!=origin)) return false;
    proposed=correct(proposed,location->sector);
    location=locate(proposed,location->sector);
    if (!location || (!allowCross && location->sector!=origin)) return false;
    commit(proposed,*location);
    return true;
}
struct RegionMoveResult {
    Point position; // Last committed world position, or start on a veto.
    bool committed{},constrained{},objectContact{};
};
// Sweep a displacement, resolve native portal clearance, quantize the proposal
// and locate it on each side of an object correction. A crossed-region veto
// preserves the original position. Object reactions run before the final
// location check. Native pose fields are published together through commit.
template<class Region,class Portal,class Quantize,class Locate,class Correct,class Commit>
RegionMoveResult moveInRegions(const std::vector<Segment>& walls,Point start,Point motion,SlideSettings settings,
        std::size_t portalCount,Portal portal,Region origin,bool allowCross,Quantize quantize,
        Locate locate,Correct correct,Commit commit) {
    const auto swept=sweepActor(walls,start,motion,settings,portalCount,portal);
    RegionMoveResult result{start,false,swept.x!=start.x+motion.x || swept.y!=start.y+motion.y,false};
    result.committed=placeInRegions(quantize(swept),origin,allowCross,locate,[&](Point p,auto region) {
        const auto next=correct(p,region);
        result.objectContact=next.x!=p.x || next.y!=p.y;
        return next;
    },[&](Point p,const auto& location) {
        commit(p,location);
        result.position=p;
    });
    return result;
}

}
