#pragma once

#include <vortex/render/first_person/sprites/sprite_renderer.h>
#include <vortex/render/first_person/sprites/sprite_sampling.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <cstddef>
#include <vector>

namespace vortex::sprites::projection_detail {

// The hit point and its target plane can differ by roundoff along the ray.
inline constexpr double coincidentDepthTolerance = 1e-8;

// Reflect the selected texel, not the continuous coordinate at the pixel centre.
inline int sampleAxis(int pixel, double origin, double extent, int size, bool flip,
                      const std::vector<int>* axis = nullptr) {
    const int texel = axis ? (*axis)[static_cast<std::size_t>(pixel - origin)]
                           : sourceTexel(pixel, origin, extent, size);
    return flip ? size - 1 - texel : texel;
}

struct Bounds {
    int x0, x1, y0, y1;

    bool empty() const { return x0 >= x1 || y0 >= y1; }
};

inline Bounds clip(const Rectangle& rect, const Projection& view) {
    return {coverageEdge(rect.left, view.width), coverageEdge(rect.left + rect.width, view.width),
            coverageEdge(rect.top, view.height), coverageEdge(rect.top + rect.height, view.height)};
}

// Inverse wall depth varies linearly across screen columns.
struct ImpactPlane {
    int centerX;
    double inverseCenter, inverseSlope;

    double inverseAt(int x) const { return inverseCenter + (x - centerX) * inverseSlope; }
    static double tolerance(double depth) { return std::max(0.5, depth * 0.015); }
};

// Read live depth in sprite order. An off-screen anchor or a discontinuity
// requires ordinary sprite depth testing, even if part of the quad is visible.
template<class DepthAt>
std::optional<ImpactPlane> impactPlane(const Image& image, const Rectangle& rect,
                                       const Projection& view, DepthAt depthAt) {
    const double scale = rect.width / image.texture.width;
    const double x = std::floor(rect.left + image.anchorX * scale);
    const double y = std::floor(rect.top + image.anchorY * scale);
    if (!(x >= 1 && x < view.width - 1 && y >= 0 && y < view.height)) return std::nullopt;

    const int cx = int(x), cy = int(y);
    const double middle = depthAt(cx, cy);
    const double left = depthAt(cx - 1, cy);
    const double right = depthAt(cx + 1, cy);
    if (!std::isfinite(middle) || !std::isfinite(left) || !std::isfinite(right) ||
        middle <= 0 || left <= 0 || right <= 0 ||
        std::abs(middle - rect.depth) > std::max(1.0, rect.depth * 0.02) ||
        std::abs(left - middle) > middle * 0.4 || std::abs(right - middle) > middle * 0.4)
        return std::nullopt;

    return ImpactPlane{cx, 1.0 / middle, (1.0 / right - 1.0 / left) * 0.5};
}

} // namespace vortex::sprites::projection_detail
