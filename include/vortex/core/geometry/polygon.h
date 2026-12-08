#pragma once
#include "vortex/core/geometry/segment.h"
#include <limits>
namespace vortex {
// Enumerate ordered vertices by index during the call. Empty bounds have infinite extrema.
struct PolygonBounds {
    Point low{std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity()};
    Point high{-std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity()};
    double area2 = 0;
};

inline double segmentDistance(Point point, Point a, Point b)
{
    const double t = vortex::closestSegmentFraction(a, b, point);
    return std::hypot(point.x - a.x - t * (b.x - a.x), point.y - a.y - t * (b.y - a.y));
}

template<class Vertex> PolygonBounds polygonBounds(std::size_t count, Vertex vertex)
{
    PolygonBounds bounds;
    for (std::size_t i = 0; i < count; ++i) {
        const auto a = vertex(i);
        const auto b = vertex((i+1)%count);
        bounds.area2 += cross(a, b);
        bounds.low.x = std::min(bounds.low.x, a.x);
        bounds.low.y = std::min(bounds.low.y, a.y);
        bounds.high.x = std::max(bounds.high.x, a.x);
        bounds.high.y = std::max(bounds.high.y, a.y);
    }
    return bounds;
}

template<class Vertex> bool polygonContains(Point point, std::size_t count, Vertex vertex, double tolerance)
{
    if (count<3) return false;
    bool inside=false;
    for (std::size_t i=0,j=count-1;i<count;j=i++) {
        const auto a=vertex(i);
        const auto b=vertex(j);
        const auto nearest=closestSegmentPoint(a,b,point);
        if (std::hypot(point.x-nearest.x,point.y-nearest.y)<tolerance) return true;
        if ((a.y>point.y)!=(b.y>point.y) &&
            point.x<(b.x-a.x)*(point.y-a.y)/(b.y-a.y)+a.x) inside=!inside;
    }
    return inside;
}
template<class Vertex> double edgeClearance(Point p, std::size_t count, Vertex vertex) {
    double nearest=std::numeric_limits<double>::infinity();
    for(std::size_t i=0;i<count;++i)
        nearest=std::min(nearest,segmentDistance(p,vertex(i),vertex((i+1)%count)));
    return nearest;
}
}
