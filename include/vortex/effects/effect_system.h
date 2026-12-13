#pragma once

#include <cstddef>
#include <cstdint>
#include "vortex/core/geometry/point.h"
#include "vortex/effects/contact.h"
#include "vortex/effects/decal.h"
#include <memory>
#include <unordered_map>
#include <optional>
#include <vector>

namespace vortex::effects {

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
    std::uint8_t maxProjectedPixels = 3; // Size cap for this burst, logical pixels at the sprite projection reference height.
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
    // Emit ordered bursts from one world point. The borrowed templates supply
    // local (forward, left, up) directions and individual seeds. A horizontal
    // axis no longer than tolerance uses fallbackAngle in radians. A null
    // template pointer admits none. See tests/vortex/flight_system.cpp.
    std::size_t emitJets(Vec3 origin,Point axis,double fallbackAngle,double tolerance,
                         const Burst* jets,std::size_t count);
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
