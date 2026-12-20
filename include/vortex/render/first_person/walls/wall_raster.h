#pragma once

#include "vortex/core/graphics/texture.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

namespace vortex {
namespace first_person { struct WallRows; }

struct ProjectedColumn {
    float top, bottom;
    double depth;
    double unclippedTop, unclippedBottom;
    bool centerOut = false; // Full-height coverage with two symmetric row runs.
};

ProjectedColumn projectWall(int height, double focal, double eyeHeight,
                            double wallHeight, double distance);

// Same units, clipping and depth as projectWall, with symmetric integer
// half-heights around a floored centre. Clipped strips shift sampling half
// a pixel to the leading edge. Positive wall height, no retained state.
// For a 90 degree view the optional fixed segment shares the U span.
// Fraction is the left-to-right position on the segment in [0,1]. Other
// fractions use continuous projection. Synchronous, thread-safe, no retained
// references. See tests/vortex/masked_walls.cpp for fallback and clipping.
ProjectedColumn projectPairedWall(int width, int height, double focal, double eyeHeight,
                                 double wallHeight, double distance, double fraction,
                                 const first_person::WallRows& profile);

namespace wall_detail {
// Clip before shifting to pixel centres. Preserve the rounded double for
// both GPU passes and narrow only when the caller selects its storage.
inline double coverageEdge(double y, int height) {
    return std::ceil(std::clamp(y, 0.0, double(height)) - 0.5);
}
}

// Ambient fraction [0,1] and positive distance at half nonambient intensity.
struct WallAttenuation {
    double ambient = 0.2;
    double halfDistance = 700.0;
};
double distanceShade(double depth);
double distanceShade(double depth, WallAttenuation attenuation);

// Reference row at a pixel centre. Division precedes multiplication so a
// rounded coordinate immediately below a texel boundary retains the lower row.
inline int wallTextureRow(int y,double top,double height,int rows) {
    const double position=((y+.5-top)/height)*rows;
    return std::clamp(int(position),0,rows-1);
}

// Source row for a covered output pixel y, positive source row count and
// nonempty projection. Centered even textures start at the two middle rows.
// Advance outwards only after crossing a texel boundary, keeping ties on
// the inner row. Other projections and odd textures use pixel centres.
// Value only, safe for concurrent calls. See tests/vortex/masked_walls.cpp.
inline int projectedTextureRow(int y, const ProjectedColumn& column, int rows) {
    const double height = column.unclippedBottom - column.unclippedTop;
    if (!column.centerOut || rows % 2)
        return wallTextureRow(y, column.unclippedTop, height, rows);
    const double center = column.bottom * 0.5;
    const double distance = y < center ? center - 1 - y : y - center;
    const int half = rows / 2;
    const int step = int(std::clamp((distance * rows - 1) / height, 0., double(half - 1)));
    return y < center ? half - 1 - step : half + step;
}

// Binary32 multiplication followed by truncation, matching the GPU wall pass.
std::uint32_t rgbaPixel(Rgb color, double shade = 1.0);

// Fractional lighting combines attenuation with the byte gain in Q16.
// A neutral attenuation therefore gives exactly channel * gain / 255.
// The product fits a shader uint and the factor fits binary32 exactly.
// Unit gain (and legacy gains outside [0,1]) retain the original shading.
constexpr unsigned wallLightUnit=255u*65536u;
inline int wallLightScale(double attenuation,double gain) {
    return gain>=0 && gain<1 ? int(std::lround(attenuation*gain*wallLightUnit)) : -1;
}

// The caller resolves a valid texture column or supplies a flat base color.
// A depth buffer, when present, receives the unclamped hit distance.
// Returns the half-open range of rows covered by the wall.
std::pair<int, int> rasterizeWallColumn(
    std::vector<std::uint32_t>& pixels, int width, int height, int column,
    double wallDistance, const ProjectedColumn& projected, const Texture* texture,
    int textureX, Rgb baseColor, std::vector<double>* depth = nullptr);
std::pair<int, int> rasterizeWallColumn(
    std::vector<std::uint32_t>& pixels, int width, int height, int column,
    double wallDistance, const ProjectedColumn& projected, const Texture* texture,
    int textureX, Rgb baseColor, std::vector<double>* depth, WallAttenuation attenuation);
std::pair<int, int> rasterizeWallColumn(
    std::vector<std::uint32_t>& pixels, int width, int height, int column,
    double wallDistance, const ProjectedColumn& projected, const Texture* texture,
    int textureX, Rgb baseColor, std::vector<double>* depth, WallAttenuation attenuation,double lightGain);

} // namespace vortex
