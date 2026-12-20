#pragma once
#include <vortex/world/mechanism.h>
#include <vortex/core/geometry/slide.h>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>
#include <vector>

namespace vortex::world {

// Optional planar walking against a piecewise-flat map. The caller supplies
// every boundary in stable order, a point-to-space query and a stable set of
// solid occupants EXCLUDING the moving body. Units are absolute world units,
// seconds and units/s². No camera, wall editor, clock or window dependencies.
struct WalkProfile {
    SlideSettings slide;
    double height, step;
};
// Directed collision face, independent of visual alpha and light response.
struct Panel {
    Point a, b;
    double lo, hi;
    unsigned material{};
    bool masked{};
};
struct WalkBoundary {
    Segment line;
    VerticalRange left, right;
    bool closed;
};
struct WalkState {
    Point xy;
    double lift = 0, downSpeed = 0;
};
enum class WalkBlock { none, invalid, clearance, wall, door, actor };
enum class Retry { none, xThenY, yThenX, lateral };
enum class Overlap { reject, escape };
enum class Occupancy { swept, endpoint };

// Tangency is allowed. Existing penetration can be resolved by moving out.
// For moving occupants supply the relative displacement in the frozen frame.
inline bool blocksPath(Point from, Point to, double radius, const Cylinder& other,
                       Occupancy policy = Occupancy::swept, Overlap recovery = Overlap::escape) {
    const auto c = other.center;
    const auto r = radius + other.radius;
    if (std::min(from.x, to.x) >= c.x + r || std::max(from.x, to.x) <= c.x - r ||
        std::min(from.y, to.y) >= c.y + r || std::max(from.y, to.y) <= c.y - r)
        return false;
    const auto distance = [&](Point p) {
        return std::hypot(p.x - c.x, p.y - c.y);
    };
    const auto initial = distance(from);
    if (initial < r && recovery == Overlap::escape) {
        if (policy == Occupancy::endpoint) return distance(to) < initial;
        return (to.x - from.x) * (from.x - c.x) + (to.y - from.y) * (from.y - c.y) < 0;
    }
    return distance(policy == Occupancy::endpoint ? to : closestSegmentPoint(from, to, c)) < r;
}
struct WalkResult {
    WalkState state;
    WalkBlock blocked;
    bool retried;
};

// Static geometry is copied at construction. Reconstruct for topology,
// space or profile changes. Poses are fixed for the duration of a step.
// Use one scratch vector per concurrent query. No borrowed data retained.
// This models a snapshot, not continuous animation of the door. Its own
// closing remains subject to world::sweptContact. See tests/vortex/walk_space.cpp.
class WalkSpace {
    WalkProfile profile_;
    std::vector<Segment> walls_;
    static bool finite(Point p) { return std::isfinite(p.x) && std::isfinite(p.y); }
    static bool intersects(const Cylinder& a, const Cylinder& b) {
        return a.bottom < b.top && b.bottom < a.top &&
               std::hypot(a.center.x - b.center.x, a.center.y - b.center.y) < a.radius + b.radius;
    }
    bool fits(VerticalRange s) const { return s.valid() && s.clearance() >= profile_.height; }
    Cylinder cylinder(const WalkState& s, VerticalRange r) const {
        const double z = r.floor + s.lift;
        return {s.xy, profile_.slide.radius, z, z + profile_.height};
    }

public:
    WalkSpace(WalkProfile profile, const std::vector<WalkBoundary>& edges) : profile_(profile) {
        const auto& s = profile.slide;
        const auto positive = [](double x) {
            return std::isfinite(x) && x > 0;
        };
        const auto nonnegative = [](double x) {
            return std::isfinite(x) && x >= 0;
        };
        if (!positive(profile.height) || !nonnegative(profile.step) || !positive(s.radius) ||
            !nonnegative(s.skin) || !s.maxContacts || !nonnegative(s.motionTolerance) ||
            !nonnegative(s.normalTolerance) || !nonnegative(s.approachTolerance))
            throw std::invalid_argument("Invalid walk profile");
        walls_.reserve(edges.size());
        for (const auto& e : edges) {
            if (!finite(e.line.a) || !finite(e.line.b) ||
                (!e.closed && (!e.left.valid() || !e.right.valid())))
                throw std::invalid_argument("Invalid walk boundary");
            if (e.closed || verticalOpening(e.left, e.right).clearance() < profile.height ||
                std::abs(e.left.floor - e.right.floor) > profile.step)
                walls_.push_back(e.line);
        }
    }

    // Test an explicit placement. Tangency is allowed. Valid occupied
    // cylinders and poses are borrowed synchronously for this query only.
    WalkBlock placement(WalkState s, VerticalRange r, const std::vector<Pose>& doors,
                        const std::vector<Cylinder>& actors) const {
        if (!finite(s.xy) || !std::isfinite(s.lift) || s.lift < 0 || !std::isfinite(s.downSpeed) ||
            s.downSpeed < 0)
            return WalkBlock::invalid;
        if (!fits(r) || s.lift > r.clearance() - profile_.height) return WalkBlock::clearance;
        const auto body = cylinder(s, r);
        for (const auto& w : walls_) {
            const auto p = closestSegmentPoint(w.a, w.b, s.xy);
            if (std::hypot(p.x - s.xy.x, p.y - s.xy.y) < body.radius) return WalkBlock::wall;
        }
        for (const auto& pose : doors)
            for (const auto& leaf : pose)
                if (overlaps(leaf, body)) return WalkBlock::door;
        for (const auto& a : actors)
            if (intersects(a, body)) return WalkBlock::actor;
        return WalkBlock::none;
    }

    const std::vector<Segment>& fixed() const { return walls_; }
    // Reuse the fixed prefix. Refresh only the moving suffix after a height
    // or door revision. Call with reset=true when replacing the snapshot.
    void barriers(std::vector<Segment>& out, const std::vector<Pose>& poses, double z, bool reset) const {
        if (reset || out.size() < walls_.size())
            out = walls_;
        else
            out.resize(walls_.size());
        for (const auto& p : poses)
            appendBarriers(p, z, z + profile_.height, out);
    }
    // Transform an existing state. Unlike placement this allows escape from
    // prior overlap. Retry from the original XY and vertical integrator.
    template <class Space>
    WalkResult transform(WalkState from, Point delta, Space&& space, const std::vector<Segment>& segments,
                         const std::vector<Cylinder>& actors, Retry retry, bool gravity, Point lateral = {},
                         Occupancy policy = Occupancy::swept, Overlap recovery = Overlap::escape) const {
        if (!finite(from.xy) || !finite(delta) || !std::isfinite(from.lift) ||
            !std::isfinite(from.downSpeed) || from.lift < 0 || from.downSpeed < 0)
            return {from, WalkBlock::invalid, false};
        const auto s = space(from.xy);
        if (!fits(s)) return {from, WalkBlock::clearance, false};
        auto attempt = [&](Point step, bool again) -> WalkResult {
            WalkState next = from;
            bool occupied = false;
            next.xy = slideCirclePath(segments, from.xy, step, profile_.slide, [&](Point a, Point b) {
                if (policy != Occupancy::swept || actors.empty() || occupied) return;
                const auto base = space(a).floor;
                const auto end = space(b).floor;
                for (const auto& other : actors) {
                    if (std::min(base, end) + from.lift < other.top &&
                        std::max(base, end) + from.lift + profile_.height > other.bottom &&
                        blocksPath(a, b, profile_.slide.radius, other, policy, recovery)) {
                        occupied = true;
                        break;
                    }
                }
            });
            if (occupied) return {from, WalkBlock::actor, again};
            if (!finite(next.xy)) return {from, WalkBlock::invalid, again};
            const auto dest = space(next.xy);
            if (!fits(dest)) return {from, WalkBlock::clearance, again};
            next.lift =
                gravity ? std::clamp(from.lift + s.floor - dest.floor, 0., dest.clearance() - profile_.height)
                        : 0.;
            if (!next.lift) next.downSpeed = 0;
            const auto body = cylinder(next, dest);
            if (policy == Occupancy::endpoint)
                for (const auto& a : actors)
                    if (body.bottom < a.top && body.top > a.bottom &&
                        blocksPath(from.xy, next.xy, body.radius, a, policy, recovery))
                        return {from, WalkBlock::actor, again};
            return {next, WalkBlock::none, again};
        };
        auto result = attempt(delta, false);
        if (result.blocked != WalkBlock::actor || retry == Retry::none) return result;
        Point x{delta.x, 0}, y{0, delta.y};
        if (retry == Retry::yThenX) std::swap(x, y);
        for (Point step : {retry == Retry::lateral ? lateral : x, retry == Retry::lateral ? Point{} : y}) {
            if (!step.x && !step.y) continue;
            auto alt = attempt(step, true);
            if (alt.blocked == WalkBlock::none &&
                (alt.state.xy.x != from.xy.x || alt.state.xy.y != from.xy.y))
                return alt;
        }
        return {from, WalkBlock::actor, true};
    }
    // Convenience for a fresh snapshot. The scratch buffer may be reused.
    template <class Space>
    WalkResult move(WalkState from, Point delta, Space&& space, const std::vector<Pose>& doors,
                    const std::vector<Cylinder>& actors, Retry retry, bool gravity,
                    std::vector<Segment>& scratch) const {
        if (!finite(from.xy)) return {from, WalkBlock::invalid, false};
        const auto initial = placement(from, space(from.xy), doors, actors);
        if (initial != WalkBlock::none) return {from, initial, false};
        if (!doors.empty()) barriers(scratch, doors, space(from.xy).floor + from.lift, true);
        return transform(from, delta, space, doors.empty() ? walls_ : scratch, actors, retry, gravity);
    }
    // Constant acceleration over a caller-supplied tick. The consumer owns
    // the time policy, including pause and any maximum tick duration.
    static WalkState settle(WalkState s, double seconds, double acceleration) {
        if (s.lift <= 0 || !std::isfinite(seconds) || seconds <= 0 || !std::isfinite(acceleration) ||
            acceleration < 0)
            return s;
        const auto speed = s.downSpeed + acceleration * seconds;
        s.lift = std::max(0., s.lift - seconds * (s.downSpeed + .5 * acceleration * seconds));
        s.downSpeed = s.lift > 0 ? speed : 0;
        return s;
    }
};
}
