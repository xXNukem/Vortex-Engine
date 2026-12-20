#pragma once
#include "vortex/core/geometry/contour.h"
#include "vortex/core/geometry/polygon.h"
#include <vector>
namespace vortex::regions {
// View one component at a time. A nonzero winding denotes the original single
// implicitly closed ring. Zero denotes a sequence of independently closed rings.
// A simple ring cannot revisit its first vertex before its closing copy.
struct Ring {
    const Point* points;
    std::size_t count;
    std::size_t size() const { return count; }
    Point operator[](std::size_t i) const { return points[i]; }
};

template <class Visit> void visitRings(const std::vector<Point>& vertices, int direction, Visit visit) {
    if (direction) {
        visit(Ring{vertices.data(), vertices.size()});
        return;
    }
    for (std::size_t begin = 0; begin < vertices.size();) {
        auto end = begin + 1;
        while (end < vertices.size() &&
               (vertices[begin].x != vertices[end].x || vertices[begin].y != vertices[end].y))
            ++end;
        visit(Ring{vertices.data() + begin, end - begin});
        begin = end + 1;
    }
}

inline ContourLocation classifySurface(const std::vector<Point>& vertices, int direction, Point p,
                                       Point toward) {
    bool inside = false, boundary = false;
    visitRings(vertices, direction, [&](Ring ring) {
        const auto location = classifyContour(ring, p, toward);
        if (location == ContourLocation::boundary) boundary = true;
        if (location == ContourLocation::inside) inside = !inside;
    });
    if (boundary) return ContourLocation::boundary;
    return inside ? ContourLocation::inside : ContourLocation::outside;
}
// Owned, certified contours. Callers must supply the bounds and winding
// of the same snapshot. Queries on immutable records may run concurrently.
struct Footprint {
    std::vector<Point> vertices;
    Point low, high;
    int winding;
    bool contains(Point p) const {
        return inSegmentBounds(low, high, p) &&
               classifySurface(vertices, winding, p, p) != ContourLocation::outside;
    }
};
}
