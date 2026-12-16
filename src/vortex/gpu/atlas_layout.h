#pragma once

#include <vortex/gpu/planes.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_stdinc.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace vortex::gpu::detail {
// Keep short strips intact. For long lists, choose a column height from
// the previous strip's area. Empty slots occupy no space. All rectangles
// keep their source order. The caller publishes only a successful layout.
inline bool layoutAtlas(std::vector<PlaneTile>& tiles, Uint32& width, Uint32& height) {
    constexpr Uint64 maxPixels = UINT32_MAX / 4;
    Uint64 rows = 0;
    Uint32 widest = 1, tallest = 1;
    for (const auto& tile : tiles) {
        rows += tile.height;
        widest = std::max(widest, tile.width);
        tallest = std::max(tallest, tile.height);
        if (rows > maxPixels / widest) return SDL_SetError("Atlas exceeds the upload buffer limit");
    }
    const auto side = static_cast<Uint32>(std::ceil(std::sqrt(static_cast<double>(rows * widest))));
    // 4096 is a packing target, not a limit on individual images.
    const auto limit = std::max({Uint32{4096}, side, tallest, widest});
    Uint64 left = 0;
    Uint32 column = 0, top = 0;
    height = 1;
    for (auto& tile : tiles) {
        if (top + tile.height > limit) {
            left += column;
            column = top = 0;
        }
        column = std::max(column, tile.width);
        height = std::max(height, top + tile.height);
        // Preserve the original strip if wrapping would require a larger
        // texture dimension or push an otherwise valid upload past 4 GiB.
        if (left + column > std::max(rows, Uint64(widest)) || left + column > maxPixels / height) {
            height = 0;
            width = widest;
            for (auto& entry : tiles) {
                entry.x = 0;
                entry.y = height;
                height += entry.height;
            }
            return true;
        }
        tile.x = static_cast<Uint32>(left);
        tile.y = top;
        top += tile.height;
    }
    width = std::max(Uint32{1}, static_cast<Uint32>(left + column));
    return true;
}
}
