#pragma once

#include <vortex/core/math/fixed_point.h>

#include <cstdint>
#include <limits>
#include <stdexcept>

namespace vortex::first_person {

// Plane, crossing and wall projections share the same signed range.
// Keep the original diagnostic for the projection that rejected the input.
struct GridArithmetic {
    const char* overflow;

    int narrow(std::int64_t value) const {
        if (value < std::numeric_limits<int>::min() || value > std::numeric_limits<int>::max())
            throw std::overflow_error(overflow);
        return static_cast<int>(value);
    }

    int product16(int a, int b) const {
        return narrow(math::fixedFloor<65536>(std::int64_t(a) * b));
    }
};

} // namespace vortex::first_person
