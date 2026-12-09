#pragma once
#include <vortex/core/geometry/incremental_line.h>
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
    IncrementalLine line(std::int64_t(x1)-x0,std::int64_t(y1)-y0);
    for (;;) {
        plot(x0,y0);
        if (x0==x1 && y0==y1) return;
        line.advance([&](bool verticalAxis,int sign) {
            (verticalAxis?y0:x0)+=sign;
            return true;
        });
    }
}
}
