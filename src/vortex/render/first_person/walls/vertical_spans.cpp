#include "vortex/render/first_person/render_workers.h"
#include "../../worker_pool.h"
#include <algorithm>

namespace vortex::first_person {
namespace {
std::int64_t numerator(const VerticalSpan& s, int y) {
    return s.phase + (std::int64_t(y) - s.origin) * s.step;
}
}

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
            const auto first = numerator(s,begin), last = numerator(s,end-1);
            if (std::min(first,last) < 0 || s.offset >= atlasSize ||
                std::uint64_t(std::max(first,last) / s.divisor) >= atlasSize - s.offset) return false;
        }
    }
    detail::forRanges(pool_.get(), width, 16, [&](std::size_t left, std::size_t right) {
        for (auto x = left; x < right; ++x) {
            const auto range = columns[x];
            for (std::size_t i = range.first; i < std::size_t(range.first) + range.count; ++i) {
                const auto& s = spans[i];
                const int begin = std::max(0,s.begin), end = std::min(height,s.end);
                auto value = numerator(s,begin);
                for (int y = begin; y < end; ++y) {
                    pixels[std::size_t(y)*width+x] = atlas[s.offset + value/s.divisor];
                    if (y+1 < end) value += s.step;
                }
            }
        }
    });
    return true;
}
}
