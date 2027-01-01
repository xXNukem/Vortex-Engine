#pragma once
#include "stepped_grid.h"
#include <algorithm>
#include <climits>
#include <stdexcept>
#include <vector>

namespace vortex::first_person {

// A column is built in horizon-relative integer rows, increasing downwards.
// All ranges are half-open. Unclipped bounds preserve the material's phase.
// See tests/vortex/stepped_column.cpp for a complete producer and clipping cases.
struct ProjectedBand {
    int from, to, begin, end;
    bool upper;
    bool visible() const { return begin < end; }
    int skipped() const { return upper ? to - end : begin - from; }
};

struct SteppedSlice {
    SteppedGrid entry, exit;
    SteppedGrid::Step delta;
    int nearDepth, farDepth;
    bool enteredX;
    ProjectedBand lowerWall, upperWall, roof, ground;
};

struct ColumnAperture {
    int depth, top, bottom;
};

// Reuse one instance per tracing thread. No callback or source data is retained.
// Camera policy supplies initial ray and depth, traversal caps, map bounds, a
// step-to-depth metric (nonnegative), and signed floor/ceiling numerators at
// each cell. Depth and numerators share units so division gives screen rows,
// truncated towards zero. Inputs and projected differences must fit int.
// Trace replaces openings; query them until the next trace. A throwing visitor
// aborts this column; call trace again before using subsequent results.
class SteppedColumn {
    std::vector<ColumnAperture> openings_;

public:
    struct Heights {
        int floor, ceiling;
    };
    template <class HeightsAt, class Distance, class Visit>
    void trace(SteppedGrid ray, ColumnAperture view, int columns, int rows, int limit, int farClip,
               HeightsAt heights, Distance distance, Visit visit) {
        openings_.clear();
        if (view.depth <= 0 || ray.speedX <= 0 || ray.speedY <= 0 || ray.period <= 0 || columns <= 0 ||
            rows <= 0 || limit < 0)
            throw std::invalid_argument("Invalid stepped view");
        openings_.push_back(view);
        bool crossedX = false;
        int floor = 0, ceiling = 0;
        auto clip = [&](int from, int to, bool upper, bool wall) {
            ProjectedBand band{from, to, std::max(view.top, from), std::min(view.bottom, to), upper};
            // A reversed plane interval may close the aperture at the next
            // boundary. A reversed wall instead faces the neighbouring cell.
            if ((!wall || to > from) && from < view.bottom && to >= view.top) {
                if (upper)
                    view.top = band.end;
                else
                    view.bottom = band.begin;
            }
            return band;
        };
        for (int i = 0; i < limit && view.depth < farClip && view.top < view.bottom; ++i) {
            if (unsigned(ray.column) >= unsigned(columns) || unsigned(ray.row) >= unsigned(rows)) break;
            auto cell = heights(ray.column, ray.row);
            const auto entry = ray;
            auto step = ray.next();
            const int advance = distance(step);
            if (advance < 0 || advance > INT_MAX - view.depth)
                throw std::out_of_range("Invalid stepped depth");
            const int nearZ = view.depth, farZ = nearZ + advance;
            int ground = cell.floor / nearZ, roof = cell.ceiling / nearZ;
            if (!i) {
                floor = ground;
                ceiling = roof;
                if (floor == ceiling) break;
            }
            auto lowerWall = clip(ground, floor, false, true);
            auto upperWall = clip(ceiling, roof, true, true);
            view.depth = farZ;
            openings_.push_back(view);
            floor = cell.floor / farZ;
            ceiling = cell.ceiling / farZ;
            auto upperPlane = clip(roof, ceiling, true, false);
            auto lowerPlane = clip(floor, ground, false, false);
            visit(SteppedSlice{entry, ray, step, nearZ, farZ, crossedX, lowerWall, upperWall, upperPlane,
                               lowerPlane});
            crossedX = step.crossedX;
        }
    }

    // The first strictly deeper boundary clips a billboard. Ties are occluded
    // by that boundary. The returned pointer is borrowed until the next trace.
    const ColumnAperture* opening(int depth) const {
        for (const auto& a : openings_)
            if (a.depth > depth) return &a;
        return nullptr;
    }
};

// Clamp laterally displaced origins to the last reachable point in each
// direction. Cell maps a candidate to a pair of integer grid coordinates.
// Passable handles out-of-map coordinates. Corner contacts require both
// adjacent cells to be open. Adjacent samples must cross at most one cell
// per axis. The caller owns output[0..width) and supplies a valid eye cell.
template <class Point, class Sample, class Cell, class Passable>
void clipGridOrigins(Point* output, int width, int center, Sample sample, Cell cell, Passable passable) {
    if (!output || center < 0 || center >= width) throw std::invalid_argument("Invalid origin range");
    output[center] = sample(0);
    for (int dir : {-1, 1}) {
        auto last = output[center];
        bool stopped = false;
        for (int i = center + dir; i >= 0 && i < width; i += dir) {
            if (!stopped) {
                auto next = sample(i - center);
                const auto [cx, cy] = cell(last);
                const auto [nx, ny] = cell(next);
                if (nx != cx || ny != cy)
                    stopped = !passable(nx, ny) ||
                              (nx != cx && ny != cy && (!passable(cx, ny) || !passable(nx, cy)));
                if (!stopped) last = next;
            }
            output[i] = last;
        }
    }
}
}
