#pragma once

#include "vortex/core/geometry/point.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>

namespace vortex {

// Closed-contour predicates use IEEE binary64, round-to-nearest and gradual underflow.
// Each nonzero vertex component must have magnitude in [2^-240, 2^240].
// Query components may be arbitrarily small. See tests/vortex/plane_regions.cpp.
inline bool validContourCoordinate(double value) {
    return value == 0 || (std::abs(value) >= 0x1p-240 && std::abs(value) <= 0x1p240);
}

// Sign of (b-a) x (p-a). Positive is left. The query must be finite and bounded
// by 2^241 per axis (one extra bit for outward rounding of row bounds).
// The fast filter never turns a small determinant into a tie.
inline int contourSide(Point a, Point b, Point p) {
    if ((a.x == p.x && a.y == p.y) || (b.x == p.x && b.y == p.y)) return 0;
    const Point u{b.x - a.x, b.y - a.y}, v{p.x - a.x, p.y - a.y};
    const auto sign = [](double x) { return (x > 0) - (x < 0); };
    if (u.x == 0) return -sign(u.y) * sign(v.x);
    if (u.y == 0) return sign(u.x) * sign(v.y);
    const double det = cross(u, v);
    const double magnitude = std::abs(u.x * v.y) + std::abs(u.y * v.x);
    if (std::abs(det) > 8 * std::numeric_limits<double>::epsilon() * magnitude +
                        std::numeric_limits<double>::min())
        return det > 0 ? 1 : -1;

    // Sum the six signed products exactly, retaining the rounding residual
    // of each multiplication and addition in increasing order of magnitude.
    // Scaling both operands keeps all product bits between 2^-886 and 2^961,
    // even for a subnormal query. Every product includes at least one vertex.
    std::array<double, 12> parts{};
    std::size_t count = 0;
    const auto add = [&](double value) {
        std::size_t next = 0;
        for (std::size_t i = 0; i < count; ++i) {
            const double sum = value + parts[i];
            const double high = sum - value;
            const double low = (value - (sum - high)) + (parts[i] - high);
            if (low != 0) parts[next++] = low;
            value = sum;
        }
        if (value != 0) parts[next++] = value;
        count = next;
    };
    const auto product = [&](double x, double y) {
        x *= 0x1p240;
        y *= 0x1p240;
        const double rounded = x * y;
        add(std::fma(x, y, -rounded));
        add(rounded);
    };
    product(a.x, b.y);
    product(-a.y, b.x);
    product(b.x, p.y);
    product(-b.y, p.x);
    product(p.x, a.y);
    product(-p.y, a.x);
    if (!count) return 0;
    return parts[count - 1] > 0 ? 1 : -1;
}

inline bool inSegmentBounds(Point a, Point b, Point p) {
    return p.x >= std::min(a.x, b.x) && p.x <= std::max(a.x, b.x) &&
           p.y >= std::min(a.y, b.y) && p.y <= std::max(a.y, b.y);
}

// Two nonzero segments in the contour domain. A partial collinear overlap
// also has an endpoint strictly inside the other segment.
enum class SegmentContact { disjoint, endpoint, interiorEndpoint, crossing, identical, reversed };

inline SegmentContact segmentContact(Point a, Point b, Point c, Point d) {
    using Contact = SegmentContact;
    const auto same = [](Point p, Point q) { return p.x == q.x && p.y == q.y; };
    if (same(a, c) && same(b, d)) return Contact::identical;
    if (same(a, d) && same(b, c)) return Contact::reversed;
    if (std::max(a.x, b.x) < std::min(c.x, d.x) || std::max(c.x, d.x) < std::min(a.x, b.x) ||
        std::max(a.y, b.y) < std::min(c.y, d.y) || std::max(c.y, d.y) < std::min(a.y, b.y))
        return Contact::disjoint;

    const auto interior = [&](Point u, Point v, Point p, int side) {
        return !side && !same(u, p) && !same(v, p) && inSegmentBounds(u, v, p);
    };
    const int ac = contourSide(a, b, c), ad = contourSide(a, b, d);
    if (ac * ad > 0) return Contact::disjoint;
    const int ca = contourSide(c, d, a), cb = contourSide(c, d, b);
    if (interior(a, b, c, ac) || interior(a, b, d, ad) ||
        interior(c, d, a, ca) || interior(c, d, b, cb)) return Contact::interiorEndpoint;
    if (ac * ad < 0 && ca * cb < 0) return Contact::crossing;
    if (same(a, c) || same(a, d) || same(b, c) || same(b, d)) return Contact::endpoint;
    return Contact::disjoint;
}

enum class ContourLocation { outside, boundary, inside };

// Even-odd classification of an ordered ring. For a contact at p, a distinct
// toward selects the limit just along that edge without rounding a midpoint.
// Both query points follow contourSide's bounds. No references are retained.
template<class Ring>
ContourLocation classifyContour(const Ring& ring, Point p, Point toward) {
    bool inside = false;
    const auto above = [&](Point v) { return v.y > p.y || (v.y == p.y && v.y > toward.y); };
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const Point a = ring[i], b = ring[(i + 1) % ring.size()];
        if (p.y < std::min(a.y, b.y) || p.y > std::max(a.y, b.y)) continue;
        int side = contourSide(a, b, p);
        if (!side) {
            side = contourSide(a, b, toward);
            if (!side && inSegmentBounds(a, b, p)) {
                const auto enters = [](double x, double y, double lo, double hi) {
                    return (x != lo || y >= lo) && (x != hi || y <= hi);
                };
                if (enters(p.x, toward.x, std::min(a.x, b.x), std::max(a.x, b.x)) &&
                    enters(p.y, toward.y, std::min(a.y, b.y), std::max(a.y, b.y)))
                    return ContourLocation::boundary;
            }
        }
        if (above(a) != above(b) && (side > 0) == (b.y > a.y)) inside = !inside;
    }
    return inside ? ContourLocation::inside : ContourLocation::outside;
}
} // namespace vortex
