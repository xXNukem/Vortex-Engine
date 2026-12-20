#pragma once

#include "vortex/core/geometry/point.h"
#include "vortex/effects/contact.h"
#include "vortex/effects/decal.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_map>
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
    double tileWorld = 96.; // Length of one 32-texel side in the host's world units.
};

enum class DecalOverflow { retireOldest, reject };

// Accumulation stores one mark per tile instead of individual decals.
// Zero maxPaintTiles inherits maxDecals. Set atlasTiles to the renderer
// capacity (zero disables paint). Full tiles still accept new strokes.
struct Limits {
    std::size_t maxParticles = 256, maxDecals = 512;
    bool accumulateStains = false;
    std::size_t maxPaintTiles = 0;
    PaintProfile paint{};
    // Payload excludes container overhead, indices and renderer allocations.
    // Particle capacity is charged first, then marks and their owned layers.
    std::size_t maxPayloadBytes = SIZE_MAX, atlasTiles = SIZE_MAX;
    DecalOverflow overflow = DecalOverflow::retireOldest;
};

struct Usage {
    std::size_t particles{}, marks{}, tiles{}, bytes{};
};
struct Statistics {
    Usage current{}, peak{};
    std::uint64_t rejectedParticles{}, rejectedMarks{}, retiredMarks{}, repaints{};
    std::uint64_t secondaryEmitted{}, secondaryRejected{};
};

class System;

// Options for one homogeneous pool per simulation tick. Contact mode
// 'stop' matches update(). 'rest' keeps the particle until expiry and
// 'bounce' consumes the remaining tick after each hit. Rest is in world
// coordinates. Moving-surface attachment is a property of decals.
enum class ContactMode { stop, rest, bounce };
struct ContactProfile {
    ContactMode mode=ContactMode::stop;
    bool paint=true;
    std::optional<MarkShape> markShape{}; // unset selects the incidence-based mix
    double restitution=.5, tangentRetention=.8; // [0,1] normal and tangential speed retained
    double restSpeed=0; // world units/second
    double separation=1e-6; // world units along the outward normal
    unsigned contactLimit=4; // per particle per step, 1..32
    // Optional distinct, borrowed pool. The burst points away from the
    // surface. A zero seed derives a stream from the source particle.
    // Only emission occurs, so the caller controls the secondary clock.
    System* secondary=nullptr;
    Burst onContact{};
    std::size_t maxSecondaryPerStep=SIZE_MAX; // excess is dropped, never deferred
};
struct StepReport {
    bool accepted=false;
    std::size_t contacts=0, bounces=0, resting=0, saturated=0, emitted=0, rejected=0;
};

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
    // Exclusive mutation. Supply seconds and a synchronous nearest-hit
    // query with finite world points and surface normals. The query must
    // not mutate either pool. Invalid profiles leave both pools untouched.
    // Results describe this step only. See tests/vortex/particle_profiles.cpp.
    StepReport step(double seconds,CollisionQuery collision,const ContactProfile& profile);
    // Called after host moving surfaces update, once per frame. Cost is O(attached decals).
    void updateSurfaces(SurfaceQuery surfaces);
    // Resets level statistics, attachments, tiles and deterministic sequence.
    void clear();
    Statistics statistics() const;
    const std::vector<Particle>& particles() const { return particles_; }
    const std::vector<Decal>& decals() const { return decals_; }
    const Limits& limits() const { return limits_; }

private:
    Limits limits_;
    Statistics stats_{};
    void recordUsage();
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
    template<bool profiled>
    StepReport integrate(double seconds,CollisionQuery collision,const ContactProfile& profile);
    void deposit(const Particle& particle, const Impact& impact, std::optional<MarkShape> shape);
    void stamp(const Decal& mark);
};

// One caller-owned clock per emitter. The caller chooses when to run it.
// Whole counts rejected by the pool are dropped (no catch-up backlog).
// Each non-empty tick derives a new deterministic seed from the template.
// Use a fixed simulation step for reproducible positions and random numbers.
// See tests/vortex/particle_profiles.cpp.
class EmissionClock {
    double carry_=0;
    std::uint32_t ordinal_=0;
public:
    void reset() { carry_=0; ordinal_=0; }
    unsigned emit(System& system, const Burst& source, double particlesPerSecond, double seconds);
};

} // namespace vortex::effects
