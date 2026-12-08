#pragma once

#include "vortex/core/geometry/point.h"
#include <cmath>
#include <initializer_list>
#include <optional>

namespace vortex {
struct SweepContact {
    double time; // Fraction of the supplied displacement in [0,1].
    Point normal;
};

// First entering contact of a moving circle with either side or endpoint of
// the supplied segment. Supply finite coordinates and a positive radius.
// Initial penetration recovery and response are caller policies. Value-only,
// safe for independent concurrent queries. Equal times retain the first side.
inline std::optional<SweepContact> sweepCircleSegment(Point start, Point motion,
                                                      double radius, Point a, Point b)
{
    const auto dot = [](Point p, Point q) { return p.x*q.x + p.y*q.y; };
    const auto sub = [](Point p, Point q) { return Point{p.x-q.x, p.y-q.y}; };
    const auto scaled = [](Point p, double k) { return Point{p.x*k, p.y*k}; };
    std::optional<SweepContact> best;
    const auto consider = [&](double time, Point normal) {
        if (time >= 0 && time <= 1 && dot(motion, normal) < -1e-10 &&
            (!best || time < best->time)) best = SweepContact{time, normal};
    };

    const auto edge = sub(b, a);
    const double extent = std::hypot(edge.x, edge.y);
    if (extent > 0) {
        const auto tangent = scaled(edge, 1 / extent);
        const Point normal{-tangent.y, tangent.x};
        const double velocity = dot(motion, normal);
        if (std::abs(velocity) >= 1e-12) {
            const double distance = dot(sub(start, a), normal);
            for (double side : {-1.0, 1.0}) {
                const double time = (side * radius - distance) / velocity;
                if (time < 0 || time > 1) continue;
                const Point contact{start.x + motion.x*time, start.y + motion.y*time};
                const double along = dot(sub(contact, a), tangent);
                if (along >= 0 && along <= extent) consider(time, scaled(normal, side));
            }
        }
    }

    const long double speed2 = dot(motion, motion);
    for (Point endpoint : {a, b}) {
        const Point relative = sub(start, endpoint);
        const long double approach = dot(relative, motion);
        const long double separation = dot(relative, relative) - radius * radius;
        const long double discriminant = approach * approach - speed2 * separation;
        if (speed2 == 0 || approach >= 0 || discriminant < 0) continue;
        const double time = double(separation / (-approach + std::sqrt(discriminant)));
        if (time < 0 || time > 1) continue;
        const Point offset{relative.x + motion.x*time, relative.y + motion.y*time};
        const double length = std::hypot(offset.x, offset.y);
        if (length > 0) consider(time, scaled(offset, 1 / length));
    }
    return best;
}
} // namespace vortex
