#include <vortex/render/first_person/raycast/projected_segment.h>
#include <vortex/render/first_person/sprites/indexed_billboards.h>
#include <stdexcept>
using namespace vortex::first_person;
void require(bool v) {
    if (!v)
        throw std::runtime_error("Projected segment fixture");
}
int main() {
    constexpr int one = 65536;
    SegmentView view{0, 0, one, 0, 256, 1, 176, 91 * one, -0xba2f, 0xb8ba, 0xba2f};
    ProjectedSegment p;
    // Horizontal depth, traversed right to left; endpoints included at native scale.
    require(projectTexturedSegment(view, {4 * one, 0, 4 * one, one}, p));
    require(p.firstDepth == 4 * one && p.firstHeight == 22 && p.columns.size() == 45);
    require(p.columns.front().x == 128 && p.columns.front().u == 63 && p.columns.back().x == 84);
    require(!projectTexturedSegment(view, {-one, 0, -one, one}, p));
    // Left frustum truncates this face before A. The first column samples its interior.
    require(projectTexturedSegment(view, {2 * one, 2 * one, 2 * one, one}, p));
    require(p.columns.front().x == 0 && p.columns.front().u > 0 && p.columns.front().u < 63);
    view.scale = 3;
    require(projectTexturedSegment(view, {4 * one, 0, 4 * one, one}, p));
    require(p.columns.front().x == 252 && p.columns.back().x == 383 && p.columns.size() == 132);
    require(p.columns.front().u == 0 && p.columns.back().u == 63);
    std::uint8_t texture[64]{}, lut[256]{};
    texture[33] = 4; // k=30 gives a 31-row half and a +1 sample at the horizon.
    std::vector<VerticalSpan> spans;
    vortex::sprites::appendIndexedColumn64(texture, {lut, {}}, 0, 3, 1, 30, 31, spans);
    require(spans.size() == 1 && spans.front().begin == 3 && spans.front().end == 4 &&
            spans.front().offset == 0);
    spans.clear();
    appendStippledColumn(spans, 2, 11, 3, 1, 7);
    require(spans.size() == 2 && spans[0].begin == 3 && spans[0].end == 6 && spans[1].begin == 9 &&
            spans[1].end == 11);
}
