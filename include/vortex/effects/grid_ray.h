#pragma once

#include <vortex/core/geometry/spatial.h>
#include <vortex/core/geometry/vertical_range.h>
#include <vortex/render/first_person/raycast/grid_traversal.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>

namespace vortex::effects {
enum class GridSurface { wall, floor, ceiling, actor };
struct GridImpact {
    GridSurface surface;
    std::size_t id; // Row-major cell or caller-defined actor identifier.
    double distance;
    spatial::Vector point, normal;
};

// Cast a finite segment in a height grid, then optionally include upright cylinders.
// Supply finite world coordinates (+Z up), positive cell size and representable
// crossings as in GridRayTraversal. The segment includes both ends. Zero length
// produces no hit. The world is empty outside its grid. The synchronous, borrowed
// lookup returns a VerticalRange per column/row. Solid or closed ranges block entry.
// At an exact corner both adjoining sides must be open. World contacts win ties,
// then submission order. A start inside a blocker returns distance zero with a
// normal opposite the direction of travel. Independent values support parallel use.
// Link Vortex::CPU. See tests/vortex/grid_ray.cpp.
class GridCast {
public:
    template <class Lookup>
    GridCast(RayGridBounds bounds, spatial::Vector from, spatial::Vector to, Lookup lookup,
             std::uint32_t mask = ~std::uint32_t{0})
        : ray_{from, spatial::unit(to - from)}, range_(spatial::length(to - from)), mask_(mask) {
        if (!(range_ > 0) || bounds.width <= 0 || bounds.height <= 0 || !(bounds.cellSize > 0)) return;
        const auto d = ray_.direction;
        const auto index = [&](int x, int y) {
            return std::size_t(y) * bounds.width + x;
        };
        const auto visit = [&](int x, int y, double enter, double leave, unsigned faces) {
            const VerticalRange gap = lookup(x, y);
            const auto z = ray_.point(enter).z;
            if (gap.solid || z <= gap.floor || z >= gap.ceiling) {
                spatial::Vector normal = d * -1;
                if (faces & (gridMinX | gridMaxX))
                    normal = {d.x > 0 ? -1. : 1., 0, 0};
                else if (faces & (gridMinY | gridMaxY))
                    normal = {0, d.y > 0 ? -1. : 1., 0};
                record(GridSurface::wall, index(x, y), enter, normal);
            } else if (d.z != 0) {
                const bool up = d.z > 0;
                const double t = ((up ? gap.ceiling : gap.floor) - from.z) / d.z;
                if (t <= leave)
                    record(up ? GridSurface::ceiling : GridSurface::floor, index(x, y), t,
                           {0, 0, up ? -1. : 1.});
            }
        };
        if (d.x == 0 && d.y == 0) {
            const auto x = std::floor((from.x - bounds.origin.x) / bounds.cellSize);
            const auto y = std::floor((from.y - bounds.origin.y) / bounds.cellSize);
            if (x >= 0 && x < bounds.width && y >= 0 && y < bounds.height)
                visit(int(x), int(y), 0, range_, gridNoFace);
            return;
        }
        GridRayTraversal cursor(bounds, from.xy(), d.xy());
        RayCellInterval cell{};
        while (!hit_ && cursor.next(cell) && cell.enter <= range_) {
            const auto xFace = cell.entryFaces & (gridMinX | gridMaxX);
            const auto yFace = cell.entryFaces & (gridMinY | gridMaxY);
            if (cell.enter > 0 && xFace && yFace) {
                const int px = cell.x + (d.x > 0 ? -1 : 1);
                const int py = cell.y + (d.y > 0 ? -1 : 1);
                if (px >= 0 && px < bounds.width && py >= 0 && py < bounds.height) {
                    visit(cell.x, py, cell.enter, cell.enter, xFace);
                    visit(px, cell.y, cell.enter, cell.enter, yFace);
                }
            }
            visit(cell.x, cell.y, cell.enter, cell.leave, cell.entryFaces);
        }
    }

    // Add a closed cylinder, in the same units. Only positive radius, nonempty
    // height intervals and overlapping mask bits participate. No retained inputs.
    void cylinder(std::size_t id, Point center, double radius, double bottom, double top,
                  std::uint32_t flags = ~std::uint32_t{0}) {
        if (!(flags & mask_) || !(range_ > 0 && top > bottom && radius > 0)) return;
        const auto d = ray_.direction;
        const auto delta = ray_.origin - spatial::at(center, 0);
        const double a = d.x * d.x + d.y * d.y;
        const double c = delta.x * delta.x + delta.y * delta.y - radius * radius;
        double enter = -std::numeric_limits<double>::infinity(), leave = range_;
        if (a > 0) {
            const auto b = delta.x * d.x + delta.y * d.y;
            const auto disc = b * b - a * c;
            if (disc < 0) return;
            const auto root = std::sqrt(disc);
            enter = (-b - root) / a;
            leave = std::min(leave, (-b + root) / a);
        } else if (c > 0) {
            return;
        }
        bool cap = false;
        if (d.z != 0) {
            const double low = (bottom - delta.z) / d.z, high = (top - delta.z) / d.z;
            cap = std::min(low, high) > enter;
            enter = std::max(enter, std::min(low, high));
            leave = std::min(leave, std::max(low, high));
        } else if (delta.z < bottom || delta.z > top) {
            return;
        }
        if (leave < 0 || enter > leave) return;
        auto normal = d * -1;
        if (enter >= 0) {
            const auto r = delta + d * enter;
            normal = cap ? spatial::Vector{0, 0, d.z > 0 ? -1. : 1.} : spatial::unit({r.x, r.y, 0});
        }
        record(GridSurface::actor, id, std::max(0., enter), normal);
    }

    std::optional<GridImpact> hit() const { return hit_; }

private:
    spatial::Ray ray_;
    double range_;
    std::uint32_t mask_;
    std::optional<GridImpact> hit_;
    void record(GridSurface surface, std::size_t id, double t, spatial::Vector normal) {
        if (t >= 0 && t <= range_ && (!hit_ || t < hit_->distance))
            hit_ = GridImpact{surface, id, t, ray_.point(t), normal};
    }
};
}
