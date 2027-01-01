#include <vortex/core/graphics/indexed_blit.h>
#include <vortex/render/first_person/decals/perspective_paint.h>
#include <vortex/render/first_person/sprites/column_billboard.h>
#include <vortex/render/first_person/render_workers.h>
#include <vortex/render/first_person/raycast/grid_order.h>
#include <vortex/core/graphics/texture.h>
#include <array>
#include <stdexcept>
#include <utility>
using namespace vortex;

namespace {
void require(bool ok) {
    if (!ok) throw std::runtime_error("Stepped view regression");
}

void magnify() {
    std::vector<std::uint32_t> atlas{1};
    require(appendTextureColumns(atlas, {}) == 1);
    require(appendTextureColumns(atlas, {2, 2, {{1, 0, 0}, {2, 0, 0}, {3, 0, 0}, {4, 0, 0}}}) == 1);
    require(atlas == std::vector<std::uint32_t>{1, 0x010000ff, 0x030000ff, 0x020000ff, 0x040000ff});
    try {
        appendTextureColumns(atlas, {1, 1, {}});
        require(false);
    } catch (const std::invalid_argument&) {
        require(atlas.size() == 5);
    }
    // Uneven enlargement with transparent holes, both sides clipped in Y.
    std::array<std::uint32_t, 256> palette{};
    palette[1] = 0x12345678;
    palette[2] = 0x456789ab;
    const std::uint8_t indices[]{0, 1, 2, 99, 2, 0, 1, 99};
    const IndexedMaterial image{indices, 3, 2, palette.data(), nullptr, 0};
    for (int y : {-2, 1}) {
        std::vector<std::uint32_t> frame(44, 7);
        require(composeIndexed(image, 4, {0, 0, 3, 2}, frame.data(), 10, 4, 11, {1, y, 8, 5}));
        for (int r = 0; r < 4; ++r)
            for (int x = 0; x < 11; ++x) {
                int index = 0;
                if (r >= y && r < y + 5 && x >= 1 && x < 9)
                    index = indices[4 * ((r - y) * 2 / 5) + (x - 1) * 3 / 8];
                require(frame[r * 11 + x] == (index ? palette[index] : 7));
            }
    }
}

void columns() {
    using namespace first_person;
    GridOrder<5, 3, 2> grid;
    auto first = grid.nearFirst(0, 0);
    require(first[0] == 6 && first[1] == 1 && first[2] == 5 && first == grid.nearFirst(1, 1));
    require(grid.nearFirst(8, 3)[0] == 14 && grid.nearFirst(-1, -1) == first);
    std::pair<int, int> origins[5];
    clipGridOrigins(
        origins, 5, 2, [](int i) { return std::pair{2 + i, 2 + i}; }, [](auto p) { return p; },
        [](int x, int y) { return x != 3 || y != 2; });
    require(origins[0].first == 0 && origins[4].first == 2);
    SteppedColumn column;
    int cells = 0;
    column.trace(
        {0, 0, 1, 1, 10, 1, 100, 100, 100}, {10, -5, 5}, 3, 1, 8, 80,
        [](int x, int) {
            return x == 0 ? SteppedColumn::Heights{100, -100} : SteppedColumn::Heights{60, -60};
        },
        [](auto) { return 10; },
        [&](const SteppedSlice& s) {
            if (cells == 1) {
                require(s.enteredX && s.nearDepth == 20 && s.farDepth == 30);
                require(s.lowerWall.begin == 3 && s.lowerWall.end == 5);
                require(s.upperWall.begin == -5 && s.upperWall.end == -3);
                require(s.ground.begin == 2 && s.ground.end == 3);
            }
            ++cells;
        });
    require(cells == 3 && column.opening(19)->bottom == 5 && column.opening(20)->bottom == 3);
    require(!column.opening(40));

    sprites::ColumnBillboards sprites;
    const std::uint8_t mask[]{0, 1, 1, 0};
    sprites.add({0, 0, 2, 10, 20, 2, 2, 0, mask, false});
    sprites.add({0, 0, 2, 10, 40, 2, 2, 0, mask, false});
    sprites.sort();
    SpanBatch batch;
    for (int x = 0; x < 2; ++x) {
        sprites.append(batch.spans, column, x, 5);
        batch.endColumn();
    }
    const std::uint32_t atlas[]{0, 22, 33, 0};
    std::vector<std::uint32_t> pixels(20, 0);
    RenderWorkers workers(1);
    require(workers.composeVerticalSpans(pixels, 2, 10, batch.columns.data(), batch.spans.data(),
                                         batch.spans.size(), atlas, 4));
    require(pixels[3] == 0 && pixels[5] == 33 && pixels[12] == 22 && pixels[16] == 0);
}

void paint() {
    using namespace perspective;
    PaintAtlas paint;
    Catalog atlas;
    paint.reset(atlas, 2, {{}});
    const auto revision = atlas.patchRevision;
    Batch quads;
    const Camera camera({0, 0, 0}, 0, 0, 32, 32, 16);
    std::vector<effects::Decal> marks(2);
    for (unsigned i = 0; i < marks.size(); ++i) {
        auto& m = marks[i];
        m.point = {10, 0, 0};
        m.normal = {-1, 0, 0};
        m.surface = effects::Surface::Wall;
        m.width = m.height = 1;
        m.surfaceId = i;
        m.stain = std::make_shared<effects::StainLayer>();
        m.stain->left = m.stain->top = 0;
        m.stain->right = m.stain->bottom = 1;
        m.stain->texels[0].coverage = 255;
    }
    const auto crop = [](const void*, const effects::Decal& mark) {
        return mark.surfaceId ? PaintWindow{0, 0, 1, .5} : PaintWindow{0, 0, 0, 0};
    };
    paint.appendWindows(atlas, quads, marks, camera, {{crop, nullptr}, {nullptr, nullptr}});
    require(quads.size() == 3 && atlas.patchRevision == revision + 1);
    require(atlas.patches.size() == 2 && atlas.patches[0].start == 0 && atlas.patches[1].start == 1024);
    paint.append(atlas, quads, marks, camera);
    require(quads.size() == 5 && atlas.patchRevision == revision + 1);
}
}
int main() {
    magnify();
    columns();
    paint();
}
