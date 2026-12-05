#pragma once

#include "vortex/core/graphics/texture.h"

#include <cstdint>

namespace vortex::decals {

// The engine owns neither the game palette nor the meaning of a material ID.
// A host can supply slime, blood, soot, dust or any other surface effect.
struct Material {
    Rgb primary{100, 160, 70};
    Rgb secondary{15, 25, 16};
    std::uint8_t opacity = 220;
};

// Optional one-time preparation before gameplay starts; avoids a first-impact
// frame hitch. Safe to call repeatedly. No work occurs per pixel/frame.
void warmupMasks();

} // namespace vortex::decals
