#pragma once

#include "vortex/effects/contact.h"

#include <cmath>
#include <cstdint>
#include <limits>

namespace vortex::effects::emission {
inline bool finite(Vec3 v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

// Burst and ImpactPreset share these ranges. Each caller checks its own
// direction, cone and scale before any particles or random samples are consumed.
template<class Settings>
bool validRanges(const Settings& settings, std::uint32_t firstMaterial) {
    if (!std::isfinite(settings.speedMin) || !std::isfinite(settings.speedMax) ||
        settings.speedMin < 0 || settings.speedMax < settings.speedMin) return false;
    if (!std::isfinite(settings.lifetime) || settings.lifetime <= 0 || !std::isfinite(settings.gravity) ||
        !std::isfinite(settings.horizontalDamping) || settings.horizontalDamping < 0) return false;
    if (!std::isfinite(settings.markSizeMin) || !std::isfinite(settings.markSizeMax) ||
        settings.markSizeMin <= 0 || settings.markSizeMax < settings.markSizeMin) return false;
    if (!(settings.decalChance >= 0 && settings.decalChance <= 1) ||
        !(settings.originJitter >= 0 && settings.originJitter <= 10000)) return false;
    return settings.materialVariants &&
           firstMaterial <= std::numeric_limits<std::uint32_t>::max() - (settings.materialVariants - 1);
}
}
