#pragma once
#include <vortex/core/geometry/incremental_line.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <utility>

namespace vortex {
enum class VerticalEndpoint { Include, ExcludeBottom };
namespace line_detail {
// Clip along the major axis before rasterization. Seeking on the original
// line keeps the exact minor error and dash phase when the source is offscreen.
template<class Plot>
void visit(int x,int y,int u,int v,bool directed,VerticalEndpoint vertical,
           int left,int top,int right,int bottom,Plot plot) {
    if (!directed && (x>u || (x==u && y>v))) { std::swap(x,u); std::swap(y,v); }
    const auto dx=std::int64_t(u)-x,dy=std::int64_t(v)-y;
    const bool steep=std::abs(dy)>std::abs(dx);
    const auto sign=std::int64_t((steep?dy:dx)<0 ? -1 : 1);
    const auto start=std::int64_t(steep?y:x);
    const auto a=sign*((steep?top:left)-start),b=sign*((steep?bottom:right)-start);
    const auto first=std::max<std::int64_t>(0,std::min(a,b));
    const auto last=std::min(std::abs(steep?dy:dx)-(dx==0 && vertical==VerticalEndpoint::ExcludeBottom),
                             std::max(a,b));
    if (first>last) return;
    IncrementalLine line(dx,dy);
    const auto minor=line.seek(std::uint32_t(first),directed);
    x=int(x+(dx<0?-1:1)*(steep?minor:first));
    y=int(y+(dy<0?-1:1)*(steep?first:minor));
    for (auto index=first;;++index) {
        if (x>=left && x<=right && y>=top && y<=bottom) plot(x,y,std::uint32_t(index));
        if (index==last) return;
        line.advance([&](bool axis,int direction) {
            (axis?y:x)+=direction;
            return true;
        });
    }
}
}

// Visit integer pixel centers in increasing x order (increasing y for verticals).
// Half-step ties advance the minor axis. Optionally omit the bottom endpoint of
// verticals. A coincident pair emits one pixel only with inclusive endpoints.
// Callback is synchronous and owns clipping and destination storage.
template<class Plot>
void visitIntegerLine(int x0,int y0,int x1,int y1,VerticalEndpoint vertical,Plot plot) {
    using Limits=std::numeric_limits<int>;
    line_detail::visit(x0,y0,x1,y1,false,vertical,Limits::min(),Limits::min(),Limits::max(),Limits::max(),
                       [&](int x,int y,auto){plot(x,y);});
}
}
