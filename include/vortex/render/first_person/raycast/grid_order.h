#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <climits>
#include <numeric>

namespace vortex::first_person {

// Cached occluder order for a row-major grid. Query with cell coordinates.
// The block containing the eye supplies a stable center across nearby frames.
// Out-of-grid queries clamp to the nearest edge. The returned array is owned
// by this instance and may change at the next call. Use one per view/thread.
// See tests/vortex/stepped_column.cpp.
template <int Width, int Height, int Block> class GridOrder {
    static_assert(Width > 0 && Height > 0 && Block > 0 && Width <= INT_MAX / Height);

public:
    const auto& nearFirst(int col, int row) {
        const int x = center(col, Width), y = center(row, Height);
        if (x == x_ && y == y_) return order_;
        x_ = x;
        y_ = y;
        const auto rank = [x, y](int i) {
            const std::int64_t dx = i % Width - x, dy = i / Width - y;
            return dx * dx + dy * dy;
        };
        std::iota(order_.begin(), order_.end(), 0);
        std::sort(order_.begin(), order_.end(), [&](int a, int b) {
            const auto da = rank(a), db = rank(b);
            return da != db ? da < db : a < b;
        });
        return order_;
    }

private:
    static int center(int coordinate, int extent) {
        const int start = std::clamp(coordinate, 0, extent - 1) / Block * Block;
        return start + std::min(Block, extent - start) / 2;
    }
    int x_ = -1, y_ = -1;
    std::array<int, Width * Height> order_{};
};
}
