#pragma once

#include "vortex/core/geometry/slide.h"

namespace vortex {
// Unit grid, increasing x to the right and y down. Triangles are named
// for the corner on the filled side. See vortex_world_queries.
enum class CellShape { empty, full, northEast, southEast, southWest, northWest, inset };
enum class CellSide { north, west, south, east, diagonal };

// Directed boundary in stable order. The diagonal is last. The callback
// borrows no storage and receives one segment and its geometric side.
template<class Emit>
void visitCellBoundary(CellShape shape, Point origin, Emit emit) {
    if (shape == CellShape::empty) return;
    const double inset = shape == CellShape::inset ? .25 : 0.;
    const Point nw{origin.x + inset, origin.y + inset};
    const Point se{origin.x + 1 - inset, origin.y + 1 - inset};
    const Point ne{se.x, nw.y}, sw{nw.x, se.y};
    const bool box = shape == CellShape::full || shape == CellShape::inset;
    if (box || shape == CellShape::northEast || shape == CellShape::northWest)
        emit(Segment{ne, nw}, CellSide::north);
    if (box || shape == CellShape::southWest || shape == CellShape::northWest)
        emit(Segment{nw, sw}, CellSide::west);
    if (box || shape == CellShape::southWest || shape == CellShape::southEast)
        emit(Segment{sw, se}, CellSide::south);
    if (box || shape == CellShape::northEast || shape == CellShape::southEast)
        emit(Segment{se, ne}, CellSide::east);
    switch (shape) {
    case CellShape::northEast: emit(Segment{nw, se}, CellSide::diagonal); break;
    case CellShape::southEast: emit(Segment{ne, sw}, CellSide::diagonal); break;
    case CellShape::southWest: emit(Segment{se, nw}, CellSide::diagonal); break;
    case CellShape::northWest: emit(Segment{sw, ne}, CellSide::diagonal); break;
    default: break;
    }
}

// Quantized local samples in [0,resolution). Diagonal ties are empty.
// Inset boxes include the first sample and exclude the past edge.
constexpr bool containsCellSample(CellShape shape, int x, int y, int resolution) {
    if (x < 0 || y < 0 || x >= resolution || y >= resolution) return false;
    switch (shape) {
    case CellShape::full: return true;
    case CellShape::northEast: return x > y;
    case CellShape::southEast: return x > resolution - 1 - y;
    case CellShape::southWest: return x < y;
    case CellShape::northWest: return x < resolution - 1 - y;
    case CellShape::inset:
        return x * 4LL >= resolution && x * 4LL < 3LL * resolution &&
               y * 4LL >= resolution && y * 4LL < 3LL * resolution;
    default: return false;
    }
}
} // namespace vortex
