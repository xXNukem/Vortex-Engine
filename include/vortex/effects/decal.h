#pragma once
#include "vortex/effects/contact.h"
#include <array>
#include <cstdint>
#include <memory>

namespace vortex::effects {
enum class MarkShape : std::uint8_t { Drop, Splash, Streak };

// Mutable only during the host's simulation phase, before the renderer starts.
// A surface tile stores combined marks in material-indexed alpha texels.
// Several impacts on the same tile increase coverage without adding draw calls.
struct StainTexel { std::uint32_t material = 0; std::uint8_t coverage = 0, shade = 3; };
struct StainLayer {
    static constexpr int resolution = 32; // Source-like world paint cell, independent of framebuffer resolution.
    std::array<StainTexel, resolution * resolution> texels{};
    // Legacy public storage retained for source compatibility. Rendering now
    // keeps all derived colors and row extents in its own RenderBuffers.
    std::array<std::uint32_t, resolution * resolution> packed{};
    // The renderer updates the bounds in PreparedStain. These fields are retained for existing clients.
    std::array<std::uint8_t, resolution> inkFirst{}, inkLast{};
    bool inkBoundsReady = false;
    std::uint64_t revision = 0, preparedRevision = ~std::uint64_t(0), paletteSignature = 0;
    int left=resolution, top=resolution, right=0, bottom=0; // Painted texel bounds.
};

// Render data: stays in world coordinates, with no SDL, game-bank or texture ownership.
struct Decal {
    Vec3 point{}, normal{};
    std::uint32_t surfaceId = 0, material = 0, variation = 0;
    Surface surface = Surface::Other;
    MarkShape shape = MarkShape::Drop;
    double width = 0, height = 0, rotation = 0;
    bool attached = false, visible = true;
    Vec3 restPoint{};
    // Optional accumulated stain layer; null retains the existing individual decal path.
    std::shared_ptr<StainLayer> stain;
    std::int64_t tileU = 0, tileV = 0;
};

} // namespace vortex::effects
