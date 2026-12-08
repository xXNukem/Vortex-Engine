#pragma once
#include <cstdint>

namespace vortex::math {
// Signed fixed-point rescaling with floor rounding, including negative values
// exactly divisible by the scale. Avoids negating the minimum signed integer.
template<std::int64_t Scale>
constexpr std::int64_t fixedFloor(std::int64_t value) {
    static_assert(Scale>0);
    return value/Scale - (value%Scale<0);
}
}
