#pragma once
#include <vortex/render/first_person/raycast/stepped_column.h>
#include <algorithm>
#include <climits>
#include <stdexcept>
#include <cstdint>
#include <vector>

namespace vortex::sprites {
// Screen-space rectangles and depths in the same integer units as the traced
// column. Surfaces are packed column-major. The row-major key mask and atlas
// must outlive emission. Source axes are 1..32767. All-zero mask bytes skip
// the corresponding texel. See tests/vortex/stepped_column.cpp.
struct ColumnBillboard {
    int left, top, width, height, depth;
    int sourceWidth, sourceHeight;
    std::uint32_t offset;
    const std::uint8_t* mask;
    bool centerSample;
};

class ColumnBillboards {
    std::vector<ColumnBillboard> list_;

public:
    // One writer. reset retains capacity. Submit in tie order, sort once
    // before appending any columns. Invalid source ranges throw on add.
    void reset() { list_.clear(); }
    std::size_t size() const { return list_.size(); }
    void add(ColumnBillboard b) {
        if (!b.mask || b.width <= 0 || b.height <= 0 || b.sourceWidth <= 0 || b.sourceHeight <= 0 ||
            b.sourceWidth > 32767 || b.sourceHeight > 32767 || b.top > INT_MAX - b.height ||
            b.offset > UINT32_MAX - std::uint32_t(b.sourceWidth * b.sourceHeight - 1))
            throw std::invalid_argument("Invalid column billboard");
        list_.push_back(b);
    }
    void sort() {
        std::stable_sort(list_.begin(), list_.end(),
                         [](const auto& a, const auto& b) { return a.depth > b.depth; });
    }
    // Append after walls and planes. No writes outside the opening at depth.
    // originY translates horizon-relative rows to frame coordinates.
    // The translated aperture bounds must fit signed int.
    void append(std::vector<first_person::VerticalSpan>& spans, const first_person::SteppedColumn& ray, int x,
                int originY) const {
        for (const auto& b : list_) {
            const auto dx = std::int64_t(x) - b.left;
            if (dx < 0 || dx >= b.width) continue;
            const auto* a = ray.opening(b.depth);
            if (!a) continue;
            const int w = b.sourceWidth, h = b.sourceHeight;
            const int phase = b.centerSample ? (w << 15) / b.width : 0;
            const int col = int((dx * ((w << 16) / b.width) + phase) >> 16);
            first_person::VerticalSpan span{b.top,
                                            b.top + b.height,
                                            b.top,
                                            b.centerSample ? (h << 15) / b.height : 0,
                                            (h << 16) / b.height,
                                            65536,
                                            b.offset + col * h};
            first_person::appendMaskedSpan(spans, span, a->top + originY, a->bottom + originY,
                                           [&](std::int64_t row) { return b.mask[row * w + col] != 0; });
        }
    }
};
}
