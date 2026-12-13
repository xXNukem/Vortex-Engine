#pragma once
#include "vortex/core/frame_sequence.h"
#include "vortex/core/geometry/box_contact.h"
#include "vortex/core/geometry/incremental_line.h"
#include "vortex/core/geometry/neighborhood.h"
#include "vortex/core/geometry/slide.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <optional>
#include <stdexcept>
#include <type_traits>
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
// sampled leaves the phase to an independent clock, tick also animates a
// turn-only order, attempt requires a movement probe and displacement
// requires an effective change of position. Every GridMove repetition
// probes occupancy, including a stationary command. A RegionActorOrder
// without a distance or with a steering veto skips the movement probe.
enum class PhaseTrigger { sampled, attempt, displacement, tick };

namespace actor_detail {
inline bool advancesPhase(PhaseTrigger trigger, bool attempted, bool displaced) {
    return trigger == PhaseTrigger::tick || (trigger == PhaseTrigger::attempt && attempted) ||
           (trigger == PhaseTrigger::displacement && displaced);
}
}

struct GridMoveResult {
    ActorContact contact{};
    GridPosition contactPosition{};
    unsigned completed{},phaseSteps{};
    GridActorPose pose{};
};

// Borrow a row-major occupation table (-1 vacant). The storage must outlive
// the view, keep its dimensions and remain immutable during each query.
// World positions are nonnegative integers. See tests/vortex/actor_system.cpp.
class GridOccupancy {
public:
    GridOccupancy(int width,int height,int units,const std::vector<int>& occupants)
        : width_(width),height_(height),units_(units),occupants_(occupants) {
        if (width<=0 || height<=0 || units<=0 || width>std::numeric_limits<int>::max()/height ||
            occupants.size()!=std::size_t(width)*std::size_t(height)) throw std::invalid_argument("Invalid actor grid");
    }
    GridOccupancy(int,int,int,const std::vector<int>&&)=delete;
    // Square proximity in cells around a world position.
    bool occupiedNear(GridPosition position,int radius) const {
        const int from=cell(position);
        if (from<0) return false;
        return anyNeighbor(width_,height_,from%width_,from/width_,radius,true,
            [&](int x, int y) {
                const auto row = std::size_t(y) * std::size_t(width_);
                return occupants_[row + std::size_t(x)] >= 0;
            });
    }
    // First eligible actor in row-major order inside a closed square of
    // radius world units. position(id) returns an optional world position,
    // empty for an excluded record. A vacated cell is ignored during motion.
    template<class Position>
    std::optional<int> firstWithin(std::int64_t x,std::int64_t y,int radius,Position position,
                                   int vacated=-1) const {
        if (radius<0) throw std::invalid_argument("Negative actor contact radius");
        if (x<0 || y<0 || x/units_>=width_ || y/units_>=height_) return {};
        const auto cells=radius/units_+int(radius%units_!=0);
        std::optional<int> found;
        anyNeighbor(width_,height_,x/units_,y/units_,cells,true,[&](int col,int row) {
            const int index=row*width_+col;
            const int id=occupants_[std::size_t(index)];
            if (index==vacated || id<0) return false;
            const auto candidate=position(id);
            if (!candidate || std::abs(x-candidate->x)>radius || std::abs(y-candidate->y)>radius) return false;
            found=id;
            return true;
        });
        return found;
    }
protected:
    int cell(GridPosition p) const {
        if (p.x<0 || p.y<0 || p.x/units_>=width_ || p.y/units_>=height_) return -1;
        return p.y/units_*width_+p.x/units_;
    }
    int width_,height_,units_;
    const std::vector<int>& occupants_;
};

// Exclusive synchronous access to the borrowed table. Claim requires a
// vacant cell. Place and release are authoritative writes for native records.
class ActorGrid : public GridOccupancy {
public:
    ActorGrid(int width,int height,int units,std::vector<int>& occupants)
        : GridOccupancy(width,height,units,occupants),cells_(occupants) {}
    bool claim(int id,GridPosition position) {
        const int to=cell(position);
        if (id<0 || to<0 || occupants_[std::size_t(to)]>=0) return false;
        cells_[std::size_t(to)]=id;
        return true;
    }
    void release(GridPosition position) {
        const int index=cell(position);
        if (index<0) throw std::out_of_range("Actor outside grid");
        cells_[std::size_t(index)]=-1;
    }
    void place(int id,std::optional<GridPosition> old,GridPosition position) {
        const int to=cell(position);
        if (to<0) throw std::out_of_range("Actor outside grid");
        if (id<0) throw std::invalid_argument("Negative actor id");
        if (old) release(*old);
        cells_[std::size_t(to)]=id;
    }
    // Each repetition commits both axes together. Native steps up to a cell
    // probe each tentative axis once. Longer steps additionally test each
    // traversed cell in travel order, including staggered diagonal crossings.
    // A veto rolls back this repetition. Publish runs after heading, occupancy
    // and phase, also on the veto. The caller owns the source cell. Policies
    // must not mutate the table. A correction outside the grid counts as
    // terrain contact. Invalid commands throw invalid_argument.
    // Zero repetitions select the optional heading but neither probe nor
    // publish. Callback failures keep the last committed placement.
    template<class Passage,class Occupied,class Publish>
    GridMoveResult move(int id,GridActorPose& actor,GridMove order,Passage passage,Occupied occupied,
                        PhaseTrigger animation,unsigned frames,Publish publish) {
        if (id<0 || order.step<0 || (animation!=PhaseTrigger::sampled && (!frames || actor.phase>=frames)))
            throw std::invalid_argument("Invalid actor move");
        IncrementalLine line(order.yFirst ? order.dy : order.dx,order.yFirst ? order.dx : order.dy);
        if (order.heading) actor.heading=*order.heading;
        GridMoveResult result;
        for (unsigned i=0;i<order.repetitions;++i) {
            const auto before=actor.position;
            auto next=before;
            result.contact = probeStep(next, line, order, passage, occupied);
            const bool accepted = result.contact == ActorContact::none;
            if (accepted) {
                place(id, before, next);
                actor.position = next;
                ++result.completed;
            }
            const bool displaced = accepted && (next.x != before.x || next.y != before.y);
            if (actor_detail::advancesPhase(animation, true, displaced)) {
                actor.phase=stepLoop(actor.phase,frames);
                ++result.phaseSteps;
            }
            publish(actor);
            if (!accepted) {
                result.contactPosition = next;
                break;
            }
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
    // Keep the attempted position for contact reporting. Only move() commits it.
    template<class Passage, class Occupied>
    ActorContact probeStep(GridPosition& next, IncrementalLine& line, const GridMove& order,
                           Passage& passage, Occupied& occupied) const {
        const int from = cell(next);
        if (from < 0) throw std::out_of_range("Actor outside grid");
        int sx = 0, sy = 0;
        bool yFirst = false;
        line.advance([&](bool secondary, int sign) {
            const bool vertical = secondary != order.yFirst;
            if (!sx && !sy) yFirst = vertical;
            (vertical ? sy : sx) = sign;
            return true;
        });

        int remaining = order.step;
        do {
            int stride = remaining;
            if (order.step > units_) {
                if (sx) stride = std::min(stride, toNextCell(next.x, sx));
                if (sy) stride = std::min(stride, toNextCell(next.y, sy));
            }
            const auto probe = [&](bool vertical) {
                const int sign = vertical ? sy : sx;
                if (!sign) return true;
                auto& axis = vertical ? next.y : next.x;
                const auto attempt = std::int64_t(axis) + sign * std::int64_t(stride);
                if (attempt < std::numeric_limits<int>::min() || attempt > std::numeric_limits<int>::max())
                    return false;
                axis = static_cast<int>(attempt);
                return cell(next) >= 0 && passage(next, vertical, sign);
            };
            if (!probe(yFirst) || !probe(!yFirst)) return ActorContact::terrain;
            const int to = cell(next);
            if (to < 0) return ActorContact::terrain;
            if ((to != from && occupants_[std::size_t(to)] >= 0) || occupied(next, from))
                return ActorContact::occupied;
            remaining -= stride;
        } while (remaining);
        return ActorContact::none;
    }

    int toNextCell(int coordinate,int sign) const {
        const int offset=coordinate%units_;
        return sign>0 ? units_-offset : offset+1;
    }
    std::vector<int>& cells_;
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

// Recheck static geometry only when a post-sweep constraint changed the
// original proposal. Reuse the same contact settings and motion origin.
inline Point resweepActor(const std::vector<Segment>& walls,Point start,Point swept,Point corrected,
                          SlideSettings settings) {
    if (corrected.x==swept.x && corrected.y==swept.y) return swept;
    return slideCircle(walls,start,{corrected.x-start.x,corrected.y-start.y},settings);
}

// Post-sweep actor boxes. Query optional bounds by index, apply each entry
// in order with the wall skin, then recheck the corrected path against walls.
// Borrow geometry through return. No eligible entries preserve swept exactly.
template<class Bounds>
Point resolveActorBoxes(const std::vector<Segment>& walls,Point start,Point swept,SlideSettings settings,
                        std::size_t count,BoxBoundary boundary,Bounds bounds) {
    const auto corrected=resolveBoxEntries(start,swept,count,boundary,bounds,
                                            [](std::size_t,BoxFace){},settings.skin);
    return resweepActor(walls,start,swept,corrected,settings);
}

// Sweep static geometry, apply ordered portal clearances to the resulting
// proposal, and sweep the corrected path again if any portal displaced it.
template<class Correct>
Point sweepActor(const std::vector<Segment>& walls,Point start,Point motion,SlideSettings settings,
                 std::size_t connections,Correct correct) {
    const auto swept=slideCircle(walls,start,motion,settings);
    auto next=swept;
    for (std::size_t i=0;i<connections;++i) correct(i,next);
    return resweepActor(walls,start,swept,next,settings);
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
