#pragma once
#include <algorithm>
#include <cstdint>
#include <stdexcept>

namespace vortex {
// Visit the intersection of a square and a zero-based grid in row-major
// order. Radius is inclusive. A true predicate stops the scan immediately.
// Coordinates may lie outside the grid. Empty intersections return false.
template<class Visit>
bool anyNeighbor(int width,int height,std::int64_t x,std::int64_t y,int radius,bool includeCenter,Visit visit) {
    if (radius<0) throw std::invalid_argument("Negative neighborhood radius");
    if (width<=0 || height<=0 || x< -std::int64_t(radius) || y< -std::int64_t(radius) ||
        x>=std::int64_t(width)+radius || y>=std::int64_t(height)+radius) return false;
    const auto left=std::max<std::int64_t>(0,std::int64_t(x)-radius);
    const auto top=std::max<std::int64_t>(0,std::int64_t(y)-radius);
    const auto right=std::min<std::int64_t>(width-1,std::int64_t(x)+radius);
    const auto bottom=std::min<std::int64_t>(height-1,std::int64_t(y)+radius);
    for (auto row=top;row<=bottom;++row)
        for (auto col=left;col<=right;++col)
            if ((includeCenter || col!=x || row!=y) && visit(int(col),int(row))) return true;
    return false;
}
}
