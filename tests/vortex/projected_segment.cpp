#include "test_check.h"

#include <vortex/core/math/fixed_point.h>
#include <vortex/render/first_person/walls/paired_strip.h>
#include <vortex/render/first_person/raycast/projected_segment.h>
#include <vortex/render/first_person/sprites/indexed_billboards.h>

#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {
void require(bool v) {
    if (!v)
        throw std::runtime_error("Projected segment fixture");
}
}

int main() {
    using namespace vortex::first_person;
    constexpr int one = 65536;
    using vortex::math::projectFixed16;
    constexpr auto arrow = vortex::math::scaleDirection16(20, 46341, -46341);
    static_assert(arrow.x == 14 && arrow.y == -15);
    constexpr auto reverse = vortex::math::scaleDirection16(-20, 46341, -46341);
    static_assert(reverse.x == -15 && reverse.y == 14);
    // Each term floors independently before adding or subtracting. A
    // single rounding after rotation gives a different side and near test.
    constexpr auto diagonal = projectFixed16(1, 1, 46341, -46341);
    static_assert(diagonal.depth == -1 && diagonal.lateral == -1);
    constexpr auto half = projectFixed16(1, 1, 46341, 46341);
    static_assert(half.depth == 0 && half.lateral == 0);
    constexpr auto side = projectFixed16(-one, one, 0, -one);
    static_assert(side.depth == -one && side.lateral == one);
    constexpr auto far = std::int64_t(INT32_MIN) - UINT32_MAX;
    static_assert(projectFixed16(far, 0, -one, 0).depth == -far);
    for (auto value : {INT64_MIN, INT64_MAX}) {
        vortex_test::reject([&] { projectFixed16(value, 0, -one, 0); }, "Projected segment fixture");
    }
    vortex_test::reject([&] { projectFixed16(0, 0, 0, one + 1); }, "Projected segment fixture");
    const FixedSegment edge{-one, one, one, one};
    for (int i = 0; i < 32; ++i) {
        const auto sample = projectPairedStrip(edge, 0, one, (i + .5) / 32, 32, 16);
        // The right edge lies on the clipping plane. Q8 reaches 256.
        require(sample.column == i && sample.pair == (i >= 30 ? 15 : i / 2 + 1));
    }
    const auto clipped = projectPairedStrip({one, 2 * one, one, -2 * one}, one, 0, .5, 16, 8);
    require(clipped.column == 8 && clipped.pair == 4);
    require(projectPairedStrip({0, one, 0, 2 * one}, 0, one, .5, 32, 8).pair == 7);
    require(projectPairedStrip({1, one, 0, one}, 0, one, .5, 32, 8).pair == 7);
    require(!projectPairedStrip(edge, 0, -one, .5, 8, 8).pair);
    require(!projectPairedStrip({0, 1, 0, 1}, 0, one, .5, 8, 8).pair);
    require(!projectPairedStrip({one / 2, one, -one / 2, one}, 0, one, .5, 32, 8).pair);
    require(samplePairedStrip(1, 0, 8, 17, 7, 256, 256).pair == 7);
    require(samplePairedStrip(3, 1, 8, 17, 7).height == 12);
    vortex_test::reject([&] { projectPairedStrip(edge, 0, 0, .5, 8, 8); });
    vortex_test::reject([&] { projectPairedStrip(edge, 0, one, .5, 10, 8); });
    vortex_test::reject([&] { projectPairedStrip(edge, 0, one, .5, 8, -1); });
    vortex_test::reject([&] { projectPairedStrip(edge, 0, one, std::numeric_limits<double>::quiet_NaN(), 8, 8); });
    vortex_test::reject([] { samplePairedStrip(4, 4, 8, 17, 7); });
    vortex_test::reject([] { samplePairedStrip(4, 0, 8, 1, 1, 100, 50); });
    SegmentView view{0, 0, one, 0, 256, 1, 176, 91 * one, -0xba2f, 0xb8ba, 0xba2f};
    ProjectedSegment p;
    SegmentView wide{0,0,one,0,560,24,74,38*one,-248000,247000,248000};
    require(projectTexturedSegment(wide,{one,3*one,one,2*one},p));
    require(!p.columns.empty() && p.columns.front().x<100*24);
    wide.leftSlope=-8*one-1;
    require(vortex_test::throws<std::invalid_argument>([&]{
        projectTexturedSegment(wide,{one,3*one,one,2*one},p);
    }));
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
    // At extreme magnification only the two centre texels reach the viewport.
    spans.clear();
    texture[31] = 5;
    texture[32] = 6;
    const int maximum = std::numeric_limits<int>::max();
    vortex::sprites::appendIndexedColumn64(texture, {}, 0, 3, 1, maximum, double(maximum) + 1, spans);
    require(spans.size() == 2 && spans[0].begin == 0 && spans[0].end == 3 && spans[0].offset == 5 &&
            spans[1].begin == 3 && spans[1].end == 6 && spans[1].offset == 6);
    spans.clear();
    appendStippledColumn(spans, 2, 11, 3, 1, 7);
    require(spans.size() == 2 && spans[0].begin == 3 && spans[0].end == 6 && spans[1].begin == 9 &&
            spans[1].end == 11);
}
