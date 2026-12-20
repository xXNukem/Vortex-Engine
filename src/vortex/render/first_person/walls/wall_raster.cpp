#include "vortex/render/first_person/walls/wall_raster.h"

#include "wall_rows.h"
#include "vortex/core/math/fixed_point.h"
#include "vortex/render/first_person/walls/paired_strip.h"
#include "vortex/core/graphics/color.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace vortex {
namespace {
ProjectedColumn clippedColumn(int height, double depth, double unclippedTop, double unclippedBottom)
{
    const float top = float(std::clamp(unclippedTop, 0.0, double(height)));
    const float bottom = float(std::clamp(unclippedBottom, 0.0, double(height)));
    return {top, bottom, depth, unclippedTop, unclippedBottom};
}
}

ProjectedColumn projectWall(int height, double focal, double eyeHeight,
                            double wallHeight, double distance)
{
    const double depth = std::max(0.01, distance);
    const double unclippedTop = height * 0.5 -
        (wallHeight - eyeHeight) * focal / depth;
    const double unclippedBottom = height * 0.5 +
        eyeHeight * focal / depth;
    return clippedColumn(height, depth, unclippedTop, unclippedBottom);
}

namespace {
// Height advances after each pair. The signed vertical displacement
// advances before it. Keep the two divisions and their rounding distinct.
void sampleProfile(const first_person::WallRows& profile, int width, double fraction,
                   double numerator, double& rows, double& shift)
{
    if ((!profile.dx && !profile.dy) || std::abs(std::int64_t(profile.dx)) > 65536 ||
        std::abs(std::int64_t(profile.dy)) > 65536 || width < 4 || width > 32768 || width % 4)
        return;
    const auto span = first_person::strip_detail::locate(profile.face, profile.dx, profile.dy,
                                                         fraction, width, profile.sampleColumn);
    if (!span.count) return;
    const auto heightAt = [&](int u, std::int64_t depth, bool clipped) {
        if (clipped) {
            const auto delta = math::fixedFloor<8>(span.rightDepth - span.leftDepth);
            depth = span.leftDepth + math::fixedFloor<32>(delta * u);
        }
        const auto divisor = math::fixedFloor<64>(depth);
        return divisor > 0 ? std::floor(numerator * 4 / double(divisor)) : 0.;
    };
    const double left = heightAt(span.low, span.leftDepth, span.clipLeft);
    const double right = heightAt(span.high, span.rightDepth, span.clipRight);
    if (!(left > 0 && right > 0 && std::isfinite(left) && std::isfinite(right))) return;
    const double delta = double(profile.finish) - profile.start;
    const double a = std::floor((profile.start + delta * span.low / 256) * left);
    const double b = std::floor((profile.finish - delta * (255 - span.high) / 256) * right);
    shift = (a + (span.index + 1) * std::trunc((b - a) / span.count)) / 64;
    rows = left + std::floor(span.index * std::trunc((right - left) * 256 / span.count) / 256);
}
}

double wall_detail::edgeHeight(first_person::WallRows profile, int width, double fraction, double numerator,
                               int column) {
    fraction = profile.position(fraction);
    if ((profile.mode != first_person::WallRows::Paired && profile.mode != first_person::WallRows::Centered) ||
        !(fraction >= 0 && fraction <= 1))
        return -1;
    double height = 0, shift = 0;
    profile.sampleColumn = column;
    sampleProfile(profile, width, fraction, numerator, height, shift);
    if (height > 0) return height;
    // Distinguish an unsupported projection from a finite physical
    // intersection just outside the quantized inclusive interval.
    profile.sampleColumn = -1;
    sampleProfile(profile, width, fraction, numerator, height, shift);
    return height > 0 ? 0 : -1;
}

ProjectedColumn projectPairedWall(int width, int height, double focal, double eyeHeight,
                                 double wallHeight, double distance, double fraction,
                                 const first_person::WallRows& profile)
{
    const double depth = std::max(0.01, distance);
    double rows = std::floor(wallHeight * focal / depth);
    if (profile.mode == first_person::WallRows::Opening && wallHeight > 0 && std::isfinite(rows)) {
        const double middle = std::floor(height * 0.5);
        if (rows <= 0) return clippedColumn(height, depth, middle, middle);
        const double margin = std::floor((height - rows) * 0.5);
        const double shift = std::floor((eyeHeight - wallHeight * 0.5) * rows / wallHeight);
        return clippedColumn(height, depth, margin + shift, height - margin + shift);
    }
    fraction = profile.position(fraction);
    if (wallHeight <= 0 || !std::isfinite(rows) || !(fraction >= 0 && fraction <= 1))
        return projectWall(height, focal, eyeHeight, wallHeight, distance);
    double shift = rows * (profile.start + (double(profile.finish) - profile.start) * fraction) / 64;
    if (std::abs(2 * focal - width) < 1e-8)
        sampleProfile(profile, width, fraction, wallHeight * focal, rows, shift);
    if (profile.mode == first_person::WallRows::Centered && rows > height && height % 2 == 0 &&
        eyeHeight == wallHeight * 0.5 && profile.start == 0 && profile.finish == 0)
        return {0.f, float(height), depth, (height - rows) * 0.5, (height + rows) * 0.5, true};
    const double half = std::floor(rows * 0.5);
    const double offset = (eyeHeight - wallHeight * 0.5) * rows / wallHeight;
    const double shifted = std::floor(height * 0.5 + offset + shift);
    const bool clipped = rows > height || shifted - half < 0 || shifted + half > height;
    const bool centerStrip = !clipped && profile.centerUnclippedFrom > 0 &&
                             2 * half >= profile.centerUnclippedFrom;
    const double center = centerStrip ? std::floor(height * 0.5) : shifted;
    const double phase = clipped ? 0.5 : 0.;
    return clippedColumn(height, depth, center - half + phase, center + half + phase);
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
    // Wall columns publish binary32 attenuation to the scene shader.
    // Quantize the product in that same domain before dropping fractions.
    const auto factor=static_cast<float>(shade);
    return packOpaqueRgb(std::uint32_t(color.r * factor), std::uint32_t(color.g * factor),
                         std::uint32_t(color.b * factor));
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
            const int row=projectedTextureRow(y, projected, cachedRows);
            return shadedTexels[row];
        });
    } else if (texture) {
        drawRows([&](int y) {
            const int textureY=projectedTextureRow(y, projected, texture->height);
            const auto color = texture->pixels[std::size_t(textureY) * texture->width + textureX];
            return pixel(color);
        });
    } else {
        drawRows([&](int) { return flatPixel; });
    }
}
} // namespace vortex
