#include "vortex/render/first_person/raycast/grid_traversal.h"
#include "vortex/render/first_person/render_workers.h"
#include "../../worker_pool.h"
#include "grid_clip.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>

namespace vortex {
void GridRayTraversal::advanceBoundary(Axis& axis) const
{
    if (!axis.step) {
        axis.next = std::numeric_limits<double>::infinity();
        return;
    }
    const int boundary = axis.cell + (axis.step > 0);
    axis.next = (axis.gridOrigin + boundary * grid_.cellSize - axis.origin) / axis.direction;
}

GridRayTraversal::GridRayTraversal(RayGridBounds grid, Point origin, Point direction)
    : grid_(grid)
{
    if (grid.width <= 0 || grid.height <= 0 || !(grid.cellSize > 0) ||
        !std::isfinite(grid.cellSize) || !std::isfinite(origin.x) || !std::isfinite(origin.y) ||
        !std::isfinite(direction.x) || !std::isfinite(direction.y) ||
        (direction.x == 0 && direction.y == 0)) return;

    double exit = std::numeric_limits<double>::infinity();
    auto clip = [&](double low, int count, double start, double speed) {
        const double high = low + count * grid.cellSize;
        return std::isfinite(low) && std::isfinite(high) && high > low &&
               !(speed == 0 && start == high) && detail::clipAxis(start, speed, low, high, enter_, exit);
    };
    if (!clip(grid.origin.x, grid.width, origin.x, direction.x) ||
        !clip(grid.origin.y, grid.height, origin.y, direction.y) || !(enter_ < exit)) return;

    auto initialize = [&](Axis& axis, double low, int count, double start, double speed,
                          unsigned minFace, unsigned maxFace) {
        axis.gridOrigin = low;
        axis.origin = start;
        axis.direction = speed;
        axis.step = (speed > 0) - (speed < 0);
        const double at = std::fma(enter_, speed, start);
        const double index = std::clamp(std::floor((at - low) / grid.cellSize), 0.0, double(count - 1));
        axis.cell = static_cast<int>(index);
        advanceBoundary(axis);
        // Rounding at clipped entry may place us in the cell just exited.
        if (axis.step && axis.next <= enter_) {
            axis.cell += axis.step;
            if (axis.cell < 0 || axis.cell >= count) return;
            advanceBoundary(axis);
        }
        if (axis.step) {
            const int near = axis.cell + (axis.step < 0);
            if ((low + near * grid.cellSize - start) / speed == enter_)
                entryFaces_ |= axis.step > 0 ? minFace : maxFace;
        }
    };
    initialize(x_, grid.origin.x, grid.width, origin.x, direction.x, gridMinX, gridMaxX);
    initialize(y_, grid.origin.y, grid.height, origin.y, direction.y, gridMinY, gridMaxY);
    active_ = x_.cell >= 0 && x_.cell < grid.width && y_.cell >= 0 && y_.cell < grid.height;
}

bool GridRayTraversal::next(RayCellInterval& interval)
{
    if (!active_) return false;
    const double leave = std::min(x_.next, y_.next);
    if (!std::isfinite(leave) || leave <= enter_) {
        active_ = false;
        return false;
    }
    interval = {x_.cell, y_.cell, enter_, leave, entryFaces_, gridNoFace};
    enter_ = leave;
    entryFaces_ = gridNoFace;
    auto crossBoundary = [&](Axis& axis, int count, unsigned minFace, unsigned maxFace) {
        if (axis.next != leave) return;
        interval.exitFaces |= axis.step > 0 ? maxFace : minFace;
        entryFaces_ |= axis.step > 0 ? minFace : maxFace;
        axis.cell += axis.step;
        if (axis.cell < 0 || axis.cell >= count) active_ = false;
        else advanceBoundary(axis);
    };
    crossBoundary(x_, grid_.width, gridMinX, gridMaxX);
    crossBoundary(y_, grid_.height, gridMinY, gridMaxY);
    return true;
}


void first_person::RenderWorkers::visitGridRays(RayGridBounds grid, const GridRay* rays,
                                                std::size_t count, GridRayVisitor visitor,
                                                void* context)
{
    detail::forRanges(pool_.get(), count, 32, [&](std::size_t begin, std::size_t end) {
        for (auto i = begin; i < end; ++i) {
            GridRayTraversal cursor(grid, rays[i].origin, rays[i].direction);
            visitor(context, i, cursor);
        }
    });
}

} // namespace vortex
