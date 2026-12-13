#pragma once

#include "vortex/core/geometry/box_contact.h"
#include "vortex/core/geometry/opening_geometry.h"
#include "vortex/core/math/tabulated_angle.h"
#include "vortex/world/actor_motion.h"
#include "vortex/world/navigation.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <vector>

namespace vortex {

// A directed portal, defined in unsigned local units relative to a region
// origin, identical for all faces in that region. An empty index means an
// ordinary crossing without moving geometry.
// The decoder selects automatic requests and authorization for each face.
struct OpeningPortal {
    Point origin;
    std::uint16_t ax,ay,bx,by;
    std::optional<std::size_t> stateIndex{};
    bool automatic=true,permitted=true;

    bool degenerate() const { return ax==bx && ay==by; }
    std::optional<double> crossing(Point start,Point motion) const {
        return forwardCrossing({origin.x+ax,origin.y+ay},{origin.x+bx,origin.y+by},start,motion);
    }
};

// All distances are integral local units. The endpoint window is a square
// around the proposal. The request box spans [-distance,distance] on the
// normal and [0,width] on the tangent. Inset and skin define the open corridor.
struct OpeningClearance {
    int window,distance,width,inset,centeringStep,skin,axialMargin,diagonalMargin;
};
struct OpeningTransit {
    PassageResult movement;
    bool denied; // An automatic request was attempted without authorization.
};

// Optional signed-word portal convention. Cosines span a full turn at the
// supplied scale, octant angles cover ratios 0..1. Borrow immutable tables
// for this object's lifetime. World points round to nearest local integers
// (ties away from zero), differences wrap to signed words, rotations floor.
// Nonfinite or out-of-range local coordinates (outside signed 32-bit) throw
// during conversion. Each populated stateIndex must index the supplied table.
// Queries are synchronous. Serialize state edits and keep graph and geometry
// stable for the call. See tests/vortex/opening_system.cpp.
template<int Scale,std::size_t Turn,std::size_t Ratios>
class TabulatedPassages {
    static_assert(Scale>0 && Scale<=32767 && Turn>=4 && Turn%4==0 && Turn<=65536);
    struct AllBound { bool operator()(std::size_t) const { return true; } };
public:
    constexpr TabulatedPassages(OpeningPhases phases,OpeningClearance c,
                                const std::array<int,Turn>& cosine,const std::array<unsigned,Ratios>& octant)
        : phases_(phases),c_(c),cosine_(cosine),octant_(octant) {
        for (auto n:{c.window,c.distance,c.width,c.inset,c.centeringStep,c.skin,c.axialMargin,c.diagonalMargin})
            if (n<0 || n>32767) throw std::invalid_argument("Invalid opening clearance");
        if (2*(c.inset+c.skin)>c.width || c.distance+c.skin>32767)
            throw std::invalid_argument("Empty opening corridor");
        for (auto v:cosine) if (v < -Scale || v>Scale) throw std::invalid_argument("Invalid cosine");
        for (auto a:octant) if (a>Turn/4) throw std::invalid_argument("Invalid angle");
    }

    // Request on a genuine approach from the source side. A request at the
    // peak leaves the return stroke free to start. Retain the opening while
    // passing through the request box, including a proposal across the face.
    // The optional bound(index) predicate selects recognized moving faces.
    template<class Bound=AllBound>
    bool approach(const OpeningPortal& face,Point before,Point proposed,
                  std::vector<std::uint16_t>& states,Bound bound={}) const {
        if (!face.stateIndex || !face.automatic || !face.permitted || face.degenerate()) return false;
        auto& state=states.at(*face.stateIndex);
        const auto next=position(face,proposed);
        if (!inWindow(face,next)) return false;
        const auto p=project(face,position(face,before),next);
        if (!p.near || p.next.normal>=p.old.normal || p.old.normal<0 ||
            !bound(*face.stateIndex) || !phases_.request(state,true,false)) return false;
        if (phases_.passable(state) && p.old.normal<=c_.distance && p.next.normal>=-c_.distance)
            phases_.hold(state);
        return true;
    }

    // Correct only normal clearance. An active approach stops at the
    // clearance line without requiring a crossing or adjusting the tangent.
    template<class Bound=AllBound>
    void constrain(const OpeningPortal& face,Point before,Point& proposed,
                   const std::vector<std::uint16_t>& states,int clearance,bool approachMode,Bound bound={}) const {
        if (!face.stateIndex || face.degenerate()) return;
        const auto state=states.at(*face.stateIndex);
        if (phases_.passable(state)) return;
        if (clearance<0 || clearance>32767-c_.skin) throw std::invalid_argument("Invalid clearance");
        const auto next=position(face,proposed);
        if (!inWindow(face,next)) return;
        const auto p=project(face,position(face,before),next);
        if (approachMode && (!p.near || p.next.normal<0)) return;
        const bool active=approachMode && phases_.active(state);
        if ((!active && !p.hits(clearance)) || !bound(*face.stateIndex)) return;
        const auto corrected=unproject(face,p.rotation,{clearance+(active ? 0 : c_.skin),p.next.tangent});
        proposed={face.origin.x+corrected.x,face.origin.y+corrected.y};
    }

    // Resolve a complete movement proposal in source link order. neighbors
    // returns a borrowed sequence of destination IDs. decode(region,index)
    // returns an optional OpeningPortal. Missing faces and invalid destinations
    // are skipped. A present stateIndex must index states. facing(angle) selects
    // a request from the edge heading in table units. Requests precede the
    // precise crossing veto and persist even on rollback. A successful crossing
    // updates the region after checking later links on the same segment.
    template<class Regions,class Neighbors,class Decode,class Facing,class Bound=AllBound>
    OpeningTransit traverse(Point start,Point proposed,std::size_t from,const Regions& regions,
                            std::vector<std::uint16_t>& states,Neighbors neighbors,Decode decode,
                            Facing facing,Bound bound={}) const {
        const auto& region=regions.at(from);
        const auto& links=neighbors(region);
        const auto blockedAhead = [&](std::size_t destination, double after, Point motion) {
            return navigation::blockedAlongSegment(regions.size(), destination, after,
                [&](auto node) { return neighbors(regions[node]).size(); },
                [&](auto node, auto index) -> std::optional<navigation::Crossing> {
                    const auto next = decode(regions[node], index);
                    if (!next) return {};
                    const auto fraction = next->crossing(start, motion);
                    if (!fraction) return {};
                    return navigation::Crossing{neighbors(regions[node])[index], *fraction};
                },
                [&](auto node, auto index) {
                    const auto next = decode(regions[node], index);
                    return next && next->stateIndex && !phases_.passable(states.at(*next->stateIndex)) &&
                           bound(*next->stateIndex);
                });
        };

        bool denied=false;
        std::optional<Position> previous;
        Position candidate{};
        const auto movement=resolvePassages(start,proposed,from,links,links.size(),[&](auto i,Point& point) {
            const auto face=decode(region,i);
            if (!face || face->degenerate() || links[i]>=regions.size()) return PassageChoice::proceed;
            if (!previous) {
                previous=position(*face,start);
                candidate=position(*face,point);
            }
            auto* state=face->stateIndex && bound(*face->stateIndex) ? &states.at(*face->stateIndex) : nullptr;
            const bool nearby=!state || inWindow(*face,candidate);
            Projection p{};
            if (nearby) {
                p=project(*face,*previous,candidate);
                if (state && p.near && face->automatic && facing(p.angle))
                    denied|=!phases_.request(*state,face->permitted);
            }

            const Point motion{point.x-start.x,point.y-start.y};
            const bool passable=!state || phases_.passable(*state);
            if (const auto hit = face->crossing(start, motion)) {
                if (!passable || blockedAhead(links[i], *hit, motion)) return PassageChoice::reject;
            }
            if (!nearby) return PassageChoice::proceed;
            if (!state) {
                const bool crossed = p.old.normal >= 0 && p.next.normal < 0 &&
                                     p.next.tangent >= 0 && p.next.tangent <= p.extent;
                return crossed ? PassageChoice::cross : PassageChoice::proceed;
            }
            if (!p.near) return PassageChoice::proceed;
            return adjustPassage(*face, p, *state, passable, candidate, point);
        });
        return {movement,denied};
    }
private:
    struct Position { int x,y; };
    struct Local { int normal,tangent; };
    struct Projection {
        Local old,next;
        int angle,rotation,extent,margin;
        bool near;
        bool hits(int clearance) const {
            return crossesClearance(old.normal,old.tangent,next.normal,next.tangent,
                                    clearance,-margin,extent+margin);
        }
    };
    PassageChoice adjustPassage(const OpeningPortal& face, Projection p, std::uint16_t& state,
                               bool passable, Position& candidate, Point& point) const {
        bool preserveFraction = false;
        if (passable) {
            if (p.next.normal >= -c_.distance) phases_.hold(state);
            if (p.next.tangent < c_.inset) p.next.tangent = c_.inset + c_.skin;
            else if (p.next.tangent > c_.width - c_.inset) p.next.tangent = c_.width - c_.inset - c_.skin;
            else preserveFraction = true;
        } else if (p.next.normal >= 0 && phases_.active(state)) {
            p.next.tangent += std::clamp(c_.width / 2 - p.next.tangent, -c_.centeringStep, c_.centeringStep);
            p.next.normal = c_.distance;
        } else if (p.next.normal >= 0 && p.hits(c_.distance)) {
            p.next.normal = c_.distance + c_.skin;
        } else {
            return PassageChoice::proceed;
        }

        const auto prior = candidate;
        candidate = unproject(face, p.rotation, p.next);
        if (preserveFraction) {
            point.x += word(candidate.x - prior.x);
            point.y += word(candidate.y - prior.y);
        } else {
            point = {face.origin.x + candidate.x, face.origin.y + candidate.y};
        }
        return p.next.normal < 0 ? PassageChoice::cross : PassageChoice::proceed;
    }

    static int word(std::int64_t n) {
        const auto bits=std::uint16_t(n);
        return bits<0x8000 ? int(bits) : int(bits)-65536;
    }
    Local rotate(int x,int y,int angle) const {
        // The constructor validates every coefficient against the signed-word scale.
        const auto cosine = static_cast<std::int16_t>(cosine_[angle]);
        const auto sine = static_cast<std::int16_t>(cosine_[(angle + 3 * Turn / 4) % Turn]);
        const auto p = math::rotateFixed<Scale>(x, y, cosine, sine);
        return {word(p[0]),word(p[1])};
    }
    Position unproject(const OpeningPortal& f,int rotation,Local p) const {
        const auto q=rotate(p.normal,p.tangent,(Turn-rotation)%Turn);
        return {word(q.normal+f.ax),word(q.tangent+f.ay)};
    }
    static Position position(const OpeningPortal& face,Point p) {
        const double x=p.x-face.origin.x,y=p.y-face.origin.y;
        if (!(x>=INT32_MIN && x<=INT32_MAX && y>=INT32_MIN && y<=INT32_MAX))
            throw std::invalid_argument("Invalid portal position");
        return {word(std::lround(x)),word(std::lround(y))};
    }
    bool inWindow(const OpeningPortal& f,Position p) const {
        const double r=c_.window;
        const BoxBounds window{{p.x-r,p.y-r},{p.x+r,p.y+r}};
        return window.contains({double(f.ax),double(f.ay)}) && window.contains({double(f.bx),double(f.by)});
    }
    Projection project(const OpeningPortal& f,Position before,Position proposed) const {
        const int dx=word(f.bx-f.ax),dy=word(f.by-f.ay);
        const int angle=math::tabulatedAngle(dx,dy,octant_,Turn/4);
        const int rotation=(Turn+Turn/4-angle)%Turn;
        const auto old=rotate(word(before.x-f.ax),word(before.y-f.ay),rotation);
        const auto next=rotate(word(proposed.x-f.ax),word(proposed.y-f.ay),rotation);
        const double d=c_.distance;
        const bool near=BoxBounds{{-d,0},{d,double(c_.width)}}.overlapsMotion(
            {double(old.normal),double(old.tangent)},{double(next.normal),double(next.tangent)});
        return {old,next,angle,rotation,rotate(dx,dy,rotation).tangent,
                dx==0 || dy==0 ? c_.axialMargin : c_.diagonalMargin,near};
    }

    OpeningPhases phases_;
    OpeningClearance c_;
    const std::array<int,Turn>& cosine_;
    const std::array<unsigned,Ratios>& octant_;
};
}
