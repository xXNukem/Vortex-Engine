#pragma once

#include "vortex/effects/effect_system.h"

#include <cstdint>

namespace vortex::effects {
// Engine-side analogue of Outpost 33's damage response. All world units,
// enemy health rules, palettes and material IDs are supplied by the host.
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
    double referenceImpulse=5, referenceExplosionRadius=4;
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

// Four to six small directional/radial jets, not one perfectly symmetric ring.
// Calls the existing System::emit; no new renderer, worker pool or SDL state.
ImpactResponse emitImpact(System& system, const DamageEvent& event,
                          const ImpactPreset& preset);
} // namespace vortex::effects
