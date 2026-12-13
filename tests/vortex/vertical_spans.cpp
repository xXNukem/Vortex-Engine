#include "vortex/render/first_person/render_workers.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

int main() {
    using namespace vortex::first_person;
    std::array<ColumnSpans,64> columns{};
    const VerticalSpan spans[] = {{-2,4,-2,0,1,1,0},{2,5,4,0,-1,1,2}};
    const std::uint32_t atlas[] = {10,11,12,13,14,15};
    for (unsigned threads : {1u,4u}) {
        columns.fill({0,2});
        RenderWorkers workers(threads);
        std::vector<std::uint32_t> pixels(64*6);
        if (!workers.composeVerticalSpans(pixels,64,6,columns.data(),spans,2,atlas,6)) return 1;
        const unsigned expected[] = {12,13,14,13,12,0};
        for (unsigned i=0;i<pixels.size();++i)
            if (pixels[i]!=expected[i/64]) return 2;
        const auto before=pixels;
        if (workers.composeVerticalSpans(pixels,64,6,columns.data(),spans,2,atlas,4) ||
            pixels!=before) return 3;

        // Only the visible endpoints count. The first is the highest atlas
        // sample, and the final numerator is zero despite bottom clipping.
        columns.fill({0,1});
        const VerticalSpan reverse{-1, 8, 0, 10, -2, 3, 2};
        const auto compose = [&](const VerticalSpan& span) {
            return workers.composeVerticalSpans(pixels, 64, 6, columns.data(), &span, 1, atlas, 6);
        };
        if (!compose(reverse)) return 4;
        const unsigned reversed[] = {15, 14, 14, 13, 12, 12};
        for (std::size_t i = 0; i < pixels.size(); ++i)
            if (pixels[i] != reversed[i / 64]) return 5;

        const auto reversedPixels = pixels;
        auto invalid = reverse;
        invalid.phase = 9;
        if (compose(invalid) || pixels != reversedPixels) return 6;
        invalid = reverse;
        invalid.offset = 3;
        if (compose(invalid) || pixels != reversedPixels) return 7;
        invalid = reverse;
        invalid.divisor = 0;
        if (compose(invalid) || pixels != reversedPixels) return 8;
    }
}
