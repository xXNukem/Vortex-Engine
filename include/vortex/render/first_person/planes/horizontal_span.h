#pragma once

#include <cstdint>

namespace vortex::first_person {
// Signed 16.16 UV at the span origin, with modulo-2^32 per-pixel increments.
struct HorizontalUV { std::int32_t u, v, du, dv; };

// Compose a half-open interval within a caller-owned row. UV starts at begin.
// sample receives screen x and signed integer texel coordinates; it resolves
// wrapping, material and color. covered selects writable pixels. The caller
// ensures bounds and exclusive writes to this interval until the call returns.
template<class Covered, class Sample>
void composeHorizontalSpan(std::uint32_t* row, int begin, int end, HorizontalUV uv,
                           Covered covered, Sample sample)
{
    auto u = std::uint32_t(uv.u), v = std::uint32_t(uv.v);
    const auto integer = [](std::uint32_t fixed) {
        return int((fixed >> 16) ^ 0x8000u) - 32768;
    };
    for (int x = begin; x < end; ++x) {
        if (covered(x)) row[x] = sample(x, integer(u), integer(v));
        u += std::uint32_t(uv.du);
        v += std::uint32_t(uv.dv);
    }
}
} // namespace vortex::first_person
