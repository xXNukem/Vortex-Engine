#pragma once

#include "vortex/core/geometry/opening_geometry.h"
#include "vortex/core/geometry/vertical_range.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// Portable, opt-in. Coordinates and velocities use world units and seconds,
// angles are radians. The caller owns configurations, clocks and obstacles.
// Serialize mutation. Pure pose/contact queries can run concurrently.
// See docs/mechanisms.md and tests/vortex/mechanisms.cpp.
namespace vortex::world {
enum class Motion { horizontal, vertical, splitHorizontal, splitVertical, hinge, translation, sequence };
enum class Phase { closed, opening, open, closing, locked, obstructed };
enum class Response { stop, reverse, ignore };
enum class Trigger { manual, proximity, external, control };
enum class Order { open, close, toggle };

struct Mechanism {
    double openingRate = 1, closingRate = 1; // Fractions of full travel per second.
    double maximum = 1, wait = 2, initial = 0;
    bool automatic = false, locked = false;
    bool manual = true, proximity = false, external = true;
    double radius = 96;
    std::string condition{};
    std::uint64_t group = 0; // Zero means independent.
    Response response = Response::reverse;
    Phase state = Phase::closed;

    bool valid() const {
        return openingRate > 0 && openingRate <= 1000 && closingRate > 0 && closingRate <= 1000 &&
            maximum > 0 && maximum <= 1 && initial >= 0 && initial <= maximum &&
            wait >= 0 && wait <= 86400 && radius >= 0 && radius <= 1e9 && condition.size() <= 256 &&
            response >= Response::stop && response <= Response::ignore &&
            state >= Phase::closed && state <= Phase::obstructed;
    }
};

struct Playback {
    double fraction = 0, held = 0;
    Phase state = Phase::closed;
    bool target = false, paused = false;

    void reset(const Mechanism& m) {
        fraction = m.initial;
        held = 0;
        paused = false;
        state = m.locked ? Phase::locked : m.state;
        target = state == Phase::open || state == Phase::opening;
    }
    void seek(const Mechanism& m,double value) {
        if (!std::isfinite(value)) return;
        fraction = std::clamp(value,0.,m.maximum);
        held = 0;
        target = fraction > 0;
        state = fraction >= m.maximum ? Phase::open : target ? Phase::opening :
                m.locked ? Phase::locked : Phase::closed;
    }
    bool request(const Mechanism& m,Order order,Trigger source,bool granted = false) {
        if ((source == Trigger::manual && !m.manual) || (source == Trigger::proximity && !m.proximity) ||
            (source == Trigger::external && !m.external)) return false;
        const bool open = order == Order::toggle ? !target : order == Order::open;
        if (open && !granted && (m.locked || m.state == Phase::locked || !m.condition.empty())) {
            state = Phase::locked;
            return false;
        }
        target = open;
        held = 0;
        state = target ? (fraction >= m.maximum ? Phase::open : Phase::opening)
                       : (fraction <= 0 ? Phase::closed : Phase::closing);
        return true;
    }

    // The blocking predicate covers the whole proposed interval. A stop
    // retries on subsequent updates. A reversal preserves the last safe pose.
    template<class Blocked>
    void advance(const Mechanism& m,double dt,Blocked blocked) {
        if (paused || !(dt > 0) || !std::isfinite(dt)) return;
        for (int step = 0; step < 3 && dt > 0; ++step) {
            if (state == Phase::open) {
                if (!m.automatic) return;
                const auto remaining = std::max(0.,m.wait-held);
                if (dt < remaining) { held += dt; return; }
                dt -= remaining;
                target = false;
                state = Phase::closing;
            }
            if (state != Phase::opening && state != Phase::closing && state != Phase::obstructed) return;
            const double speed = target ? m.openingRate : m.closingRate;
            const auto goal = target ? m.maximum : 0.;
            const auto duration = std::abs(goal-fraction)/speed;
            const auto next = dt >= duration ? goal : fraction+(target ? speed : -speed)*dt;
            if (m.response != Response::ignore && fraction != next && blocked(fraction,next)) {
                if (m.response == Response::reverse) target = !target;
                state = Phase::obstructed;
                return;
            }
            fraction = next;
            if (fraction != goal) {
                state = target ? Phase::opening : Phase::closing;
                return;
            }
            held = 0;
            state = target ? Phase::open : m.locked ? Phase::locked : Phase::closed;
            dt -= duration;
        }
    }
};

struct Door {
    Mechanism drive{};
    Segment frame{};
    double bottom = 0, top = 64, thickness = 0;
    Motion motion = Motion::horizontal;
    bool reverse = false;
    double distance = 0; // Zero selects the exact frame travel.
    double pivot = 0, angle = 1.5707963267948966;
    Point offset{};
    double lift = 0;
    double width() const { return std::hypot(frame.b.x-frame.a.x,frame.b.y-frame.a.y); }
    bool valid() const {
        const auto finite = [](Point p) { return std::abs(p.x) <= 1e12 && std::abs(p.y) <= 1e12; };
        return drive.valid() && motion >= Motion::horizontal && motion <= Motion::sequence &&
            finite(frame.a) && finite(frame.b) && width() > 1e-8 && VerticalRange{bottom,top}.valid() &&
            thickness >= 0 && thickness <= 1e6 && distance >= 0 && distance <= 1e9 &&
            pivot >= 0 && pivot <= 1 && std::abs(angle) <= 6.283185307179587 &&
            finite(offset) && std::abs(lift) <= 1e6 &&
            (motion != Motion::translation || VerticalRange{bottom+lift,top+lift}.valid());
    }
};

struct Leaf {
    Segment line;
    double bottom,top,thickness;
    double u = 0, span = 1, v = 0, height = 1;
    Point normal() const {
        const auto dx = line.b.x-line.a.x, dy = line.b.y-line.a.y;
        const auto length = std::hypot(dx,dy);
        return {-dy/length,dx/length};
    }
    std::array<Point,4> corners() const {
        const auto n = normal();
        const auto side = [&](Point p,double h) { return Point{p.x+n.x*h,p.y+n.y*h}; };
        const double half = thickness*.5;
        return {side(line.a,half),side(line.b,half),side(line.b,-half),side(line.a,-half)};
    }
};

struct Pose {
    std::array<Leaf,2> parts{};
    std::size_t count = 0;
    const Leaf* begin() const { return parts.data(); }
    const Leaf* end() const { return begin()+count; }
};

inline Pose pose(const Door& d,double fraction) {
    Pose result;
    const double t = std::clamp(fraction,0.,d.drive.maximum);
    Leaf leaf{d.frame,d.bottom,d.top,d.thickness};
    const auto push = [&] {
        if (leaf.top > leaf.bottom && (leaf.line.a.x != leaf.line.b.x || leaf.line.a.y != leaf.line.b.y))
            result.parts[result.count++] = leaf;
    };
    // An animated panel retains the full physical frame until clear.
    if (d.motion == Motion::sequence) {
        if (t < 1) push();
        return result;
    }
    if (d.motion == Motion::hinge || d.motion == Motion::translation) {
        if (d.motion == Motion::hinge) {
            const auto p = segmentPoint(d.frame.a,d.frame.b,d.pivot);
            const double angle = (d.reverse ? -1 : 1)*d.angle*t;
            const auto c = std::cos(angle), s = std::sin(angle);
            for (auto v : {&leaf.line.a,&leaf.line.b}) {
                const auto x = v->x-p.x, y = v->y-p.y;
                if (t) *v = {p.x+c*x-s*y,p.y+s*x+c*y};
            }
        } else {
            for (auto v : {&leaf.line.a,&leaf.line.b}) {
                v->x += d.offset.x*t;
                v->y += d.offset.y*t;
            }
            leaf.bottom += d.lift*t;
            leaf.top += d.lift*t;
        }
        push();
        return result;
    }
    const bool vertical = d.motion == Motion::vertical || d.motion == Motion::splitVertical;
    const bool split = d.motion == Motion::splitHorizontal || d.motion == Motion::splitVertical;
    const double size = split ? .5 : 1;
    const double travel = std::min(size,t*(d.distance ? d.distance/(vertical ? d.top-d.bottom : d.width()) : size));
    const double extent = size-travel;
    if (extent <= 0) return result;
    for (int i = 0; i < (split ? 2 : 1); ++i) {
        const bool positive = split ? i == 1 : !d.reverse;
        if (vertical) {
            const double h = d.top-d.bottom;
            leaf.bottom = positive ? d.top-h*extent : d.bottom;
            leaf.top = positive ? d.top : d.bottom+h*extent;
            leaf.v = positive ? size-extent : 1-size;
            leaf.height = extent;
        } else {
            leaf.line = retractedSegment(positive ? d.frame : Segment{d.frame.b,d.frame.a},extent);
            if (!positive) std::swap(leaf.line.a,leaf.line.b);
            leaf.u = positive ? (split ? .5 : 0) : 1-(split ? .5 : 0)-extent;
            leaf.span = extent;
        }
        push();
    }
    return result;
}

// A sequence covers [0,1). The open endpoint has no visible leaf.
inline std::size_t frameIndex(double fraction,std::size_t count) {
    if (!count || !(fraction > 0)) return 0;
    return fraction >= 1 ? count-1 : std::min(count-1,std::size_t(fraction*count));
}

struct Cylinder { Point center; double radius,bottom,top; };
inline bool overlaps(const Leaf& leaf,const Cylinder& body,double margin = 0) {
    if (body.bottom >= leaf.top+margin || body.top <= leaf.bottom-margin) return false;
    const auto n = leaf.normal();
    const auto dx = body.center.x-leaf.line.a.x, dy = body.center.y-leaf.line.a.y;
    const double x = dx*n.y-dy*n.x;
    const auto length = std::hypot(leaf.line.b.x-leaf.line.a.x,leaf.line.b.y-leaf.line.a.y);
    return std::hypot(x-std::clamp(x,0.,length),std::max(0.,std::abs(dx*n.x+dy*n.y)-leaf.thickness*.5))
        < body.radius+margin;
}

// Bound displacement from each midpoint by the translation or angular arc.
// Retraction is monotone. Subdivide only uncertain rigid motion intervals.
inline bool sweptContact(const Door& d,const Cylinder& body,double a,double b) {
    const auto touches = [&](double t,double margin) {
        for (auto& leaf : pose(d,t)) if (overlaps(leaf,body,margin)) return true;
        return false;
    };
    if (d.motion != Motion::hinge && d.motion != Motion::translation)
        return b < a && touches(b,0);
    const double bound = d.motion == Motion::hinge ? std::abs(d.angle)*(d.width()+d.thickness*.5)
        : std::hypot(d.offset.x,d.offset.y,d.lift);
    const auto visit = [&](auto& self,double lo,double hi,int depth) -> bool {
        const double mid = (lo+hi)*.5, margin = std::abs(hi-lo)*bound*.5;
        if (!touches(mid,margin)) return false;
        if (!depth || margin < 1e-5 || touches(mid,0)) return true;
        return self(self,lo,mid,depth-1) || self(self,mid,hi,depth-1);
    };
    return visit(visit,a,b,16);
}

inline void appendBarriers(const Pose& sample,double bottom,double top,std::vector<Segment>& out) {
    for (auto& leaf : sample) {
        if (top <= leaf.bottom || bottom >= leaf.top) continue;
        if (leaf.thickness == 0) out.push_back(leaf.line);
        else {
            const auto ring = leaf.corners();
            for (unsigned i = 0; i < 4; ++i) out.push_back({ring[i],ring[(i+1)%4]});
        }
    }
}
}

namespace vortex::world {
// Canonical directed sides. The end directions are independent of mirror UVs.
enum class LeafSide { front, back, endA, endB, top, bottom };
inline Segment leafEdge(const std::array<Point,4>& ring,LeafSide face) {
    switch (face) {
    case LeafSide::front:return {ring[3],ring[2]};
    case LeafSide::back:return {ring[1],ring[0]};
    case LeafSide::endA:return {ring[0],ring[3]};
    case LeafSide::endB:return {ring[2],ring[1]};
    default:return {};
    }
}
}
