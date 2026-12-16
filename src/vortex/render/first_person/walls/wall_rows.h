#pragma once

#include "vortex/render/first_person/walls/wall_raster.h"

#include <cstdint>
#include <vector>

namespace vortex::wall_detail {
// Raw integer height before parity rounding. Zero outside a supported
// interval and negative for a projection without a valid paired span.
double edgeHeight(first_person::WallRows profile, int width, double fraction, double numerator, int column);

// Shade a clipped interval using the full projected column for texture phase.
void rasterizeRows(std::vector<std::uint32_t>& pixels, int width, int column, int begin, int end,
                   const ProjectedColumn&, const Texture*, int textureX, Rgb, WallAttenuation, double gain);
} // namespace vortex::wall_detail
