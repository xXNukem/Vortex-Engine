#pragma once
#include "vortex/core/math/fixed_point.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace vortex::math {
// Rotate integer coordinates with signed fixed-point coefficients. Both axes
// round toward negative infinity. The divisor includes any output scale.
template<std::int64_t Divisor>
std::array<std::int64_t,2> rotateFixed(int x,int y,std::int16_t cosine,std::int16_t sine) {
    return {fixedFloor<Divisor>(std::int64_t(x)*cosine-std::int64_t(y)*sine),
            fixedFloor<Divisor>(std::int64_t(y)*cosine+std::int64_t(x)*sine)};
}

// Table of first-octant angles indexed by floor(min/max * (N-1)).
// One quadrant is quarterTurn units. The zero vector uses the first entry.
template<class T,std::size_t N>
int tabulatedAngle(int x,int y,const std::array<T,N>& octant,int quarterTurn) {
    static_assert(N>=2);
    auto a=x<0 ? -std::int64_t(x) : std::int64_t(x);
    auto b=y<0 ? -std::int64_t(y) : std::int64_t(y);
    const bool swapped=a<b;
    if (swapped) std::swap(a,b);
    int angle=octant[a ? std::uint64_t(b)*(N-1)/a : 0];
    if (swapped) angle=quarterTurn-angle;
    if (x<0) angle=2*quarterTurn-angle;
    if (y<0) angle=-angle;
    return angle<0 ? angle+4*quarterTurn : angle;
}
}
