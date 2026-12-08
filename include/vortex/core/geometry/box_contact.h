#pragma once
#include "vortex/core/geometry/point.h"
#include <optional>

namespace vortex {
enum class BoxBoundary { closed, halfOpen };
enum class BoxFace { minX,minY,maxX,maxY };
// Correct a point entering an axis-aligned box. Test vertical faces first;
// initial overlap has no entry face. The output is moved to the face plus skin.
inline std::optional<BoxFace> resolveBoxEntry(Point before,Point& next,Point lo,Point hi,
                                              BoxBoundary boundary,double skin=0) {
    if (next.x<lo.x || next.y<lo.y || next.x>hi.x || next.y>hi.y ||
        (boundary==BoxBoundary::halfOpen && (next.x==hi.x || next.y==hi.y))) return {};
    if (before.y>=hi.y) { next.y=hi.y+skin; return BoxFace::maxY; }
    if (before.y<=lo.y) { next.y=lo.y-skin; return BoxFace::minY; }
    if (before.x>=hi.x) { next.x=hi.x+skin; return BoxFace::maxX; }
    if (before.x<=lo.x) { next.x=lo.x-skin; return BoxFace::minX; }
    return {};
}
}
