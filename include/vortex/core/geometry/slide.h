#pragma once
#include "vortex/core/geometry/segment.h"
#include "vortex/core/geometry/circle_sweep.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

namespace vortex {
struct Segment { Point a,b; };
struct SlideSettings {
    double radius, skin;
    unsigned maxContacts;
    bool initialOverlap = true;
    double motionTolerance = 1e-10, normalTolerance = 1e-12, approachTolerance = 1e-10;
};
namespace slide_detail {
inline Point add(Point a, Point b) { return {a.x + b.x, a.y + b.y}; }
inline Point subtract(Point a, Point b) { return {a.x - b.x, a.y - b.y}; }
inline Point scale(Point a, double factor) { return {a.x * factor, a.y * factor}; }
inline double dot(Point a, Point b) { return a.x * b.x + a.y * b.y; }
inline double length(Point a) { return std::hypot(a.x, a.y); }

using Hit = vortex::SweepContact;

inline void consider(std::optional<Hit>& best, double time, Point normal, Point motion, double approach)
{
    if (time < 0 || time > 1 || dot(motion, normal) >= -approach) return;
    if (!best || time < best->time) best = Hit{time, normal};
}

inline void checkOverlap(std::optional<Hit>& best, Point start, Point motion,
                  Segment wall, double radius, double epsilon, double approach)
{
    const auto offset = subtract(start, vortex::closestSegmentPoint(wall.a, wall.b, start));
    const double distance = length(offset);
    if (distance >= radius) return;
    // Invalid initial overlaps may escape; do not teleport the camera to another side.
    const auto normal = distance > epsilon ? scale(offset, 1 / distance)
                                       : scale(motion, -1 / length(motion));
    consider(best, 0, normal, motion, approach);
}

inline std::optional<Hit> firstHit(const std::vector<Segment>& world, Point start, Point motion, const SlideSettings& settings)
{
    std::optional<Hit> best;
    for (const auto& wall : world) {
        if (settings.initialOverlap) checkOverlap(best, start, motion, wall, settings.radius, settings.normalTolerance, settings.approachTolerance);
        const auto hit = vortex::sweepCircleSegment(start, motion, settings.radius, wall.a, wall.b);
        if (hit && (!best || hit->time < best->time)) best = hit;
    }
    return best;
}

}
// Move against ordered borrowed segments. Equal contacts retain enumeration order.
// Visit each accepted leg of the slide, before the next change of normal.
template<class Visit>
Point slideCirclePath(const std::vector<Segment>& world, Point start, Point displacement,
                      const SlideSettings& settings,Visit visit)
{
    using namespace slide_detail;
    if (!std::isfinite(displacement.x) || !std::isfinite(displacement.y) ||
        !std::isfinite(settings.radius) || settings.radius <= 0 ||
        !std::isfinite(settings.skin) || settings.skin < 0) return start;
    for (unsigned i = 0; i < settings.maxContacts; ++i) {
        const double distance = length(displacement);
        if (distance < settings.motionTolerance || distance == 0) break;
        const auto hit = firstHit(world, start, displacement, settings);
        if (!hit) {
            const auto next=add(start,displacement);
            visit(start,next);
            return next;
        }
        const double travel = std::max(0.0, hit->time - settings.skin / distance);
        const auto next=add(start,scale(displacement,travel));
        visit(start,next);
        start=next;
        displacement = scale(displacement, 1 - travel);
        const double inward = dot(displacement, hit->normal);
        if (inward < 0) displacement = subtract(displacement, scale(hit->normal, inward));
    }
    return start; // Never apply untested residual motion when the contact budget is exhausted.
}
}

namespace vortex {
inline Point slideCircle(const std::vector<Segment>& world,Point start,Point displacement,
                         const SlideSettings& settings) {
    return slideCirclePath(world,start,displacement,settings,[](Point,Point){});
}
}
