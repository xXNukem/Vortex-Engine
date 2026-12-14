#include <vortex/render/first_person/raycast/tabulated_projection.h>

#include "../grid_arithmetic.h"

#include <vortex/core/math/constants.h>
#include <vortex/render/first_person/raycast/raycast_geometry.h>
#include <vortex/render/first_person/render_workers.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <vector>

namespace vortex::first_person {
namespace {
bool verticalFace(unsigned face) { return face==gridMinX || face==gridMaxX; }
constexpr GridArithmetic gridMath{"Grid projection exceeds fixed-point range"};

CrossingAxis axis(unsigned pos, unsigned along, int sign, int alongSign, int basis, int alongBasis, int slope) {
    if (slope < 0) throw std::invalid_argument("Negative slope magnitude");
    const int alongStep = gridMath.product16(alongBasis, slope);
    const int step = gridMath.narrow(std::int64_t(sign) * basis + std::int64_t(alongSign) * alongStep);
    if (step <= 0) throw std::invalid_argument("Nonpositive crossing depth step");
    const auto first = [&](int increment) {
        const int part = gridMath.product16(pos & 65535, increment);
        return sign > 0 ? increment - part : part;
    };
    return {int(pos >> 16), sign, first(step), step,
            gridMath.narrow(int(along & 65535) + std::int64_t(alongSign)*first(slope)), alongSign*slope};
}
}

int perspectiveFocal(int referenceWidth,double horizontalDegrees) {
    if (referenceWidth<=0 || !(horizontalDegrees>0 && horizontalDegrees<180))
        throw std::invalid_argument("Invalid field of view");
    const double focal=std::round(referenceWidth*.5/std::tan(horizontalDegrees*math::pi/360.));
    if (!(focal>=1 && focal<=std::numeric_limits<int>::max()))
        throw std::out_of_range("Unrepresentable focal length");
    return int(focal);
}

std::vector<int> perspectiveOffsets(int width,int focalPixels,int quarterTurn) {
    if (width<4 || width%2 || focalPixels<1 || quarterTurn<1 || quarterTurn>16384)
        throw std::invalid_argument("Invalid perspective table dimensions");
    std::vector<int> offsets(width);
    const double units=2.*quarterTurn/math::pi;
    for (int i=0;i<width;++i)
        offsets[i]=int(std::lround(units*std::atan2(width*.5-i,double(focalPixels))));
    return offsets;
}

FixedDirection tableDirection(const std::int32_t* quarter, std::size_t count, int heading) {
    if (!quarter || !count || count > 16384) throw std::invalid_argument("Invalid quarter-turn table");
    const int turn = int(count)*4;
    int angle = heading % turn;
    if (angle < 0) angle += turn;
    const auto a = static_cast<std::uint16_t>(angle);
    const auto i = std::size_t(angle) % count;
    const auto s = quarter[i], c = quarter[count-1-i];
    if (s < 0 || c < 0 || s > 65536 || c > 65536) throw std::invalid_argument("Invalid direction magnitude");
    switch (std::size_t(angle) / count) {
    case 0: return {a, c, s};
    case 1: return {a, -s, c};
    case 2: return {a, -c, -s};
    default: return {a, s, -c};
    }
}
std::vector<FixedDirection> tableColumns(const std::int32_t* quarter, std::size_t count,
    const int* offsets, int nativeWidth, int scale, int heading) {
    std::vector<FixedDirection> rays;
    tableColumns(quarter,count,offsets,nativeWidth,scale,heading,rays);
    return rays;
}

void tableColumns(const std::int32_t* quarter, std::size_t count,
    const int* offsets, int nativeWidth, int scale, int heading,std::vector<FixedDirection>& rays) {
    if (!offsets || nativeWidth < 4 || nativeWidth%2 || scale < 1)
        throw std::invalid_argument("Invalid projection width or scale");
    const int width = gridMath.narrow(std::int64_t(nativeWidth)*scale);
    const int centre = width / 2;
    const int nativeCentre = nativeWidth / 2;
    rays.resize(width);
    for (int i=0; i<width; ++i) {
        const double source = i <= centre ? double(i)/scale :
            nativeCentre + double(i - centre) * (nativeCentre - 1) / (centre - 1);
        const int left=int(source), right=std::min(left+1,nativeWidth-1);
        const auto offset=std::lround(offsets[left]+(source-left)*(double(offsets[right])-offsets[left]));
        rays[i]=tableDirection(quarter,count,gridMath.narrow(std::int64_t(heading)+offset));
    }
}

int CrossingAxis::depth(int entered) const {
    return gridMath.narrow(first_depth + (sign*(std::int64_t(entered)-cell)-1)*depth_step);
}
std::uint16_t CrossingAxis::coordinate(int entered) const {
    return std::uint16_t(first_coordinate + (sign*(std::int64_t(entered)-cell)-1)*coordinate_step);
}
GridRay GridProjection::traversal_ray() const {
    auto start=[](const CrossingAxis& a) {
        const double fraction=double(a.first_depth)/a.depth_step;
        return a.cell+(a.sign>0 ? 1-fraction : fraction);
    };
    return {{start(x),start(y)},{x.sign*65536./x.depth_step,y.sign*65536./y.depth_step}};
}
bool GridProjection::simultaneous(int cx,int cy) const {
    return cx!=x.cell && cy!=y.cell && x.depth(cx)==y.depth(cy);
}
FixedCrossing GridProjection::crossing(const RayCellInterval& cell,unsigned face,bool inset) const {
    const bool vertical = verticalFace(face);
    const auto& axis=vertical ? x : y;
    const int entered=vertical ? cell.x : cell.y;
    FixedCrossing hit{axis.depth(entered),axis.coordinate(entered)};
    if (inset) {
        const int quarter=axis.depth_step/4;
        const int insetStep = (cell.entryFaces & face) ? quarter : axis.depth_step - 3 * quarter;
        hit.depth = gridMath.narrow(std::int64_t(hit.depth) + insetStep);
        const bool diagonal=(cell.entryFaces&(gridMinX|gridMaxX)) && (cell.entryFaces&(gridMinY|gridMaxY));
        hit.coordinate=diagonal ? 0 : std::uint16_t(2*(std::int64_t(hit.coordinate)+axis.coordinate_step/4-16384));
    }
    return hit;
}
std::vector<GridProjection> projectGridColumns(const int* slopes,std::size_t count,
    std::uint32_t x,std::uint32_t y,const std::vector<FixedDirection>& columns) {
    std::vector<GridProjection> result;
    projectGridColumns(slopes,count,x,y,columns,result);
    return result;
}

void projectGridColumns(const int* slopes,std::size_t count,
    std::uint32_t x,std::uint32_t y,const std::vector<FixedDirection>& columns,std::vector<GridProjection>& result) {
    if (!slopes || !count || count>16384) throw std::invalid_argument("Invalid slope table");
    result.clear();
    if (columns.empty()) return;
    const auto forward=columns[columns.size()/2];
    result.reserve(columns.size());
    for (auto ray : columns) {
        const int quadrant=ray.heading/int(count), index=ray.heading%int(count);
        if (quadrant>3) throw std::invalid_argument("Direction outside slope table");
        const int tangent=slopes[index], complement=slopes[std::min(int(count)-1,int(count)-index)];
        const int sx=(quadrant==1 || quadrant==2) ? -1 : 1, sy=quadrant>=2 ? -1 : 1;
        result.push_back({axis(x,y,sx,sy,forward.dx,forward.dy,quadrant%2 ? complement : tangent),
                          axis(y,x,sy,sx,forward.dy,forward.dx,quadrant%2 ? tangent : complement)});
    }
}
std::optional<GridContact> gridCellContact(GridCellShape shape, const GridRay& ray, const RayCellInterval& c) {
    if (!c.entryFaces) return {};
    const unsigned xf = ray.direction.x >= 0 ? gridMinX : gridMaxX;
    const unsigned yf = ray.direction.y >= 0 ? gridMinY : gridMaxY;
    if (shape == GridCellShape::full) {
        const unsigned face = c.entryFaces & yf ? yf : xf;
        const double along = verticalFace(face) ? ray.origin.y + c.enter * ray.direction.y
                                            : ray.origin.x + c.enter * ray.direction.x;
        return GridContact{c.enter, along - std::floor(along), face};
    }
    // A diagonal entry uses the first quarter of the Y depth increment.
    if (c.entryFaces == (xf | yf))
        return GridContact{c.enter + .25 / std::abs(ray.direction.y), 0, yf};
    std::optional<GridContact> nearest;
    // Each face accepts the half-open interval [1/4,3/4).
    for (const unsigned face : {yf, xf}) {
        const double x = c.x + (face == gridMaxX ? .75 : .25);
        const double y = c.y + (face == gridMaxY ? .75 : .25);
        const Point end = verticalFace(face) ? Point{x, y + .5} : Point{x + .5, y};
        const auto edge = prepareRaySurface({x,y}, end, ray.origin, 0, 1);
        const auto hit = intersectPreparedRay(edge, ray.direction);
        if (hit && hit->position < 1 && hit->distance >= c.enter && hit->distance < c.leave &&
            (!nearest || hit->distance < nearest->distance))
            nearest = GridContact{hit->distance, hit->position, face};
    }
    return nearest;
}

FixedCrossing ProjectedCell::entry() const {
    const bool crossedY=cell.entryFaces & (gridMinY|gridMaxY);
    const auto& axis=crossedY ? projection.y : projection.x;
    const int entered=crossedY ? cell.y : cell.x;
    return {axis.depth(entered),axis.coordinate(entered)};
}
std::optional<ProjectedCell::Hit> ProjectedCell::surface(GridCellShape shape) const {
    auto c=cell;
    const bool inset=shape==GridCellShape::quarterInset;
    if (inset && projection.simultaneous(c.x,c.y)) {
        c.entryFaces=(projection.x.sign>0 ? gridMinX : gridMaxX) |
                     (projection.y.sign>0 ? gridMinY : gridMaxY);
    }
    const auto contact=gridCellContact(shape,ray,c);
    if (!contact) return {};
    return Hit{contact->face,projection.crossing(c,contact->face,inset)};
}
void visitProjectedCells(RenderWorkers& workers,int width,int height,
    const std::vector<GridProjection>& columns,ProjectedCellVisitor visitor,void* context) {
    std::vector<GridRay> rays;
    visitProjectedCells(workers,width,height,columns,rays,visitor,context);
}

void visitProjectedCells(RenderWorkers& workers,int width,int height,
    const std::vector<GridProjection>& columns,std::vector<GridRay>& rays,ProjectedCellVisitor visitor,void* context) {
    if (!visitor || width<=0 || height<=0) throw std::invalid_argument("Invalid projected cell visitor");
    rays.clear();
    rays.reserve(columns.size());
    for (const auto& column:columns) rays.push_back(column.traversal_ray());
    struct Batch {
        const std::vector<GridProjection>& columns;
        const std::vector<GridRay>& rays;
        ProjectedCellVisitor visitor;
        void* context;
    } batch{columns,rays,visitor,context};
    workers.visitGridRays({{0,0},width,height,1},rays.data(),rays.size(),
        [](void* data,std::size_t i,GridRayTraversal& cursor) {
            const auto& batch=*static_cast<const Batch*>(data);
            RayCellInterval cell;
            while (cursor.next(cell) && batch.visitor(batch.context,i,{batch.columns[i],batch.rays[i],cell})) {}
        },&batch);
}

}
