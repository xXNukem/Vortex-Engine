#include "vortex/render/first_person/sprites/sprite_sampling.h"

#include "indexed_column.h"
#include "vortex/render/first_person/sprites/sprite_renderer.h"
#include "vortex/render/first_person/render_workers.h"
#include "vortex/render/first_person/sprites/indexed_billboards.h"

#include "vortex/render/first_person/sprites/tabulated_sprite.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

using namespace vortex::sprites;

namespace {
bool gridSampling() {
    Bank bank;
    bank.images.push_back({{4, 2, {{}, {}, {}, {}, {}, {}, {9, 0, 0}, {0, 8, 0}}}, 0, 0,
                           {0, 0, 0, 0, 0, 0, 1, 1}});
    const Projection view{4, 2, 1, 0};
    const auto pose = GridProjection::project(-5, 3, 32, 7);
    if (!pose || pose->column != -1 || pose->scale != 7) return false;
    const auto columns = groupedAxis(2, 2, 2);
    std::vector<int> rows{0, 1, 1};
    const auto grid = pose->place(columns, rows, 2, -0.25, 0);
    if (!grid || grid->left != -4 || grid->top != -2) return false;
    Instance object{4, 0, 0, 1, 0};
    object.grid = *grid;
    std::vector<std::uint32_t> pixels(8, 42);
    std::vector<double> depths(8, 100);
    depths[4] = 4;
    render(pixels, depths, bank, {object}, {}, view);
    if (pixels != std::vector<std::uint32_t>{0x090000ff, 0x000800ff, 42, 42, 42, 0x000800ff, 42, 42})
        return false;
    object.flipX = true;
    depths.assign(8, 100);
    pixels.assign(8, 42);
    render(pixels, depths, bank, {object}, {}, view);
    if (pixels != std::vector<std::uint32_t>(8, 42)) return false;
    rows[0] = 2;
    if (project(object, bank.images[0], {}, view)) return false;
    object.grid.rows = nullptr;
    return !project(object, bank.images[0], {}, view);
}

bool splitColumns() {
    // At 1:1 each destination row must read the shifted source texel.
    // Keyed and uncovered pixels both retain the background. Translation to
    // palette entry zero remains opaque, including at a clipped top edge.
    std::array<std::uint8_t,4096> image{};
    std::array<std::uint8_t,256> table{};
    for (int i = 0; i < 256; ++i) table[i] = (i + 1) % 17;
    for (int u = 0; u < 64; ++u)
        for (int v = 0; v < 64; ++v) image[64*u + v] = (3*u + v) % 61;

    for (bool shared : {false,true}) {
        for (int u : {0, 27, 28, 29, 31, 32, 35, 36, 63}) {
            std::vector<vortex::first_person::VerticalSpan> spans;
            appendSplitIndexedColumn64(image.data(), u, {4,8,shared}, {table.data(),{}},
                                       0, 24, 1, 31, 32, spans);
            std::array<int,48> rows;
            if (!sprite_test::readColumn(spans, rows)) return false;
            const int column = u < 32 ? u + 4 : u - 4;
            const bool visible = u <= (shared ? 28 : 27) || u >= 36;
            for (int y = 0; y < 48; ++y) {
                const int v = y + 8;
                int expected = -1;
                if (visible && (v < 24 || v >= 40)) {
                    const auto index = image[64*column + (v < 24 ? v+8 : v-8)];
                    if (index) expected = table[index];
                }
                if (rows[y] != expected) return false;
            }
        }
    }
    return true;
}
bool indexedScene() {
    Bank bank;
    bank.images.resize(2);
    for (auto& image : bank.images) {
        image.texture.width = image.texture.height = 64;
        image.indices.assign(4096, 8);
    }
    bank.images[1].indices[40 * 64 + 31] = 0;
    IndexedProjection view{0, 0, 65536, 0, 12, 8, 1, 2, 131072, 65536};
    const std::vector<IndexedPlacement> objects{{65536,0,0},{131072,0,0},{65536,0,1}};
    std::array<std::uint8_t,256> lut{};
    lut[0] = 33;
    lut[8] = 0;
    const auto style = [&](std::size_t n, int) {
        return n == 0 ? IndexedSpriteStyle{lut.data(), {}} : IndexedSpriteStyle{};
    };
    std::vector<std::uint32_t> wall(12, UINT32_MAX);
    wall[5] = 65536;
    std::vector<IndexedBillboard> prepared;
    prepareIndexedBillboards(view, bank, objects, wall, style, prepared);
    if (prepared.size() != 3 || prepared[0].depth != 131072 || prepared[2].image != 1 ||
        prepared[1].half_size != 2 || prepared[1].first_row != 1 || prepared[1].past_row != 7 ||
        prepared[1].columns.size() != 3 || prepared[1].columns[0].source_x != 31 ||
        prepared[1].source_rows != std::vector<int>{7,15,23,40,48,56}) return false;
    IndexedSpriteSpans spans;
    prepareIndexedSpriteSpans(view, bank, prepared, spans);
    std::array<std::uint32_t,256> palette{};
    palette[0] = 1234;
    palette[8] = 2345;
    std::vector<std::uint32_t> pixels(96, 42);
    vortex::first_person::RenderWorkers workers(1);
    vortex::first_person::SpanBatch scratch;
    if (!composeIndexedSpriteColumns(spans.columns, palette, workers, scratch, 12, 8, pixels) ||
        pixels[4 * 12 + 6] != 1234 || pixels[4 * 12 + 7] != 2345 ||
        pixels[4 * 12 + 5] != 42 || pixels[6] != 42) return false;

    // At 3x the width is 12 physical pixels centered at x=21, with the
    // first sample 1/24 of the way into the image. Top and bottom are 3,21.
    view.scale = 3;
    wall.assign(36, UINT32_MAX);
    prepareIndexedBillboards(view, bank, {{65536,0,0}}, wall, [](auto,auto) {
        return IndexedSpriteStyle{nullptr, 77};
    }, prepared);
    const auto& p = prepared.at(0);
    if (p.logicalCenter != 6 || p.columns.size() != 12 || p.columns[0].screen_x != 15 || p.columns[0].source_x != 2 ||
        p.columns[1].source_x != 8 || p.columns.back().source_x != 61 ||
        p.first_row != 3 || p.past_row != 21 || p.source_rows.front() != 1 ||
        p.source_rows.back() != 62) return false;
    prepareIndexedSpriteSpans(view, bank, prepared, spans);
    palette[77] = 3456;
    pixels.assign(36*24,42);
    if (!composeIndexedSpriteColumns(spans.columns, palette, workers, scratch, 36, 24, pixels) ||
        pixels[5*36+15] != 42 || pixels[6*36+15] != 3456) return false;
    const IndexedSpriteStyle masked{lut.data(),77};
    return !masked.index(0,0,1) && !masked.index(8,0,1);
}
}


int main()
{
    {
        const Image image{{2, 1, {{}, {}}}, 0, 0, {1, 1}};
        Instance object{16, 0, 0, 4, 0, true};
        const Projection p{100, 150, 16, 0};
        const auto original = project(object, image, {}, p);
        if (!original || original->width != 8 || original->left != 42) return 6;
        object.width = 12;
        const auto wide = project(object, image, {}, p);
        if (!wide || wide->width != 12 || wide->height != 4 || wide->left != 38) return 7;
        object.maxProjectedPixels = 6;
        const auto small = project(object, image, {}, p);
        if (!small || small->width != 6 || small->height != 2 || small->left != 44) return 8;
        object.width = -1;
        if (project(object, image, {}, p)) return 9;
        object.x = .5;
        object.width = 1e308;
        object.flipX = false;
        const Projection close{100, 150, 1, 0};
        if (project(object, image, {}, close)) return 10;
        object.maxProjectedPixels = 0;
        if (project(object, image, {}, close)) return 11;
    }
    if (!gridSampling()) return 12;
    if (!splitColumns()) return 5;
    if (!indexedScene()) return 4;

    // Crossing a pixel center changes coverage. Exact right edges are exclusive.
    if (coverageEdge(1.5, 6) != 1 || coverageEdge(1.501, 6) != 2 ||
        coverageEdge(-2.25, 6) != 0 || coverageEdge(9.75, 6) != 6)
        return 1;

    // A clipped, enlarged four-texel sprite retains its original sampling phase.
    constexpr int enlarged[] = {1, 1, 2, 2, 3, 3};
    for (int x = 0; x < 6; ++x)
        if (sourceTexel(x, -1.75, 8, 4) != enlarged[x]) return 2;

    // A reduced eight-texel sprite begins at a fractional destination position.
    return sourceTexel(1, 1.25, 2, 8) == 1 && sourceTexel(2, 1.25, 2, 8) == 5 ? 0 : 3;
}
