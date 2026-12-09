#pragma once
#include <algorithm>
#include <cstdint>

namespace vortex {
// Visit integer pixel centers in increasing x order (increasing y for verticals).
// Half-step ties advance the minor axis. Optionally omit the bottom endpoint of
// verticals; a coincident pair emits one pixel only with inclusive endpoints.
// Callback is synchronous and owns clipping and destination storage.
enum class VerticalEndpoint { Include, ExcludeBottom };
template<class Plot>
void visitIntegerLine(int x0,int y0,int x1,int y1,VerticalEndpoint vertical,Plot plot) {
    if (x0==x1) {
        const auto first=std::min(y0,y1);
        const std::int64_t past=std::int64_t(std::max(y0,y1))+(vertical==VerticalEndpoint::Include);
        for (std::int64_t y=first;y<past;++y) plot(x0,int(y));
        return;
    }
    if (x0>x1) { std::swap(x0,x1); std::swap(y0,y1); }
    const std::int64_t dx=std::int64_t(x1)-x0;
    const int step=y0<=y1 ? 1 : -1;
    const std::int64_t dy=(std::int64_t(y1)-y0)*step;
    const auto major=std::max(dx,dy), minor=std::min(dx,dy);
    auto error=2*minor-major;
    for (;;) {
        plot(x0,y0);
        if (x0==x1 && y0==y1) return;
        const bool diagonal=error>=0;
        if (dx>=dy || diagonal) ++x0;
        if (dx<dy || diagonal) y0+=step;
        error+=2*minor;
        if (diagonal) error-=2*major;
    }
}
}
