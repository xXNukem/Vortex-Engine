#pragma once

#include "vortex/core/geometry/point.h"
#include "vortex/core/math/constants.h"
#include <cmath>
#include <cstdint>
#include <stdexcept>

namespace vortex {
// Reduce radians by the nearest full turn before rounding half-units away
// from zero. The result is in [0,turnUnits). No table or device state.
inline unsigned quantizedHeading(double radians,unsigned turnUnits) {
    if (!turnUnits || !std::isfinite(radians)) throw std::invalid_argument("Invalid heading");
    const auto angle=std::llround(std::remainder(radians,2*math::pi)*(turnUnits*.5)/math::pi);
    return unsigned((angle+turnUnits)%turnUnits);
}

// Signed shortest arc from reference to heading. Reduce operands before
// subtraction, preserving the sign at each exact half-turn (including ties
// between opposite box faces). See tests/vortex/actor_system.cpp.
inline int signedHeadingDelta(std::int64_t heading,std::int64_t reference,unsigned turnUnits) {
    if (!turnUnits) throw std::invalid_argument("Invalid heading period");
    const auto reduce=[turnUnits](std::int64_t angle) {
        angle%=turnUnits;
        const auto half=std::int64_t(turnUnits/2);
        return angle>half ? angle-turnUnits : angle< -half ? angle+turnUnits : angle;
    };
    return int(reduce(reduce(heading)-reduce(reference)));
}

// +X is heading zero, increasing toward +Y. Preserve the supplied phase
// (including whole turns) and the sign of distance. See actor_system.cpp.
inline Point headingDisplacement(unsigned heading,unsigned turnUnits,double distance) {
    if (!turnUnits || !std::isfinite(distance)) throw std::invalid_argument("Invalid heading displacement");
    const double radians=double(heading)*math::pi/(turnUnits*.5);
    return {distance*std::cos(radians),distance*std::sin(radians)};
}

// Nearest equal sector in a circular heading, relative to a facing sector.
// Exact halfway ties choose the increasing sector. Both phases wrap. The
// positive sector count must divide turnUnits evenly.
inline unsigned headingSector(std::int64_t heading,unsigned turnUnits,unsigned sectors,unsigned facing=0) {
    if (!turnUnits || !sectors || turnUnits%sectors) throw std::invalid_argument("Invalid heading sectors");
    const auto step=turnUnits/sectors;
    auto angle=heading%turnUnits;
    if (angle<0) angle+=turnUnits;
    return unsigned(((angle+step/2)/step+sectors-facing%sectors)%sectors);
}
}
