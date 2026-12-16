#pragma once

#include <vortex/core/geometry/segment.h>
#include <vortex/core/math/fixed_point.h>
#include <vortex/render/first_person/raycast/projected_segment.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <stdexcept>

namespace vortex::first_person {

// A source consists of adjacent pixel pairs. Interpolate over count destination
// pairs, including both endpoints. Advance U before each sample and height
// afterwards. Heights are nonnegative pixels, rounded down to an even value.
// Both signed steps truncate towards zero in Q8. Counts are 1..32768. The
// texture interval is in 256ths, inclusive, and 256 clamps to the last pair.
// All operations here return values, retain nothing and are safe concurrently.
// Out-of-domain inputs throw invalid_argument.
struct StripSample {
    int pair, height;
};
inline StripSample samplePairedStrip(int count, int index, int sourcePairs, int leftHeight, int rightHeight,
                                     int low = 0, int high = 255) {
    if (count < 1 || count > 32768 || index < 0 || index >= count || sourcePairs < 1 || sourcePairs > 32768 ||
        leftHeight < 0 || rightHeight < 0 || low < 0 || high > 256 || low > high)
        throw std::invalid_argument("Invalid paired strip");
    const auto delta = (std::int64_t(rightHeight) - leftHeight) * 256 / count;
    const auto height = (std::int64_t(leftHeight) * 256 + index * delta) / 256;
    const auto advance = (high - low) * sourcePairs / count;
    const int pair = (low * sourcePairs + (index + 1) * advance) / 256;
    return {std::min(sourcePairs - 1, pair), int(height) & ~1};
}

struct StripHit {
    int column;
    std::optional<int> pair;
};

namespace strip_detail {
struct Span {
    int column;
    int count{}, index{}, low{}, high{};
    std::int64_t leftDepth{}, rightDepth{};
    bool clipLeft{}, clipRight{};
};

inline Span locate(FixedSegment face, int dx, int dy, double fraction, int width, int sample = -1) {
    if (width < 4 || width > 32768 || width % 4 ||
        !std::isfinite(fraction) || fraction < 0 || fraction > 1 || (!dx && !dy))
        throw std::invalid_argument("Invalid strip projection");
    const auto left = math::projectFixed16(face.ax, face.ay, dx, dy);
    const auto right = math::projectFixed16(face.bx, face.by, dx, dy);
    const auto hit = segmentPoint({double(left.lateral), double(left.depth)},
                                  {double(right.lateral), double(right.depth)}, fraction);
    const int center = width / 2;
    if (hit.y <= 0) return {center};
    const int column = sample >= 0 && sample < width
                           ? sample
                           : int(std::clamp(center + center * hit.x / hit.y, 0., double(width - 1)));
    const Span fallback{column};
    if (face.ax == face.bx && face.ay == face.by) return fallback;
    const int half = width / 4;
    std::int64_t first = 0, last = center - 1, low = 0, high = 255;
    const bool clipLeft = left.lateral <= -left.depth;
    const bool clipRight = right.lateral >= right.depth;
    if (clipLeft) {
        const auto d = left.depth + left.lateral;
        const auto divisor = math::fixedFloor<256>(d - right.depth - right.lateral);
        if (!divisor) return fallback;
        low = d / divisor;
    } else {
        if (left.depth < half) return fallback;
        first = half + left.lateral / (left.depth / half);
    }
    if (clipRight) {
        const auto d = left.depth - left.lateral;
        const auto divisor = math::fixedFloor<256>(d - right.depth + right.lateral);
        if (!divisor) return fallback;
        high = d / divisor;
    } else {
        if (right.depth < half) return fallback;
        last = half + right.lateral / (right.depth / half);
    }
    if (last < first || last - first >= 32768 || low < 0 || low > high || high > 256) return fallback;
    if (sample >= 0 && (sample >= width || sample / 2 < first || sample / 2 > last)) return fallback;
    const auto index = std::clamp<std::int64_t>(column / 2, first, last) - first;
    return {column, int(last - first + 1), int(index), int(low), int(high),
            left.depth, right.depth, clipLeft, clipRight};
}
}

// Map a visible segment hit to a clamped, zero-based destination column and
// source pair for a 90 degree horizontal field of view. The ray traversal
// supplies the fraction from left to right. Endpoints are relative to the
// viewer, basis and coordinates signed 16.16. Width is 4..32768 pixels in
// multiples of four. The endpoint divisions use a floored divisor before
// truncation. An empty pair permits the caller's continuous U convention for
// unsupported spans (near, reversed or degenerate). Behind the eye the column
// defaults to the middle. Select the pixel within a pair by column parity.
// Pass RayHit::sampleColumn as sample for an inclusive paired edge. A
// negative value uses the nominal hit. Nonnegative values outside the
// view or projected pair range return an empty pair. No state retained.
inline StripHit projectPairedStripAt(FixedSegment face, int dx, int dy, double fraction, int width,
                                     int sourcePairs, int sample) {
    if (sourcePairs < 1 || sourcePairs > 32768)
        throw std::invalid_argument("Invalid strip width");
    const auto span = strip_detail::locate(face, dx, dy, fraction, width, sample);
    if (!span.count) return {span.column, {}};
    return {span.column,
            samplePairedStrip(span.count, span.index, sourcePairs, 0, 0, span.low, span.high).pair};
}

inline StripHit projectPairedStrip(FixedSegment face, int dx, int dy, double fraction, int width,
                                   int sourcePairs) {
    return projectPairedStripAt(face, dx, dy, fraction, width, sourcePairs, -1);
}

// Optional profile for paired rows, relative to the base elevation. Positive
// signed endpoints lower the strip by start/64 and finish/64 wall heights.
// Supply the same segment and basis as projectPairedStrip, in units of one
// cell (256 world units). Without a basis, or for unsupported spans, use ray
// height and linear endpoint interpolation. Continuous ignores the profile.
// Centered uses the same paired projection except for unshifted strips
// taller than an even viewport, with the eye at half wall height. Those
// retain odd heights and sample from the middle towards the two ends.
// Read by value, no retained state. See tests/vortex/masked_walls.cpp.
struct WallRows {
    // Opening floors the two equal margins and the signed eye offset
    // separately. It ignores strip and edge options and keeps ray depth.
    enum Mode { Continuous, Paired, Centered, Opening };
    Mode mode = Continuous;
    FixedSegment face{};
    int dx{}, dy{}, start{}, finish{};
    int sampleColumn = -1; // Set by View::project for an inclusive paired edge.
    // In Paired and Centered modes, fully visible strips with at least
    // this many even rows use the viewport centre instead of the shifted
    // centre. Clipping is tested first. Nonpositive disables this policy.
    int centerUnclippedFrom = 0;
    // Optional fraction in a larger projected segment for a hit on a
    // subsegment. Values outside [0,1] retain the hit fraction.
    double spanPosition = -1.;
    double position(double hit) const {
        return spanPosition >= 0 && spanPosition <= 1 ? spanPosition : hit;
    }
};
}
