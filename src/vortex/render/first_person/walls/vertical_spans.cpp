#include "vortex/render/first_person/render_workers.h"
#include "../../worker_pool.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <vector>

namespace vortex::first_person {
bool RenderWorkers::composeVerticalSpans(std::vector<std::uint32_t>& pixels, int width, int height,
                                         const ColumnSpans* columns, const VerticalSpan* spans,
                                         std::size_t spanCount, const std::uint32_t* atlas,
                                         std::size_t atlasSize) {
    if (width <= 0 || height <= 0 || !columns || (!spans && spanCount) || (!atlas && atlasSize) ||
        std::uint64_t(width) * height != pixels.size()) return false;
    for (int x = 0; x < width; ++x) {
        const auto range = columns[x];
        if (range.first > spanCount || range.count > spanCount - range.first) return false;
        for (std::size_t i = range.first; i < std::size_t(range.first) + range.count; ++i) {
            const auto& s = spans[i];
            const int begin = std::max(0,s.begin), end = std::min(height,s.end);
            if (s.divisor <= 0 || s.end < s.begin) return false;
            if (begin >= end) continue;
            if (!span_detail::samplesFit(s, begin, end, atlasSize)) return false;
        }
    }
    detail::forRanges(pool_.get(), width, 16, [&](std::size_t left, std::size_t right) {
        for (auto x = left; x < right; ++x) {
            const auto range = columns[x];
            for (std::size_t i = range.first; i < std::size_t(range.first) + range.count; ++i) {
                const auto& s = spans[i];
                const int begin = std::max(0,s.begin), end = std::min(height,s.end);
                if (begin >= end) continue;
                auto value = spanNumerator(s,begin);
                const auto paint = [&](auto lit) {
                    for (int y = begin; y < end; ++y) {
                        auto color = atlas[s.offset + value/s.divisor];
                        if constexpr (decltype(lit)::value) color = s.light.apply(color, y-begin, end-begin);
                        pixels[std::size_t(y)*width+x] = color;
                        if (y+1 < end) value += s.step;
                    }
                };
                if (s.light.first | s.light.last) paint(std::true_type{});
                else paint(std::false_type{});
            }
        }
    });
    return true;
}
}
