#pragma once
#include <cstdint>
#include <stdexcept>

namespace vortex::math {
// Signed fixed-point rescaling with floor rounding, including negative values
// exactly divisible by the scale. Avoids negating the minimum signed integer.
template<std::int64_t Scale>
constexpr std::int64_t fixedFloor(std::int64_t value) {
    static_assert(Scale>0);
    return value/Scale - (value%Scale<0);
}

struct FixedDisplacement {
    std::int64_t x,y;
};

// Scale a signed 16.16 direction by a signed distance. Both components
// floor to the caller's distance units, including on the negative half-plane.
// Reject coefficients outside [-1,1] and offsets too wide for a unit product.
constexpr FixedDisplacement scaleDirection16(std::int64_t distance,std::int32_t dx,std::int32_t dy) {
    constexpr std::int64_t unit=65536,limit=INT64_MAX/unit;
    if(dx< -unit || dx>unit || dy< -unit || dy>unit ||
       distance< -limit || distance>limit)
        throw std::invalid_argument("Invalid fixed direction or distance");
    return {fixedFloor<unit>(distance*dx),fixedFloor<unit>(distance*dy)};
}

struct FixedViewCoordinates {
    std::int64_t depth,lateral;
};

// Project a relative displacement onto a signed 16.16 forward basis and
// its right axis (dy,-dx). Both axis contributions use scaleDirection16's
// units and limits. Each product floors before the sum or difference.
constexpr FixedViewCoordinates projectFixed16(std::int64_t x,std::int64_t y,
                                              std::int32_t dx,std::int32_t dy) {
    const auto a=scaleDirection16(x,dx,dy);
    const auto b=scaleDirection16(y,dx,dy);
    return {a.x+b.y,a.y-b.x};
}
}
