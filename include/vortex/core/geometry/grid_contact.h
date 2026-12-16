#pragma once
#include "vortex/core/geometry/incremental_line.h"
#include <algorithm>
#include <cstdint>
#include <limits>
#include <stdexcept>

// Synchronous operations. Supply exclusive access to mutable state during a call.
// Independent examples and edge cases: tests/vortex/simulation_mechanisms.cpp.
namespace vortex {
// Trace integer cells in major/minor axis order. Sampling before an axis
// includes the origin; sampling after includes the destination. An empty
// displacement visits nothing. The predicate is borrowed for this call.
enum class AxisSample { before, after };
template<class Accept>
bool traceGridCells(int x,int y,int endX,int endY,AxisSample sample,Accept accept) {
    const auto dx=std::int64_t(endX)-x, dy=std::int64_t(endY)-y;
    IncrementalLine line(dx,dy);
    auto remaining=std::max(dx<0 ? -dx : dx,dy<0 ? -dy : dy);
    while (remaining--) {
        if (!line.advance([&](bool vertical,int sign) {
            if (sample==AxisSample::before && !accept(x,y)) return false;
            (vertical ? y : x)+=sign;
            return sample==AxisSample::before || accept(x,y);
        })) return false;
    }
    return true;
}

// Half-extents in world units. The sample count spans the leading edge
// according to the host's coverage convention.
struct GridFootprint { int transverse,leading,samples; };

// Each cell has Samples discrete positions separated by Units fixed-point units.
// A footprint covers at most one cell width. Its signed spans visit the first
// segment before its neighbour; rejection short circuits the query.
template<int Samples,int Units>
struct GridContact {
    static_assert(Samples>0 && Units>0 && Samples<=std::numeric_limits<int>::max()/Units);
    static int sample(std::int64_t coordinate) {
        constexpr int period=Samples*Units;
        auto local=coordinate%period;
        if (local<0) local+=period;
        return int(local/Units);
    }
    struct Inset {
        int side; // -1 at the low margin, +1 at the high margin, otherwise zero.
        std::int64_t coordinate;
    };
    // Clamp a coordinate to the interior samples of its cell, retaining
    // sub-sample precision. The margin in samples must leave at least one
    // sample, otherwise throws invalid_argument. See simulation_mechanisms.cpp.
    static Inset inset(int coordinate, int margin) {
        if (margin < 0 || margin > (Samples - 1) / 2)
            throw std::invalid_argument("Invalid cell margin");
        const int position = sample(coordinate);
        const int delta = std::clamp(position, margin, Samples - 1 - margin) - position;
        return {delta > 0 ? -1 : delta < 0 ? 1 : 0, std::int64_t(coordinate) + delta * Units};
    }

    enum class Priority { horizontal, vertical };
    struct Destination {
        std::int64_t x, y;
    };
    // Discrete grid movement, not a sweep. Try both axes, then single
    // axes in priority order, retaining the origin on failure. Adjust
    // against axial neighbours in X then Y. No diagonal probe. Margin as
    // in inset. The borrowed synchronous predicate gets world coordinates
    // in int64_t (including outside the grid) and owns the boundary policy.
    // Tests and examples in tests/vortex/simulation_mechanisms.cpp.
    template<class Blocked>
    static Destination resolveAxes(int x, int y, int endX, int endY, int margin,
                                   Priority priority, Blocked&& blocked) {
        if (margin < 0 || margin > (Samples - 1) / 2)
            throw std::invalid_argument("Invalid cell margin");
        if (blocked(std::int64_t(endX), std::int64_t(endY))) {
            const bool vertical = priority == Priority::vertical;
            const auto open = [&](bool useY) {
                return !blocked(std::int64_t(useY ? x : endX), std::int64_t(useY ? endY : y));
            };
            if (open(vertical))
                (vertical ? endX : endY) = vertical ? x : y;
            else if (open(!vertical))
                (vertical ? endY : endX) = vertical ? y : x;
            else {
                endX = x;
                endY = y;
            }
        }
        const auto horizontal = inset(endX, margin);
        const auto vertical = inset(endY, margin);
        const auto span = std::int64_t(margin) * Units;
        Destination result{endX, endY};
        if (horizontal.side && blocked(result.x + horizontal.side * span, result.y))
            result.x = horizontal.coordinate;
        if (vertical.side && blocked(result.x, result.y + vertical.side * span))
            result.y = vertical.coordinate;
        return result;
    }

    template<class Probe>
    static bool leadingEdge(std::int64_t edge,std::int64_t cross,int transverse,int width,Probe probe) {
        if (width<0 || width>Samples || transverse<0 ||
            cross<std::numeric_limits<std::int64_t>::min()+transverse ||
            cross>std::numeric_limits<std::int64_t>::max()-transverse)
            throw std::invalid_argument("Invalid grid footprint");
        const auto first=cross-transverse,last=cross+transverse;
        const int available=Samples-sample(first);
        if (available<width)
            return probe(edge,first,available) && probe(edge,last,available-width);
        return probe(edge,last,-width);
    }
    // Test the footprint at a tentative axis coordinate. Positive movement
    // probes the upper edge, zero and negative movement the lower. The same
    // side and signed-span contract as leadingEdge applies to the callback.
    template<class Probe>
    static bool passage(std::int64_t axis,std::int64_t cross,int delta,GridFootprint body,Probe probe) {
        if (body.leading<0 || (delta>0 ? axis>std::numeric_limits<std::int64_t>::max()-body.leading
                                      : axis<std::numeric_limits<std::int64_t>::min()+body.leading))
            throw std::invalid_argument("Invalid leading edge");
        return leadingEdge(axis+(delta>0 ? body.leading : -body.leading),cross,body.transverse,body.samples,probe);
    }
    static bool intersectsDiagonal(bool reflected,int edge,int side,int span) {
        const auto start=std::int64_t(sample(side)),end=start+span;
        const int target=reflected ? Samples-1-sample(edge) : sample(edge);
        return target>=std::min(start,end) && target<=std::max(start,end);
    }
};
}
