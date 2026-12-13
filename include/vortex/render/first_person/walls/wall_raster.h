#pragma once

#include "vortex/core/graphics/texture.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

namespace vortex {
struct ProjectedColumn {
    float top, bottom;
    double depth;
    double unclippedTop, unclippedBottom;
};

ProjectedColumn projectWall(int height, double focal, double eyeHeight,
                            double wallHeight, double distance);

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
