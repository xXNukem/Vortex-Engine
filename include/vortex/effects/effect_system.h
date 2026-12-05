#pragma once

#include <cstddef>
#include <cstdint>
#include <array>
#include <memory>
#include <unordered_map>
#include <optional>
#include <vector>

namespace vortex::effects {

struct Vec3 { double x = 0, y = 0, z = 0; };
enum class Surface : std::uint8_t { Wall, Floor, Ceiling, Other };
enum class MarkShape : std::uint8_t { Drop, Splash, Streak };

// The host supplies collision queries. Vortex does not interpret sector, wall or enemy data.
struct Impact {
    Vec3 point{}, normal{};
    std::uint32_t surfaceId = 0;
    Surface surface = Surface::Other;
    // Optional attachment to a moving surface, with a rest-frame position.
    bool attached = false;
    Vec3 restPoint{};
};
using Trace = std::optional<Impact> (*)(void* context, Vec3 from, Vec3 to);
struct CollisionQuery { Trace trace = nullptr; void* context = nullptr; };

struct Burst {
    Vec3 origin{};
    Vec3 direction{1, 0, 0}; // Unit axis is computed internally.
    unsigned count = 12;
    double coneRadians = 0.6; // Full sphere is explicit (pi), never the implicit default.
    double speedMin = 60, speedMax = 180;
    double lifetime = 2.0, gravity = 100.0;
    double markSizeMin = 12, markSizeMax = 38;
    double decalChance = 0.8; // Zero means no permanent mark (e.g. transient sparks).
    std::uint32_t material = 0; // Resolved to a game-specific visual material by the host.
    std::uint32_t seed = 0; // Explicit nonzero seed enables deterministic replay.
    unsigned materialVariants = 1; // Per-particle material variation, starting at material.
    double horizontalDamping = 0; // Optional air resistance, inverse seconds.
    double visualScale = 1; // Independent of the surface-mark size.
    double originJitter = 0; // World-space emission radius. Zero preserves legacy behavior.
    std::uint8_t maxProjectedPixels = 3; // Size cap for this burst, 320x150 logical pixels.
};

struct Particle {
    Vec3 point{}, velocity{};
    double lifetime = 0, gravity = 0;
    double markSizeMin = 0, markSizeMax = 0, decalChance = 0;
    std::uint32_t material = 0, randomState = 1;
    double age = 0; // For short particle trails, without inventing motion at emission.
    double horizontalDamping = 0, visualScale = 1;
    std::uint8_t maxProjectedPixels = 3;
};

// Mutable only during the host's simulation phase, before the renderer starts.
// A surface tile stores combined marks in material-indexed alpha texels.
// Several impacts on the same tile increase coverage without adding draw calls.
struct StainTexel { std::uint32_t material = 0; std::uint8_t coverage = 0, shade = 3; };
struct StainLayer {
    static constexpr int resolution = 32; // Source-like world paint cell, independent of framebuffer resolution.
    std::array<StainTexel, resolution * resolution> texels{};
    // Premultiplied RGB + alpha in 0xRRGGBBAA. Rebuilt only after a stamp
    // or when the host changes the material palette; never inside workers.
    std::array<std::uint32_t, resolution * resolution> packed{};
    // Row-wise nonzero baked alpha bounds; rebuilt on revision/palette changes.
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

// A game resolves its own moving surface IDs into world-space poses.
// The core knows nothing of doors, lifts, destructible geometry or SDL.
struct SurfacePose { Vec3 point{}, normal{}; bool visible = true; };
using SurfaceResolver = std::optional<SurfacePose> (*)(const void*, std::uint32_t, Vec3);
struct SurfaceQuery { SurfaceResolver resolve = nullptr; const void* context = nullptr; };

// Default keeps legacy individual decals for existing games and tests.
// opt-in accumulation stores a tile per affected region rather than a decal per droplet.
// All measurements are dimensionless fractions of the impact's world radius.
// This profile configures the same paint system for blood, slime, soot or mud.
struct PaintProfile {
    unsigned lobeCount = 8, satelliteCount = 12;
    double centerRadius = .37;
    double lobeDistanceMin = .38, lobeDistanceMax = 1.18;
    double lobeRadiusMin = .22, lobeRadiusMax = .70;
    double dropletDistanceMin = 1.15, dropletDistanceMax = 2.15;
    double dropletRadiusMin = .045, dropletRadiusMax = .17;
    double edgeRoughness = .47;
};

// Separate budgets, backward compatible with existing clients. maxPaintTiles=0
// keeps the legacy maxDecals cap. maxPaintTiles=SIZE_MAX explicitly allows
// persistent world paint to grow until the game clears the level. Other values
// set an independent finite tile budget for constrained platforms.
struct Limits { std::size_t maxParticles = 256, maxDecals = 512; bool accumulateStains = false;
                std::size_t maxPaintTiles = 0; PaintProfile paint{}; };

class System {
public:
    explicit System(Limits limits = {});
    // Emission is independent of render FPS; returns the number actually admitted.
    unsigned emit(const Burst& burst);
    // Particle stepping and impact creation. The caller chooses the fixed gameplay timestep.
    void update(double seconds, CollisionQuery collision = {});
    // Called after host moving surfaces update, once per frame. Cost is O(attached decals).
    void updateSurfaces(SurfaceQuery surfaces);
    void clear();
    const std::vector<Particle>& particles() const { return particles_; }
    const std::vector<Decal>& decals() const { return decals_; }
    const Limits& limits() const { return limits_; }

private:
    Limits limits_;
    std::vector<Particle> particles_;
    std::vector<Decal> decals_;
    struct TileKey {
        std::uint32_t id; std::int64_t u, v;
        std::uint8_t surface; bool attached;
        std::int16_t nx, ny;
        bool operator==(const TileKey& other) const {
            return id==other.id && u==other.u && v==other.v &&
                surface==other.surface && attached==other.attached &&
                nx==other.nx && ny==other.ny;
        }
    };
    struct TileHash {
        std::size_t operator()(const TileKey& key) const noexcept;
    };
    std::unordered_map<TileKey,std::size_t,TileHash> stainIndex_;
    std::uint32_t sequence_ = 1;
    void deposit(const Particle& particle, const Impact& impact);
    void stamp(const Decal& mark);
};

} // namespace vortex::effects
