#pragma once
#include <cstdint>
#include <optional>

namespace vortex::effects {
struct Vec3 { double x = 0, y = 0, z = 0; };
enum class Surface : std::uint8_t { Wall, Floor, Ceiling, Other };
// The host supplies collision queries. Vortex does not interpret sector, wall or enemy data.
struct Impact {
    Vec3 point{}, normal{};
    std::uint32_t surfaceId = 0;
    Surface surface = Surface::Other;
    // Optional attachment to a moving surface, with a rest-frame position.
    bool attached = false;
    Vec3 restPoint{};
    // Optional unit normal in the same frame as restPoint for accumulated
    // paint on rotating faces. Incidence still uses the world normal.
    Vec3 restNormal{};
};
using Trace = std::optional<Impact> (*)(void* context, Vec3 from, Vec3 to);
struct CollisionQuery { Trace trace = nullptr; void* context = nullptr; };

// A game resolves its own moving surface IDs into world-space poses.
// The core knows nothing of doors, lifts, destructible geometry or SDL.
struct SurfacePose { Vec3 point{}, normal{}; bool visible = true; };
using SurfaceResolver = std::optional<SurfacePose> (*)(const void*, std::uint32_t, Vec3);
struct SurfaceQuery { SurfaceResolver resolve = nullptr; const void* context = nullptr; };

}
