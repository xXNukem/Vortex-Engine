#pragma once
#include "vortex/core/geometry/slide.h"
#include "vortex/core/math/constants.h"
#include "vortex/world/navigation.h"
namespace vortex::world {
struct AimTarget {
    Point point;
    double bottom, height, radius;
};
enum class TargetOrder { firstChord, lastCentre, all };
struct AimProfile {
    TargetOrder order;
    double range, radiusPad, spread, lower, upper, rise = 0, areaRange = 0;
};
struct AimRay {
    Point origin;
    double eye, angle, slope;
    Point at(double d) const { return {origin.x + std::cos(angle) * d, origin.y + std::sin(angle) * d}; }
};
template <class Actor> struct Pick {
    Actor* actor;
    double distance, half;
};
// Retain the original enumeration order including tie policy. Callbacks
// supply eligibility, observe a visible target or respond to an area hit.
// Keep the input container stable. Geometry is borrowed for this shot only.
template <class Actors, class Project, class Seen, class Respond>
auto aim(const std::vector<Segment>& walls, AimRay ray, AimProfile p, Actors& actors, Project project,
         Seen seen, Respond respond) {
    Pick<typename Actors::value_type> best{nullptr, p.range, 0};
    for (auto& actor : actors)
        if (auto t = project(actor)) {
            const double x = t->point.x - ray.origin.x, y = t->point.y - ray.origin.y;
            const double d = std::hypot(x, y), off = ray.angle - std::atan2(y, x);
            const auto radius = t->radius + p.radiusPad;
            double distance = d, half = 0;
            if (p.order == TargetOrder::firstChord) {
                const double axis = d * std::cos(off), lateral = d * std::sin(off);
                if (axis < 0 || std::abs(lateral) > radius + d * p.spread) continue;
                half = std::sqrt(std::max(0., radius * radius - lateral * lateral));
                distance = axis - half;
                if (distance >= best.distance) continue;
            } else if (d > best.distance)
                continue;
            if (!unobstructed(walls, ray.origin, t->point)) continue;
            seen(actor, d);
            const double z = ray.eye + ray.slope * d - t->bottom;
            const double limit = t->height + std::max(p.upper, d * p.rise);
            if (p.order == TargetOrder::firstChord) {
                if (z < p.lower || z > limit) continue;
            } else {
                const double angle = std::abs(std::remainder(off, 2 * math::pi));
                if (p.order == TargetOrder::all) {
                    if (d < p.areaRange && angle < p.spread && z > p.lower && z < limit) respond(actor, d);
                    continue;
                }
                if (angle >= std::atan2(radius, d) + p.spread || z < p.lower || z >= limit) continue;
            }
            best = {&actor, distance, half};
        }
    return best;
}
}

namespace vortex::world {
// Borrow ordered candidates. Chain follows adjacent visible nodes, graph
// searches all visible pairs. Distances and arrival tolerance are world units.
struct RouteProfile {
    double link, arrival, local = 0, join = 0;
};
template <class Nodes, class Project>
Point detour(const std::vector<Segment>& barriers, Point from, Point goal, const Nodes& route, Project point,
             RouteProfile profile) {
    const auto distance = [](Point a, Point b) {
        return std::hypot(a.x - b.x, a.y - b.y);
    };
    std::vector<Point> nodes;
    for (const auto& entry : route) {
        auto p = point(entry);
        if (!profile.local || distance(from, p) < profile.local) nodes.push_back(p);
    }
    const auto closest = [&](Point p) {
        auto index = nodes.size();
        double best = profile.link;
        for (std::size_t i = 0; i < nodes.size(); ++i) {
            const auto d = distance(nodes[i], p);
            if (d < best && unobstructed(barriers, p, nodes[i])) {
                best = d;
                index = i;
            }
        }
        return index;
    };
    auto a = nodes.size(), b = a + 1;
    if (profile.local) {
        a = closest(from);
        b = closest(goal);
        if (a >= nodes.size() || b >= nodes.size()) return goal;
        if (distance(from, nodes[a]) > profile.join) return nodes[a];
    } else {
        nodes.push_back(from);
        nodes.push_back(goal);
    }
    using Link = navigation::PositionedLink<Point>;
    auto links = [&](std::size_t i) {
        std::vector<Link> out;
        const auto add = [&](std::size_t j) {
            if (unobstructed(barriers, nodes[i], nodes[j])) out.push_back({j, nodes[j], nodes[j]});
        };
        if (profile.local) {
            if (i != b) add(i < b ? i + 1 : i - 1);
        } else
            for (std::size_t j = 0; j < nodes.size(); ++j)
                if (i != j && distance(nodes[i], nodes[j]) < profile.link) add(j);
        return out;
    };
    const auto next = navigation::nextWaypoint(
        nodes.size(), a, b, from, profile.arrival, links, [](Link l) { return l; }, distance,
        [](Link) { return true; });
    return next ? next->point.value_or(goal) : goal;
}
}
