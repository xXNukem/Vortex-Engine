#include "vortex/render/first_person/raycast/projected_segment.h"
#include "vortex/core/math/fixed_point.h"
#include "vortex/render/first_person/raycast/raycast_geometry.h"
#include "vortex/render/first_person/sprites/sprite_sampling.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>

namespace vortex::first_person {
namespace {
using Wide = std::int64_t;
constexpr Wide unit = 65536, last = 63 * 1024;
Wide fixedProduct(Wide a, Wide b) { return math::fixedFloor<unit>(a * b); }
struct Endpoint {
    Wide z, lateral, screen, u, height;
};
} // namespace

bool projectTexturedSegment(const SegmentView &view, const FixedSegment &segment, ProjectedSegment &out) {
    out.columns.clear();
    auto bounded = [](int count, int limit) { return count >= -limit && count <= limit; };
    for (int p : {segment.ax, segment.ay, segment.bx, segment.by, view.x, view.y})
        if (!bounded(p, 8192 * 65536))
            throw std::invalid_argument("Segment coordinate");
    if (view.width < 2 || view.width > 12288 || view.scale < 1 || view.scale > 24 || view.focalPixels < 1 ||
        view.focalPixels > 4096 || view.heightNumerator < 1 || !bounded(view.dx, unit) ||
        !bounded(view.dy, unit) || !bounded(view.leftSlope, 8 * unit) ||
        !bounded(view.rightSlope, 8 * unit) || !bounded(view.rightClipDivisorSlope, 8 * unit) ||
        view.leftSlope >= view.rightSlope)
        throw std::invalid_argument("Segment projection");
    const auto start = math::projectFixed16(Wide(segment.ax) - view.x, Wide(segment.ay) - view.y, view.dx, view.dy);
    Endpoint a{start.depth, start.lateral, 0, 0, 0};
    const auto delta =
        math::projectFixed16(Wide(segment.bx) - segment.ax, Wide(segment.by) - segment.ay, view.dx, view.dy);
    const Wide depthDelta = delta.depth, lateralDelta = delta.lateral;
    Endpoint b{a.z + depthDelta, a.lateral + lateralDelta, 0, last, 0};
    out.firstDepth = a.z;
    // Both projection paths use the native integer centre, including odd widths.
    const int logicalCenter = view.width / 2;
    const Wide center = logicalCenter * unit;
    // A clipped endpoint may cross only its outward viewport edge. If it lies
    // behind both side planes, the opposite-plane rejection takes precedence.
    const bool increasing = double(lateralDelta) * a.z > double(depthDelta) * a.lateral;
    auto projectEndpoint = [&](Endpoint &p, bool second) {
        const Wide left = p.lateral - fixedProduct(view.leftSlope, p.z),
                   right = p.lateral - fixedProduct(view.rightSlope, p.z);
        const bool clipsLeft = increasing != second;
        if (clipsLeft ? right > 0 : left < 0)
            return false;
        Wide depth = p.z;
        if (left < 0 || right > 0) {
            const bool low = left < 0;
            const Wide denom =
                fixedProduct(low ? view.leftSlope : view.rightClipDivisorSlope, depthDelta) - lateralDelta;
            if (!denom)
                return false;
            const Wide t = (low ? left : right) * unit / denom;
            if (second ? (t > 0 || t < -unit) : (t < 0 || t > unit))
                return false;
            p.u = std::clamp((second ? unit : 0) + t, Wide(0), last);
            depth += fixedProduct(t, depthDelta);
            p.screen = low ? 0 : (view.width - 1) * unit;
        } else {
            if (depth <= 0)
                return false;
            p.screen = center + p.lateral * view.focalPixels * unit / depth;
        }
        if (depth <= 0)
            return false;
        p.height = view.heightNumerator / depth;
        return true;
    };
    if (!projectEndpoint(a, false) || !projectEndpoint(b, true))
        return false;
    const Wide slope = ((a.screen + b.screen) / 2 - center) / view.focalPixels;
    const Wide denom = fixedProduct(slope, depthDelta) - lateralDelta;
    if (!denom)
        return false;
    const Wide mid = std::clamp((a.lateral - fixedProduct(slope, a.z)) * unit / denom, Wide(0), last);
    out.crossesCenter = (a.screen < center) != (b.screen < center);
    out.firstHeight = int(a.height);
    out.lastHeight = int(b.height);
    if (view.scale > 1) {
        const auto surface = prepareRaySurface({double(a.z), double(a.lateral)},
                                               {double(b.z), double(b.lateral)}, {0, 0}, 0, 1);
        auto physicalEdge = [&](const Endpoint &p) {
            if (p.z <= 0)
                return p.screen <= center ? 0.0 : double(view.width * view.scale);
            return (logicalCenter + double(view.focalPixels) * p.lateral / p.z) * view.scale;
        };
        const double first = physicalEdge(a), lastEdge = physicalEdge(b);
        const int past = sprites::coverageEdge(std::max(first, lastEdge), view.width * view.scale);
        for (int x = sprites::coverageEdge(std::min(first, lastEdge), view.width * view.scale); x < past;
             ++x) {
            const double ray = ((x + 0.5) / view.scale - logicalCenter) / view.focalPixels;
            const auto hit = intersectPreparedRay(surface, {1, ray});
            if (!hit || hit->distance < 1)
                continue;
            const double half = view.heightNumerator / hit->distance;
            out.columns.push_back({x, 63 - std::min(63, int(hit->position * 64)), int(half),
                                   Wide(hit->distance), half * view.scale, 1 - hit->position});
        }
    } else {
        const Wide count = 1 + std::abs(b.screen - a.screen) / unit;
        const Wide reciprocal = (1 << 26) / count;
        // Fit the U phase through the start, midpoint and end. The reciprocal
        // is Q26; preserve both product truncations in the second difference.
        const Wide linear = 4 * (mid - a.u) - (b.u - a.u);
        const Wide curvature =
            math::fixedFloor<(1 << 26)>(fixedProduct(b.u - a.u - linear, reciprocal) * reciprocal);
        Wide phase = a.u * 1024, step = fixedProduct(linear, reciprocal) + curvature;
        const Wide depthStep = math::fixedFloor<(1 << 26)>(depthDelta * reciprocal);
        const Wide change = std::abs(b.height - a.height);
        for (Wide i = 0; i < count; ++i) {
            const Wide x = a.screen / unit + (b.screen >= a.screen ? i : -i);
            // Nearest-error raster for a shallow slope, inverse error walk for a steep one.
            const Wide advance = change <= count
                                     ? (2 * i * change + count) / (2 * count)
                                     : (i ? ((2 * i - 1) * change + 2 * count - 1) / (2 * count) : 0);
            const Wide height = a.height + (b.height < a.height ? -advance : advance);
            const Wide column = 63 - math::fixedFloor<(1 << 20)>(phase);
            if (x >= 0 && x < view.width)
                out.columns.push_back({int(x), int(column >= 0 && column < 64 ? column : 63), int(height),
                                       a.z + i * depthStep, double(height), std::clamp(1 - double(phase) / (1 << 26), 0., 1.)});
            phase += step;
            step += 2 * curvature;
        }
    }
    return !out.columns.empty();
}
} // namespace vortex::first_person
