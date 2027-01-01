#pragma once
#include <vortex/render/first_person/vertical_spans.h>
#include <algorithm>
#include <cstdint>
#include <vector>

namespace vortex::first_person {
// Discrete traversal in a caller-defined fixed-point basis. Unlike a
// continuous DDA, each crossing discards the remainder of the time
// quotient before advancing the transverse component. Ties cross X
// first. Positive speeds and period, remaining distances in [0,period],
// signs +/-1. Caller bounds traversal and owns cell/crossing semantics.
struct SteppedGrid {
    int column, row, signX, signY, speedX, speedY, remainingX, remainingY, period;
    struct Step { bool crossedX; int dx, dy; };
    Step next() {
        const int tx = remainingX / speedX, ty = remainingY / speedY;
        if (tx <= ty) {
            const Step step{true, remainingX, tx * speedY};
            remainingX = period;
            remainingY -= step.dy;
            column += signX;
            return step;
        }
        const Step step{false, ty * speedX, remainingY};
        remainingX -= step.dx;
        remainingY = period;
        row += signY;
        return step;
    }
};

// Split a clipped interval at repeat boundaries in a contiguous atlas
// column. phase is relative to begin. divisor and period (samples) must
// be positive with product <= INT_MAX. Rows are framebuffer coordinates.
inline void appendWrappedColumn(std::vector<VerticalSpan>& output, int begin, int end,
                                std::uint32_t offset, int phase, int step, int divisor, int period) {
    const int limit = divisor * period;
    std::int64_t start = phase;
    while (begin < end) {
        start %= limit;
        if (start < 0) start += limit;
        const auto run = step == 0 ? end - begin :
            1 + (step > 0 ? (limit - start - 1) / step : start / -std::int64_t(step));
        const int count = int(std::min<std::int64_t>(run, end - begin));
        output.push_back({begin, begin + count, begin, int(start), step, divisor, offset});
        begin += count;
        start += count * std::int64_t(step);
    }
}

// Clipped column of a repeating, column-major power-of-two tile.
// UV is signed 16.16 relative to begin. Mask arguments are size minus one.
// As with appendConstantRun, provide storage local to this column.
inline void appendTileColumn(std::vector<VerticalSpan>& output, int begin, int end,
                             std::uint32_t offset, unsigned maskX, unsigned maskY,
                             std::uint32_t u, std::uint32_t v, int du, int dv) {
    for (int y = begin; y < end; ++y, u += du, v += dv) {
        const auto sample = ((u >> 16) & maskX) * (maskY + 1) + ((v >> 16) & maskY);
        appendConstantRun(output, y, y + 1, offset + sample);
    }
}
}
