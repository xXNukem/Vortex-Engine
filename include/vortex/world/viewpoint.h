#pragma once

#include "vortex/core/geometry/polygon.h"
#include "vortex/core/math/constants.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>

namespace vortex::world {
struct Viewpoint {
    Point point{};
    double clearance{};
};

// Search ordered polygons for the first strictly better interior sample.
// vertex(region, polygon, index) returns a world point. The caller supplies
// additional obstacles once, in world units. Inputs are borrowed synchronously.
// See vortex_world_queries for ties and absent candidates.
template<class Regions, class Vertex, class Obstacles>
std::optional<Viewpoint> interiorViewpoint(const Regions& regions, Vertex vertex, const Obstacles& walls,
                                          int divisions, double minimum, double tolerance, double minArea2) {
    std::optional<Viewpoint> best;
    for (const auto& region : regions) {
        for (const auto& polygon : region.polygons) {
            const auto count = polygon.vertices.size();
            if (count < 3) continue;
            const auto at = [&](std::size_t i) { return vertex(region, polygon, i); };
            const auto bounds = polygonBounds(count, at);
            if (std::abs(bounds.area2) < minArea2) continue;
            for (int y = 1; y < divisions; ++y) {
                for (int x = 1; x < divisions; ++x) {
                    const Point p{bounds.low.x + (bounds.high.x - bounds.low.x) * x / divisions,
                                  bounds.low.y + (bounds.high.y - bounds.low.y) * y / divisions};
                    if (!polygonContains(p, count, at, tolerance)) continue;
                    double radius = edgeClearance(p, count, at);
                    for (const auto& wall : walls) {
                        if (radius <= minimum) break;
                        radius = std::min(radius, segmentDistance(p, wall.a, wall.b));
                    }
                    if (radius > minimum) {
                        best = Viewpoint{p, radius};
                        minimum = radius;
                    }
                }
            }
        }
    }
    return best;
}

// Sample a full turn at uniform angular intervals. The borrowed query
// returns ray distance. Ignore nonpositive or unbounded results. Radians.
template<class Distance>
double longestSightline(int directions, Distance distance) {
    double longest = 0, heading = 0;
    for (int i = 0; i < directions; ++i) {
        const double angle = i * 2 * math::pi / directions;
        const double depth = distance(Point{std::cos(angle), std::sin(angle)});
        if (std::isfinite(depth) && depth > longest) {
            heading = angle;
            longest = depth;
        }
    }
    return heading;
}
} // namespace vortex::world
