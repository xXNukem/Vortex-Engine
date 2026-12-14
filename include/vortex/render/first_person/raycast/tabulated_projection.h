#pragma once

#include <vortex/render/first_person/raycast/grid_traversal.h>
#include <cstddef>
#include <cstdint>
#include <vector>
#include <optional>

namespace vortex::first_person {

// Directions and cell coordinates use signed 16.16. Headings wrap in four
// equal quadrants. Tables are borrowed only during each synchronous call.
struct FixedDirection { std::uint16_t heading; std::int32_t dx, dy; };
FixedDirection tableDirection(const std::int32_t* quarter, std::size_t count, int heading);
// Rectilinear lens. Offsets in signed heading units, positive to the left.
// The central interval may be replaced by an authored table before interpolation.
std::vector<int> perspectiveOffsets(int width,int focalPixels,int quarterTurn);
int perspectiveFocal(int referenceWidth,double horizontalDegrees);
// Even native width, integer enlargement. Interpolation anchors both edges
// and the forward column. Half-way signed offsets round away from zero.
std::vector<FixedDirection> tableColumns(const std::int32_t* quarter, std::size_t count,
    const int* offsets, int nativeWidth, int scale, int heading);

// The first crossing enters cell + sign. Coordinates wrap modulo one cell.
struct CrossingAxis {
    int cell, sign, first_depth, depth_step, first_coordinate, coordinate_step;
    int depth(int entered) const;
    std::uint16_t coordinate(int entered) const;
};
struct FixedCrossing { int depth; std::uint16_t coordinate; };
struct GridProjection {
    CrossingAxis x, y;
    GridRay traversal_ray() const;
    bool simultaneous(int cellX, int cellY) const;
    // A centred half-cell surface. On a perpendicular entry subtract three
    // truncated quarters from the next line. A diagonal entry starts at U=0.
    FixedCrossing crossing(const RayCellInterval&, unsigned face, bool quarterInset) const;
};
// Positive forward-depth increments are required. The centre column selects
// the forward axis. Invalid tables or unrepresentable depths throw.
std::vector<GridProjection> projectGridColumns(const int* slopes, std::size_t count,
    std::uint32_t x, std::uint32_t y, const std::vector<FixedDirection>& columns);
enum class GridCellShape { full, quarterInset };
struct GridContact { double distance, u; unsigned face; };
// Half-open faces. A diagonal entry selects Y, and an inset diagonal starts
// at U=0. Distances use the same parameter as the input ray.
std::optional<GridContact> gridCellContact(GridCellShape, const GridRay&, const RayCellInterval&);

struct ProjectedCell {
    const GridProjection& projection;
    const GridRay& ray;
    RayCellInterval cell;
    // At a two-axis entry, use Y for the fixed coordinate.
    FixedCrossing entry() const;
    struct Hit { unsigned face; FixedCrossing sample; };
    std::optional<Hit> surface(GridCellShape) const;
};
class RenderWorkers;
// Visit cells near to far, stopping a column on false. The projected grid
// has unit cells anchored at zero. Callbacks borrow references until return.
using ProjectedCellVisitor = bool (*)(void*, std::size_t column, const ProjectedCell&);
void visitProjectedCells(RenderWorkers&, int gridWidth, int gridHeight,
    const std::vector<GridProjection>&, ProjectedCellVisitor, void* context);

// Overloads with caller-owned storage retain capacity across frames.
void tableColumns(const std::int32_t* quarter,std::size_t count,const int* offsets,
    int nativeWidth,int scale,int heading,std::vector<FixedDirection>&);
void projectGridColumns(const int* slopes,std::size_t count,std::uint32_t x,std::uint32_t y,
    const std::vector<FixedDirection>&,std::vector<GridProjection>&);
void visitProjectedCells(RenderWorkers&,int gridWidth,int gridHeight,const std::vector<GridProjection>&,
    std::vector<GridRay>& scratch,ProjectedCellVisitor,void* context);

}
