#pragma once

#include "vortex/core/graphics/color.h"

#include <cstdint>

namespace vortex::decals {

// The engine owns neither the game palette nor the meaning of a material ID.
// A host can supply slime, blood, soot, dust or any other surface effect.
struct Material {
    Rgb primary{100, 160, 70};
    Rgb secondary{15, 25, 16};
    std::uint8_t opacity = 220;
    // Stable eight-step ramp shared by raycast paint and Perspective.
    constexpr Rgb shade(unsigned index) const {
        const unsigned mix = 48 + (index < 8 ? index : 7) * 23;
        const auto channel = [mix](unsigned a, unsigned b) {
            return std::uint8_t((a * mix + b * (255 - mix) + 127) / 255);
        };
        return {channel(primary.r, secondary.r), channel(primary.g, secondary.g),
                channel(primary.b, secondary.b)};
    }
};

// Optional one-time preparation before gameplay starts; avoids a first-impact
// frame hitch. Safe to call repeatedly. No work occurs per pixel/frame.
void warmupMasks();

} // namespace vortex::decals
