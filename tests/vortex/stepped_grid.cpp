#include <vortex/render/first_person/raycast/stepped_grid.h>
#include <climits>

int main() {
    using namespace vortex::first_person;
    SteppedGrid ray{4, 8, -1, 1, 7, 5, 23, 16, 25};
    const auto a = ray.next();
    if (!a.crossedX || a.dx != 23 || a.dy != 15 || ray.column != 3 || ray.remainingY != 1) return 1;
    const auto b = ray.next();
    if (b.crossedX || b.dx || b.dy != 1 || ray.row != 9 || ray.remainingX != 25) return 2;
    std::vector<VerticalSpan> spans;
    for (int stride : {0, 3, -5, 38, -38, INT_MIN, INT_MAX}) {
        spans.clear();
        appendWrappedColumn(spans, 3, 80, 42, -12, stride, 4, 7);
        int row = 3;
        for (auto s : spans) {
            if (s.begin != row) return 3;
            while (row < s.end) {
                const auto n = -12 + std::int64_t(stride) * (row - 3);
                if (spanNumerator(s, row++) != (n % 28 + 28) % 28 || s.offset != 42) return 4;
            }
        }
        if (row != 80) return 5;
    }
    spans.clear();
    appendTileColumn(spans, 0, 3, 100, 3, 7, 0, 7 << 16, -65536, 65536);
    if (spans.size() != 3 || spans[0].offset != 107 || spans[1].offset != 124 ||
        spans[2].offset != 117) return 6;
}
