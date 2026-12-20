#pragma once

#include "vortex/core/geometry/point.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>

namespace vortex {
// Evaluate a point on the directed segment a to b. Values outside [0,1]
// extrapolate. Inputs and result are values with no shared state.
constexpr Point segmentPoint(Point a, Point b, double fraction)
{
    return {a.x + (b.x - a.x) * fraction, a.y + (b.y - a.y) * fraction};
}

// Sample (a,b] in order at i/count. Return the first accepted one-based
// index, or no result for zero samples or no match. The synchronous
// predicate receives Point by value. No storage or callback is retained.
// See tests/vortex/core_geometry.cpp for endpoint and early-exit cases.
template<class Accept>
constexpr std::optional<unsigned> firstSegmentSample(Point a, Point b, unsigned count, Accept accept)
{
    for (unsigned i = 0; i < count; ++i) {
        const auto index = i + 1;
        if (accept(segmentPoint(a, b, double(index) / count))) return index;
    }
    return {};
}

// Project point onto a closed segment. Return a fraction in [0,1], or zero
// for a degenerate edge.
constexpr double closestSegmentFraction(Point a, Point b, Point point)
{
    const Point edge{b.x - a.x, b.y - a.y};
    const double squared = edge.x * edge.x + edge.y * edge.y;
    if (squared == 0) return 0;
    const double fraction = ((point.x - a.x) * edge.x + (point.y - a.y) * edge.y) / squared;
    return std::clamp(fraction, 0.0, 1.0);
}

// Return the nearest point on the closed segment, or a for a zero-length edge.
constexpr Point closestSegmentPoint(Point a, Point b, Point point)
{
    return segmentPoint(a, b, closestSegmentFraction(a, b, point));
}
// Signed perpendicular distance to the directed infinite line. A degenerate
// edge returns zero.
inline double orientedLineDistance(Point a,Point b,Point point) {
    const Point edge{b.x-a.x,b.y-a.y};
    const double extent=std::hypot(edge.x,edge.y);
    return extent>0 ? cross(edge,{point.x-a.x,point.y-a.y})/extent : 0;
}
// First inclusive ray parameter within [0,range], including collinear segments
// and origin contacts. Supply finite points, a direction and nonnegative range.
// Unlike intersectPreparedRay this query admits zero distance and overlap.
inline std::optional<double> raySegmentDistance(Point a, Point b, Point start,
                                                Point direction, double range)
{
    const Point edge{b.x-a.x,b.y-a.y}, delta{a.x-start.x,a.y-start.y};
    const auto dot = [](Point p, Point q) { return p.x*q.x + p.y*q.y; };
    const double denominator = cross(direction, edge);
    if (std::abs(denominator) < 1e-12) {
        const double square = dot(direction, direction);
        if (square == 0 || std::abs(cross(delta, direction)) > 1e-9) return std::nullopt;
        const double first = dot(delta, direction) / square;
        const double last = dot({b.x-start.x,b.y-start.y}, direction) / square;
        if (std::max(first, last) < 0 || std::min(first, last) > range) return std::nullopt;
        return std::max(0.0, std::min(first, last));
    }
    const double time = cross(delta, edge) / denominator;
    const double along = cross(delta, direction) / denominator;
    if (time >= 0 && time <= range && along >= 0 && along <= 1) return time;
    return std::nullopt;
}
// Only crossings directed towards the left side of the oriented edge.
inline std::optional<double> forwardCrossing(Point a,Point b,Point start,Point motion) {
    const Point edge{b.x-a.x,b.y-a.y};
    if (cross(edge,motion)<=0 || cross(edge,{start.x+motion.x-a.x,start.y+motion.y-a.y})<0)
        return {};
    return raySegmentDistance(a,b,start,motion,1);
}

// Intersection in integral local coordinates, rounding displacement towards
// zero. Inputs are signed 16-bit local positions. The far endpoint is open.
inline bool crossesClearance(int oldNormal,int oldTangent,int normal,int tangent,
                             int clearance,int low,int high) {
    if (oldNormal<clearance || normal>=clearance) return false;
    const auto at=oldTangent+std::int64_t(tangent-oldTangent)*(clearance-oldNormal)/(normal-oldNormal);
    return at>=low && at<=high;
}
// The inclusive query retains the finite range and accepts collinear
// contacts. Optional facing culling uses the directed segment normal.
template<class Segments>
std::optional<double> nearestSegmentDistance(const Segments& segments,Point start,Point direction,
                                             double range,std::optional<Point> view={}) {
    std::optional<double> nearest;
    for (const auto& segment:segments) {
        if (view && cross({segment.b.x-segment.a.x,segment.b.y-segment.a.y},
                          {view->x-segment.a.x,view->y-segment.a.y})>=0) continue;
        if (auto hit=raySegmentDistance(segment.a,segment.b,start,direction,nearest.value_or(range)))
            nearest=hit;
    }
    return nearest;
}
// Inclusive finite sight segment. No culling. Borrow only for this call.
template<class Segments>
bool unobstructed(const Segments& segments,Point a,Point b) {
    return !nearestSegmentDistance(segments,a,{b.x-a.x,b.y-a.y},1.);
}
} // namespace vortex
