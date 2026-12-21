#pragma once
#include <cstdint>
#include <vector>

namespace vortex::first_person {
// Straight, two-sided segment with raw 16.16 world endpoints. A normalized
// fixed basis gives perpendicular depth and positive lateral (dy,-dx).
struct FixedSegment {
    int ax, ay, bx, by;
};
struct SegmentView {
    int x, y, dx, dy, width, scale, focalPixels, heightNumerator;
    int leftSlope, rightSlope, rightClipDivisorSlope; // signed 16.16 frustum slopes
};
struct SegmentColumn {
    int x, u, halfHeight;
    std::int64_t depth;
    double physicalHalfHeight; // includes scale; excludes any host-selected extra row
    double lightU = -1; // Set by projection, independent of the texel column.
};
struct ProjectedSegment {
    std::int64_t firstDepth;
    int firstHeight, lastHeight;
    std::vector<SegmentColumn> columns;
    bool crossesCenter{}; // Clipped endpoints lie on opposite sides of the logical center (right includes equality).
};
// Projects an oriented 64-column texture (63 at A, zero at B). Native coverage
// walks from floor(A) for 1+floor(abs(B-A)) columns, with quadratic texture
// phase through the projected midpoint and integer height/error stepping.
// At larger scales samples perspective at physical pixel centers. Writes into
// caller-owned reusable storage, synchronously; false means no visible segment.
// Coordinates within +/-8192 cells, width/focal/scale <=12288/4096/24, slopes within +/-8.
bool projectTexturedSegment(const SegmentView &, const FixedSegment &, ProjectedSegment &);
} // namespace vortex::first_person
