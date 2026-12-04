#pragma once

#include "vortex/core/geometry/point.h"

namespace vortex {

struct GridRay {
    Point origin, direction;
};

struct RayGridBounds {
    Point origin;
    int width, height; // Cell counts.
    double cellSize;
};

enum GridFace : unsigned {
    gridNoFace = 0, gridMinX = 1, gridMaxX = 2, gridMinY = 4, gridMaxY = 8
};

struct RayCellInterval {
    int x, y;
    double enter, leave; // Parameters along origin + t * direction, t >= 0.
    unsigned entryFaces, exitFaces; // Two bits at exact corner crossings.
};

// Caller-owned cursor, allocation-free and independent per ray. Keep advancing
// with next() or stop at any cell. Inputs must be finite, and cell boundaries
// and crossing parameters representable as distinct doubles. Directions need
// not be normalized. Empty grids, stationary rays and point contacts yield no
// intervals. Axial rays on a grid line belong to its positive-coordinate side.
class GridRayTraversal {
public:
    GridRayTraversal(RayGridBounds grid, Point origin, Point direction);
    bool next(RayCellInterval& interval);

private:
    struct Axis {
        int cell = 0, step = 0;
        double gridOrigin = 0, origin = 0, direction = 0, next = 0;
    };
    void advanceBoundary(Axis& axis) const;
    Axis x_, y_;
    RayGridBounds grid_;
    double enter_ = 0;
    unsigned entryFaces_ = gridNoFace;
    bool active_ = false;
};

} // namespace vortex
