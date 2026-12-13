#pragma once

#include <vortex/effects/contact.h>

#include <cstdint>
#include <optional>

namespace effect_test {

// A finite segment crosses the stationary wall from its negative X side.
// Neither the starting endpoint nor a hit from behind counts.
template <int X, std::uint32_t SurfaceId>
std::optional<vortex::effects::Impact> staticWall(void*, vortex::effects::Vec3 from,
                                                 vortex::effects::Vec3 to) {
    if (!(from.x < X && to.x >= X)) return {};
    const double t = (X - from.x) / (to.x - from.x);
    const double y = from.y + (to.y - from.y) * t;
    const double z = from.z + (to.z - from.z) * t;
    return vortex::effects::Impact{{X, y, z}, {-1, 0, 0}, SurfaceId, vortex::effects::Surface::Wall};
}
}
