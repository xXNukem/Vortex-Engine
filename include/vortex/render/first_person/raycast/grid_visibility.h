#pragma once
#include <climits>
#include <cstddef>
#include <vector>

namespace vortex::first_person {
// Conservative surface candidates in a rectangular grid of convex cells.
// A straight ray cannot reverse either horizontal axis. A cell behind a
// closed boundary need not be visited unless a different monotone path
// reaches it. No assumptions about the view cone, pitch or draw distance.
// The caller emits the separating surface from the *near* cell. pass(a,b)
// may only reject completely opaque boundaries. Indices are row-major.
// Scratch and results belong to this object until the next collect call.
// Use separate objects for concurrent views. Invalid bounds yield no cells.
class GridVisibility {
public:
    template <class Pass> const std::vector<int>& collect(int width, int height, int x, int y, Pass pass) {
        queue_.clear();
        if (width <= 0 || height <= 0 || width > INT_MAX / height || x < 0 || y < 0 || x >= width ||
            y >= height)
            return queue_;
        visited_.assign(width * height, 0);
        const int origin = y * width + x;
        queue_.push_back(origin);
        visited_[origin] = 1;
        for (std::size_t next = 0; next < queue_.size(); ++next) {
            const int a = queue_[next], col = a % width, row = a / width;
            const auto consider = [&](int b) {
                if (!visited_[b] && pass(a, b)) {
                    visited_[b] = 1;
                    queue_.push_back(b);
                }
            };
            if (col <= x && col > 0) consider(a - 1);
            if (col >= x && col + 1 < width) consider(a + 1);
            if (row <= y && row > 0) consider(a - width);
            if (row >= y && row + 1 < height) consider(a + width);
        }
        return queue_;
    }

private:
    std::vector<unsigned char> visited_;
    std::vector<int> queue_;
};
}
