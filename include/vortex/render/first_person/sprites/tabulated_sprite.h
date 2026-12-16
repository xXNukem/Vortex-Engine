#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <vector>

namespace vortex::sprites {

// Borrow both immutable source axes through render (including worker completion).
// Offsets are in pixels from the integer view centre to the uncut top left.
// Flips reflect source indices after lookup. Null axes select normal projection.
// Missing, empty or out-of-range axes, wall impacts and size caps reject a grid.
struct SpriteGrid {
    int left{}, top{};
    const std::vector<int>* columns{};
    const std::vector<int>* rows{};
};

// Integer projection for art authored on a grid. Lateral and depth are signed
// view coordinates, pre-scaled so their quotient gives the horizontal group.
// Scale is the capped reciprocal depth. Both divisions truncate towards zero.
struct GridProjection {
    int column, scale;

    static std::optional<GridProjection> project(std::int64_t lateral, std::int64_t depth,
                                                 int numerator, int limit) {
        if (depth <= 0 || numerator <= 0 || limit <= 0) return std::nullopt;
        const auto x = lateral / depth;
        if (x < std::numeric_limits<int>::min() || x > std::numeric_limits<int>::max())
            return std::nullopt;
        const auto size = numerator / depth;
        return GridProjection{int(x), size > limit ? limit : int(size)};
    }

    // Centre in whole groups. Vertical offset is in unscaled row units,
    // positive down. The anchor row is relative to the uncut destination.
    std::optional<SpriteGrid> place(const std::vector<int>& columns, const std::vector<int>& rows,
                                    int group, double offset, int anchorRow) const {
        constexpr int high = std::numeric_limits<int>::max();
        constexpr int low = std::numeric_limits<int>::min();
        if (group <= 0 || columns.empty() || columns.size() > high || columns.size() % group ||
            rows.empty() || rows.size() > high) return std::nullopt;
        const auto x = std::int64_t(column) * group - int(columns.size()) / group / 2 * group;
        const auto y = std::floor(offset * scale) - anchorRow;
        if (x < low || x > high || !(y >= low && y <= high)) return std::nullopt;
        return SpriteGrid{int(x), int(y), &columns, &rows};
    }
};

// Expand an optional source group table to source texels in lane order.
// Without a table, sample groups at their leading edge. Returns owned data.
inline std::vector<int> groupedAxis(int source, int count, int lanes,
                                    const std::vector<int>* groups = nullptr) {
    constexpr int high = std::numeric_limits<int>::max();
    if (source <= 0 || count <= 0 || lanes <= 0 || source > high / lanes || count > high / lanes ||
        (groups && groups->size() != static_cast<std::size_t>(count)))
        throw std::invalid_argument("Invalid group dimensions");
    std::vector<int> axis;
    axis.reserve(count * lanes);
    for (int i = 0; i < count; ++i) {
        const int group = groups ? (*groups)[i] : int(std::int64_t(i) * source / count);
        if (group < 0 || group >= source) throw std::invalid_argument("Invalid group index");
        for (int j = 0; j < lanes; ++j) axis.push_back(group * lanes + j);
    }
    return axis;
}

} // namespace vortex::sprites
