#pragma once

#include <cstdint>

namespace vortex::first_person {
// Packed RGBA samples from atlas[offset + (phase + (y-origin)*step)/divisor].
// Write bounds are half-open. The numerator must be nonnegative for visible
// rows. Signed step supports sampling in either direction. Divisor is positive.
struct VerticalSpan {
    int begin, end, origin, phase, step, divisor;
    std::uint32_t offset;
};

struct ColumnSpans {
    std::uint32_t first, count;
};
}
