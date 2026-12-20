#pragma once

#include "vortex/effects/effect_system.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace vortex::effects {
// Input to emitSpray. The consumer maps its own event to strength and
// radiality in [0,1]. Gain scales the count (saturated at 3). Positions
// use the caller's world units. The seed belongs to this event only.
struct Spray {
    Vec3 point{}, direction{1,0,0};
    double strength=0, radiality=0, gain=1;
    std::uint32_t seed=1;
};

// Compatibility input for existing emitImpact consumers. Prefer Spray
// for new integrations. Its caller owns any application-specific rules.
struct DamageEvent {
    Vec3 point{}, direction{1,0,0};
    double damage=0, healthBefore=1, maximumHealth=1;
    double impulse=0, explosionRadius=0, radiality=0;
    unsigned hitCount=1;
    double intensity=1.0; // Host scale; a fatal hit can amplify it.
    std::uint32_t seed=1;
};

struct ImpactPreset {
    unsigned minParticles=8, maxParticles=36, hardCap=96;
    double speedMin=180, speedMax=550;
    double lifetime=.70, gravity=250, horizontalDamping=2.3;
    double markSizeMin=9, markSizeMax=33, decalChance=.86;
    double coneMin=.10, coneMax=.75;
    double referenceImpulse=5, referenceExplosionRadius=4; // Compatibility input for emitImpact.
    std::uint32_t firstMaterial=0;
    unsigned materialVariants=1;
    double backSprayFraction=0; // Portion of jets directed toward the shooter; 0 preserves previous behavior.
    double originJitter=0; // Localized three-dimensional impact spray, world units.
    std::uint8_t maxProjectedPixels=3;
};

struct ImpactResponse {
    double severity=0, radiality=0;
    unsigned requested=0, emitted=0;
};

// Generic, deterministic multi-jet emission. Borrows all inputs for the
// call, requires exclusive access to system. No surface marks until an
// actual contact. Invalid parameters admit nothing. See particle_profiles.
ImpactResponse emitSpray(System& system, const Spray& event, const ImpactPreset& preset);

// Backward-compatible translation to emitSpray, tested in impact_response.
ImpactResponse emitImpact(System& system, const DamageEvent& event,
                          const ImpactPreset& preset);


// Liquid contact and delayed release are separate events. The caller owns
// scheduling, colours, frame of reference and seed. All distances in the
// returned editable template are in host units. Times are seconds. Borrow
// the system exclusively on its simulation thread for either emission.
struct SplashProfile {
    ImpactPreset contact;
    std::array<Burst,3> release;
    double impulsePerUnit=.65, radiality=.09, fatalIntensity=1.4;
    double directionZ=.16, axisTolerance=1e-5;
    // Compatibility adapter. For new callers pass a normalized Spray and contact to emitSpray.
    ImpactResponse hit(System&, Vec3 point, double heading, double damage, double healthBefore,
                       double maximumHealth, std::uint32_t seed) const;
    std::size_t burst(System&, Vec3 point, Point axis, double fallbackAngle, std::uint32_t seed) const;
};

// Asymmetric forward, lateral and return sprays. Scale is host length per
// template unit. Invalid scales throw. The default uses eight material slots.
SplashProfile directedSplash(double scale=1, std::uint32_t firstMaterial=0, unsigned variants=8);
} // namespace vortex::effects
