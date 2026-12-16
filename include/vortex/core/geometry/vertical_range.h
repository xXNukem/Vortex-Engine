#pragma once

#include <algorithm>
#include <cmath>

namespace vortex {
// Absolute world Z, independent of a camera. Empty intervals have no clearance.
// Values and results are self-contained. See vortex_vertical_regions.
struct VerticalRange {
    double floor = 0, ceiling = 0;
    bool solid = false;

    bool valid() const {
        constexpr double limit = 1048576;
        return std::isfinite(floor) && std::isfinite(ceiling) &&
               floor >= -limit && ceiling <= limit && ceiling > floor;
    }
    double clearance() const { return solid ? 0 : std::max(0.,ceiling-floor); }
    bool operator==(VerticalRange other) const {
        return floor == other.floor && ceiling == other.ceiling && solid == other.solid;
    }
};

// Supply two valid spaces. Even at disjoint elevations the resulting
// clearance is zero. A physical obstruction can close a shared opening.
inline VerticalRange verticalOpening(VerticalRange a, VerticalRange b, bool obstructed = false) {
    return {std::max(a.floor,b.floor), std::min(a.ceiling,b.ceiling), a.solid || b.solid || obstructed};
}
}
