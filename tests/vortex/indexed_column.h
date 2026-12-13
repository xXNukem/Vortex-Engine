#pragma once

#include <vortex/render/first_person/vertical_spans.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <vector>

namespace sprite_test {

// These sprite spans carry one palette index per run. Preserve opaque zero
// and reserve -1 for a row that was never covered.
template<std::size_t Height>
bool readColumn(const std::vector<vortex::first_person::VerticalSpan>& spans,
                std::array<int, Height>& column) {
    column.fill(-1);
    for (const auto& span : spans) {
        if (span.begin < 0 || span.begin >= span.end || std::size_t(span.end) > Height ||
            span.offset > 255) return false;
        std::fill(column.begin() + span.begin, column.begin() + span.end, int(span.offset));
    }
    return true;
}

}
