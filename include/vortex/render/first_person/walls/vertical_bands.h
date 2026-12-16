#pragma once

#include "vortex/core/geometry/vertical_range.h"
#include "vortex/render/first_person/raycast/raycast_geometry.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <vector>

namespace vortex::first_person {

// Directed XY boundary. The left space lies to the left when walking a -> b.
// A physical finish closes that side. Lower/upper belong to the raised floor
// and lowered ceiling respectively. A solid side supplies its own finish.
struct BoundarySide {
    VerticalRange space;
    std::uint16_t lower = 0, upper = 0, solid = 0;
    std::optional<std::uint16_t> physical = {};
};

struct VerticalBand {
    PreparedRaySurface surface;
    double bottom, top;
    bool masked = false;
    double u = 0, du = 1, v = 0, dv = 1; // Normalized origin and signed U / positive V extents.
};

// Append visible, non-overlapping intervals facing origin. Prepare once per
// origin or boundary change. Supply valid spaces, finite points and a nonzero
// edge. Output is caller-owned. Set masked for binary cutouts after binding
// materials. Calls with distinct output vectors may run concurrently.
// See tests/vortex/vertical_regions.cpp.
inline void appendBoundary(std::vector<VerticalBand>& out, Point a, Point b, Point origin,
                           const BoundarySide& left, const BoundarySide& right) {
    auto surface = prepareRaySurface(a,b,origin,0,1);
    const bool fromRight = surface.facesCamera;
    const auto& nearSide = fromRight ? right : left;
    const auto& farSide = fromRight ? left : right;
    if (!fromRight) surface = prepareRaySurface(b,a,origin,0,1);
    const auto& space = nearSide.space;
    if (space.solid) return;
    const auto append = [&](double low, double high, std::uint16_t material) {
        if (high <= low) return;
        surface.material = material;
        out.push_back({surface,low,high});
    };
    if (nearSide.physical || farSide.space.solid) {
        append(space.floor,space.ceiling,nearSide.physical.value_or(farSide.solid));
        return;
    }
    const auto opening = verticalOpening(space,farSide.space);
    append(space.floor,std::min(space.ceiling,opening.floor),farSide.lower);
    append(std::max(space.floor,opening.ceiling),space.ceiling,farSide.upper);
}
}
