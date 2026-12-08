#pragma once

#include <algorithm>
#include <cmath>

namespace vortex::sprites {
// Apply to both finite projected edges to obtain a half-open range of covered
// pixel centers clipped to [0, limit). limit is the nonnegative viewport size.
// Both helpers are pure, thread-safe value operations. See vortex_sprite_sampling.
inline int coverageEdge(double edge, int limit) noexcept
{
    return int(std::ceil(std::clamp(edge - 0.5, 0.0, double(limit))));
}

// Select the source texel at the center of a covered destination pixel.
// origin and extent describe the original, unclipped axis in destination pixels.
// extent must be finite and positive, and size is the positive source texel count.
inline int sourceTexel(int pixel, double origin, double extent, int size) noexcept
{
    return std::clamp(int((pixel + 0.5 - origin) * size / extent), 0, size - 1);
}
} // namespace vortex::sprites
