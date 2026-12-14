#include "vortex/render/first_person/walls/wall_raster.h"

#include "wall_rows.h"
#include "vortex/core/graphics/color.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace vortex {
ProjectedColumn projectWall(int height, double focal, double eyeHeight,
                            double wallHeight, double distance)
{
    const double depth = std::max(0.01, distance);
    const double unclippedTop = height * 0.5 -
        (wallHeight - eyeHeight) * focal / depth;
    const double unclippedBottom = height * 0.5 +
        eyeHeight * focal / depth;
    const float top = float(std::clamp(unclippedTop, 0.0, double(height)));
    const float bottom = float(std::clamp(unclippedBottom, 0.0, double(height)));
    return {top, bottom, depth, unclippedTop, unclippedBottom};
}

double distanceShade(double depth)
{
    return distanceShade(depth, {});
}

double distanceShade(double depth, WallAttenuation attenuation)
{
    return attenuation.ambient + (1.0 - attenuation.ambient) / (1.0 + depth / attenuation.halfDistance);
}

std::uint32_t rgbaPixel(Rgb color, double shade)
{
    return packOpaqueRgb(std::uint32_t(color.r * shade), std::uint32_t(color.g * shade),
                         std::uint32_t(color.b * shade));
}

std::pair<int, int> rasterizeWallColumn(
    std::vector<std::uint32_t>& pixels, int width, int height, int column,
    double wallDistance, const ProjectedColumn& projected, const Texture* texture,
    int textureX, Rgb baseColor, std::vector<double>* depth)
{
    return rasterizeWallColumn(pixels, width, height, column, wallDistance, projected,
                               texture, textureX, baseColor, depth, {});
}

std::pair<int, int> rasterizeWallColumn(
    std::vector<std::uint32_t>& pixels, int width, int height, int column,
    double wallDistance, const ProjectedColumn& projected, const Texture* texture,
    int textureX, Rgb baseColor, std::vector<double>* depth, WallAttenuation attenuation)
{
    return rasterizeWallColumn(pixels,width,height,column,wallDistance,projected,texture,textureX,
                               baseColor,depth,attenuation,1.);
}

std::pair<int, int> rasterizeWallColumn(
    std::vector<std::uint32_t>& pixels, int width, int height, int column,
    double wallDistance, const ProjectedColumn& projected, const Texture* texture,
    int textureX, Rgb baseColor, std::vector<double>* depth, WallAttenuation attenuation,double lightGain)
{
    const int begin = int(wall_detail::coverageEdge(projected.unclippedTop, height));
    const int end = int(wall_detail::coverageEdge(projected.unclippedBottom, height));
    // Full-height walls hide billboard overhang above or below the raster bounds.
    if (depth) {
        for (int y = 0; y < height; ++y)
            (*depth)[std::size_t(y) * width + column] = wallDistance;
    }
    wall_detail::rasterizeRows(pixels, width, column, begin, end, projected, texture, textureX,
                               baseColor, attenuation, lightGain);
    return {begin, end};
}

void wall_detail::rasterizeRows(std::vector<std::uint32_t>& pixels, int width, int column, int begin, int end,
                                const ProjectedColumn& projected, const Texture* texture, int textureX,
                                Rgb baseColor, WallAttenuation attenuation, double lightGain) {
    const double projectedHeight = projected.unclippedBottom - projected.unclippedTop;
    const double shade=distanceShade(projected.depth,attenuation);
    const int scale=wallLightScale(shade,lightGain);
    const auto pixel = [&](Rgb color) -> std::uint32_t {
        if (scale<0) return rgbaPixel(color,shade*lightGain);
        const auto channel=[&](unsigned c){ return c*unsigned(scale)/wallLightUnit; };
        return packOpaqueRgb(channel(color.r), channel(color.g), channel(color.b));
    };
    const auto flatPixel = pixel(baseColor);
    // VORTEX_WALL_RASTER_FASTPATH_V1: a column reuses the same 74 source texels
    // many times at high resolution. Shade each texel once, not each output pixel.
    // The original path remains for short projected walls or other texture sizes.
    constexpr int cachedRows = 74;
    std::array<std::uint32_t, cachedRows> shadedTexels;
    const bool cachedShade = texture && texture->height == cachedRows && end - begin > cachedRows;
    if (cachedShade) {
        for (int texelY = 0; texelY < cachedRows; ++texelY) {
            const auto color = texture->pixels[std::size_t(texelY) * texture->width + textureX];
            shadedTexels[texelY] = pixel(color);
        }
    }
    // For tall adjacent columns, start the next column at the end just written
    // so it can reuse framebuffer cache lines before they are evicted.
    constexpr int reverseMinRows = 512;
    const bool reverse = (column % 2 != 0) && end - begin >= reverseMinRows;
    const auto drawRows = [&](auto sample) {
        auto* output = pixels.data();
        const auto stride = std::size_t(width);
        if (!reverse) {
            auto offset = std::size_t(begin) * width + column;
            for (int y = begin; y < end; ++y, offset += stride)
                output[offset] = sample(y);
        } else {
            auto offset = std::size_t(end) * width + column;
            for (int y = end; y > begin;) {
                --y;
                offset -= stride;
                output[offset] = sample(y);
            }
        }
    };
    // Sample the unclipped projection in both directions so clipping only crops.
    if (cachedShade) {
        drawRows([&](int y) {
            const int row=wallTextureRow(y,projected.unclippedTop,projectedHeight,cachedRows);
            return shadedTexels[row];
        });
    } else if (texture) {
        drawRows([&](int y) {
            const int textureY=wallTextureRow(y,projected.unclippedTop,projectedHeight,texture->height);
            const auto color = texture->pixels[std::size_t(textureY) * texture->width + textureX];
            return pixel(color);
        });
    } else {
        drawRows([&](int) { return flatPixel; });
    }
}
} // namespace vortex
