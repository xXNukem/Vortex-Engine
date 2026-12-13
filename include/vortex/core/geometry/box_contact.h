#pragma once
#include "vortex/core/geometry/point.h"
#include <optional>
#include <cstddef>
#include <algorithm>

namespace vortex {
enum class BoxBoundary { closed, halfOpen };
enum class BoxFace { minX,minY,maxX,maxY };
// Inclusive axis-aligned bounds for the broad phase of a sweep.
struct BoxBounds {
    Point low,high;
    bool contains(Point p) const { return contains(p,BoxBoundary::closed); }
    bool contains(Point p,BoxBoundary boundary) const {
        return contains(p,boundary,boundary);
    }
    bool contains(Point p,BoxBoundary x,BoxBoundary y) const {
        return p.x>=low.x && p.y>=low.y &&
            (x==BoxBoundary::closed ? p.x<=high.x : p.x<high.x) &&
            (y==BoxBoundary::closed ? p.y<=high.y : p.y<high.y);
    }
    bool overlapsMotion(Point a,Point b) const {
        return std::min(a.x,b.x)<=high.x && std::max(a.x,b.x)>=low.x &&
               std::min(a.y,b.y)<=high.y && std::max(a.y,b.y)>=low.y;
    }
};
// Correct a point entering an axis-aligned box. Test vertical faces first;
// initial overlap has no entry face. The output is moved to the face plus skin.
inline std::optional<BoxFace> resolveBoxEntry(Point before,Point& next,Point lo,Point hi,
                                              BoxBoundary boundary,double skin=0) {
    if (!BoxBounds{lo,hi}.contains(next,boundary)) return {};
    if (before.y>=hi.y) { next.y=hi.y+skin; return BoxFace::maxY; }
    if (before.y<=lo.y) { next.y=lo.y-skin; return BoxFace::minY; }
    if (before.x>=hi.x) { next.x=hi.x+skin; return BoxFace::maxX; }
    if (before.x<=lo.x) { next.x=lo.x-skin; return BoxFace::minX; }
    return {};
}
// Resolve object bounds in their native order. Every test uses the same
// previous position and the proposal corrected by earlier objects. A missing
// bound skips the object. Publish the entry face immediately, before the next
// candidate (for example to update a borrowed actor orientation).
template<class Bounds,class Hit>
Point resolveBoxEntries(Point previous,Point proposal,std::size_t count,BoxBoundary boundary,
                        Bounds bounds,Hit hit,double skin=0) {
    for (std::size_t i=0;i<count;++i) {
        const auto box=bounds(i);
        if (!box) continue;
        if (const auto face=resolveBoxEntry(previous,proposal,box->low,box->high,boundary,skin))
            hit(i,*face);
    }
    return proposal;
}

}
