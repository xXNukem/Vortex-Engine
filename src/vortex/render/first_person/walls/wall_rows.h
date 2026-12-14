#pragma once

#include "vortex/render/first_person/walls/wall_raster.h"

#include <cstdint>
#include <vector>

namespace vortex::wall_detail {
// Shade a clipped interval using the full projected column for texture phase.
void rasterizeRows(std::vector<std::uint32_t>& pixels, int width, int column, int begin, int end,
                   const ProjectedColumn&, const Texture*, int textureX, Rgb, WallAttenuation, double gain);
} // namespace vortex::wall_detail
