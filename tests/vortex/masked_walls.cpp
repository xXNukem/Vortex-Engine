#include "test_check.h"

#include <vortex/core/geometry/planar_faces.h>
#include <vortex/core/geometry/planar_subdivision.h>
#include <vortex/core/graphics/texture.h>
#include <vortex/core/graphics/texture_bank.h>
#include <vortex/render/first_person/planes/plane_regions.h>
#include <vortex/render/first_person/postprocess/fisheye_effect.h>
#include <vortex/render/first_person/render_workers.h>
#include <vortex/render/first_person/scene_renderer.h>
#include <vortex/render/first_person/walls/paired_strip.h>
#include <vortex/render/first_person/walls/wall_catalog.h>
#include <vortex/render/first_person/walls/wall_raster.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace {
void openingMargins() {
    using vortex::first_person::WallRows;
    const auto verify = [](int screen, int rows, double eye, int top, int end) {
        WallRows policy{WallRows::Opening};
        policy.centerUnclippedFrom = 1;
        policy.start = policy.finish = 8;
        const double depth = 16384. / (rows + .25);
        const auto p = vortex::projectPairedWall(256, screen, 128, eye, 128, depth, .5, policy);
        vortex_test::check(p.unclippedTop == top && p.unclippedBottom == end &&
                           p.top == std::clamp(top, 0, screen) && p.bottom == std::clamp(end, 0, screen) &&
                           p.depth == depth && !p.centerOut, "opening margins and signed displacement");
    };
    verify(81, 0, 64, 40, 40);
    verify(81, 40, 64, 20, 61);
    verify(80, 41, 64, 19, 61);
    verify(80, 41, 192, 60, 102);
    verify(80, 39, -64, -19, 21);
    verify(80, 122, 132, 43, 165);
    verify(80, 197, 24, -121, 77);
}

void fixedOrigin() {
    using vortex::first_person::WallRows;
    using vortex_test::check;
    for (auto mode : {WallRows::Paired, WallRows::Centered}) {
        const auto verify = [&](int rows, int shift, int threshold, double top, double bottom) {
            WallRows policy{mode};
            policy.centerUnclippedFrom = threshold;
            // Each integral eye offset produces the requested floor at this height.
            const double eye = 64 + (shift + .25) * 128 / rows;
            const double depth = 16384. / (rows + .25);
            const auto p = vortex::projectPairedWall(256, 80, 128, eye, 128, depth, .5, policy);
            check(p.unclippedTop == top && p.unclippedBottom == bottom &&
                  p.depth == depth && !p.centerOut, "unclipped paired origin");
        };
        verify(74, 1, 76, 4, 78);
        verify(75, -1, 76, 2, 76);
        verify(76, 2, 0, 4, 80);
        verify(76, -2, -1, 0, 76);
        verify(76, 2, 76, 2, 78);
        verify(76, -2, 76, 2, 78);
        verify(76, 3, 76, 5.5, 81.5);
        verify(76, -3, 76, -.5, 75.5);
        verify(77, 2, 76, 2, 78);
        verify(77, 2, 77, 4, 80);
        verify(78, -1, 76, 1, 79);
        verify(79, 1, 76, 1, 79);
        verify(78, -2, 76, -.5, 77.5);
        verify(79, 2, 76, 3.5, 81.5);
        verify(80, 1, 76, 1.5, 81.5);
        verify(81, 0, 76, .5, 80.5);
    }
}

// Independent incremental reference. Each side starts on its inner row,
// advances by the source height and carries only for a negative remainder.
void centeredRows() {
    using namespace vortex;
    using namespace vortex::first_person;
    using vortex_test::check;
    PreparedRayScene opaque;
    View view{{}, {256, 80, 1, 0, 1, 128, 64}, 128, 128, opaque};
    view.wallRows = [](const void*, const RayHit&) { return WallRows{WallRows::Centered}; };
    for (const int rows : {64, 74}) {
        Texture texture{1, rows, {}};
        for (int i = 0; i < rows; ++i)
            texture.pixels.push_back({std::uint8_t(i), 0, 0});
        std::vector<std::uint32_t> pixels(80);
        for (const int height : {81, 82, 84, 85, 102, 104, 126, 128, 129, 160, 511}) {
            const double depth = 16384. / (height + .25);
            const auto p = view.project({depth, 0, .5});
            check(p.centerOut && p.top == 0 && p.bottom == 80 && p.depth == depth &&
                  p.unclippedBottom - p.unclippedTop == height, "centered row projection");
            rasterizeWallColumn(pixels, 1, 80, 0, depth, p, &texture, 0, {}, nullptr, {1, 1});
            int error = height, step = 0;
            for (int k = 0; k < 40; ++k) {
                for (const int y : {39 - k, 40 + k}) {
                    const int expected = y < 40 ? rows / 2 - 1 - step : rows / 2 + step;
                    check(projectedTextureRow(y, p, rows) == expected &&
                          pixels[y] == rgbaPixel(texture.pixels[expected]), "centered row or color");
                    check(projectedTextureRow(y, p, 3) == wallTextureRow(y, p.unclippedTop, height, 3),
                          "odd texture fallback");
                }
                error -= rows;
                if (error < 0) {
                    ++step;
                    error += height;
                }
            }
        }
    }
    const auto fallback = [](int h, double eye, int shift, int rows) {
        const auto project = [&](WallRows::Mode mode) {
            return projectPairedWall(256, h, 128, eye, 128, 16384. / (rows + .25), .5,
                                     {mode, {}, 0, 0, shift, shift});
        };
        const auto a = project(WallRows::Centered);
        const auto b = project(WallRows::Paired);
        check(!a.centerOut && !b.centerOut && a.unclippedTop == b.unclippedTop &&
              a.unclippedBottom == b.unclippedBottom, "centered projection fallback");
    };
    fallback(80, 64, 0, 80);
    fallback(80, 64, 0, 35);
    fallback(81, 64, 0, 131);
    fallback(80, 63, 0, 111);
    fallback(80, 64, 1, 100);
}
}

int main() {
    centeredRows();
    openingMargins();
    fixedOrigin();
    using namespace vortex;
    using namespace vortex::first_person;
    using vortex_test::check;

    // Looking along +X. The first face fills the view, the second is half
    // as tall. Their masks alternate rows and columns respectively.
    TextureBank bank;
    bank.textures = {{1, 4, std::vector<Rgb>(4, {255, 0, 0})},
                     {2, 1, std::vector<Rgb>(2, {0, 255, 0})}, {1, 1, {{0, 0, 255}}}};
    using Masks = std::array<std::vector<std::uint8_t>, 2>;
    Masks masks{{{1, 0, 0, 1}, {0, 2}}};
    const auto face = [](double x, std::uint16_t id) {
        return prepareRaySurface({x, x}, {x, -x}, {0, 0}, id, 1);
    };
    PreparedRayScene opaque;
    opaque.walls.push_back(face(16, 2));
    std::vector<PreparedRaySurface> surfaces{face(8, 1), face(4, 0)};
    const MaskedWallLayer layer{surfaces, [](const void* ctx, std::uint16_t id) {
        return &static_cast<const Masks*>(ctx)->at(id);
    }, &masks};
    View view{{}, {160, 160, 1, 0, 1, 80, 4}, 8, 80, opaque};
    {
        View columns{{}, {256, 80, 1, 0, 1, 128, 64}, 128, 128, opaque};
        columns.wallRows = [](const void*, const RayHit& hit) {
            return WallRows{hit.type == 0 ? WallRows::Paired : WallRows::Continuous};
        };
        const auto plain = columns.project({417, 1});
        check(plain.top < 20.5 && plain.bottom > 59.5, "continuous odd strip");
        const auto bad = columns.project({417, 0, std::numeric_limits<double>::quiet_NaN()});
        check(bad.top == plain.top && bad.bottom == plain.bottom, "invalid fraction fallback");
        const auto verify = [&](double eye, double depth, double top, double bottom) {
            columns.projection.eyeHeight = eye;
            const auto v = columns.project({depth, 0});
            check(v.depth == depth && v.unclippedTop == top && v.unclippedBottom == bottom &&
                      v.top == std::max(0., top) && v.bottom == std::min(80., bottom),
                  "paired strip coverage");
        };
        verify(64, 417, 21, 59);
        verify(84, 417, 27, 65);
        verify(44, 417, 14, 52);
        verify(64, 211, 2, 78);
        verify(64, 9000, 40, 40);
        verify(64, 128, -23.5, 104.5);
        verify(96, 256, 24.5, 88.5);
        // Right-clipped side, pairs 74..127. Pair 100 uses integer height
        // 278 and a centre offset of +8 even with constant endpoint values.
        columns.wallRows = [](const void*, const RayHit&) {
            return WallRows{WallRows::Paired, {8448, 54016, 8448, -11520}, 0, 65536, 64, 64};
        };
        columns.projection.eyeHeight = -64;
        const auto clipped = columns.project({58.2621, 0, (211 - 58.2621) / 256});
        check(clipped.unclippedTop == -90.5 && clipped.unclippedBottom == 187.5,
              "paired height and signed pre-advance");
        check(wallTextureRow(25, 24.5, 64, 128) == 2, "clipped leading edge");
    }
    view.wallAttenuation.ambient = 1;
    SceneStyle style;
    WallCatalog catalog{&bank};
    catalog.bind(style);
    style.maskedWalls = &layer;
    style.floorColor = style.ceilingColor = 0x333333ff;
    RenderBuffers buffers, reference;
    RenderWorkers workers(4);
    std::vector<std::uint32_t> pixels, serial;
    const auto draw = [&] {
        check(render(view, style, serial, reference), "serial draw");
        check(workers.render(view, style, pixels, buffers), "worker draw");
        check(serial == pixels && reference.depth == buffers.depth, "worker mismatch");
    };
    draw();
    for (int y = 0; y < 160; ++y) {
        for (int x = 0; x < 160; ++x) {
            const bool near = y < 40 || y >= 120;
            const bool middle = !near && x >= 80;
            const bool rear = y >= 60 && y < 100;
            const auto i = std::size_t(y) * 160 + x;
            const auto color = near ? 0xff0000ffu : middle ? 0x00ff00ffu : rear ? 0x0000ffffu : 0x333333ffu;
            check(pixels[i] == color, "cutout color");
            check(buffers.depth[i] == (near ? 4 : middle ? 8 : 16), "cutout depth");
            check(buffers.wallDepthColumns[x] == 16, "opaque column limit");
        }
    }
    const auto initial = pixels;
    {
        // At depth 16 an elevation of two raises the rear by ten rows.
        // At depth 4 lowering the cutout by two moves its first run to [40,80).
        const double rise = 2;
        view.wallBaseContext = &rise;
        view.wallBase = [](const void* ctx, const RayHit& hit) {
            const double amount = *static_cast<const double*>(ctx);
            if (hit.type == 0) return -amount;
            return hit.type == 2 ? amount : 0.;
        };
        draw();
        check(pixels[20 * 160] == style.ceilingColor && pixels[60 * 160] == 0xff0000ffu,
              "masked elevation");
        check(pixels[89 * 160] == 0x0000ffffu && pixels[90 * 160] == style.floorColor,
              "opaque elevation");
        view.wallBase = nullptr;
        view.wallBaseContext = nullptr;
        draw();
        check(pixels == initial, "restored default elevation");
    }
    {
        planes::RegionSet footprint;
        check(footprint.replace({{{0,-16}, {12,-16}, {12,16}, {0,16}}}), "prepare planes");
        const std::vector<planes::RegionMaterials> materials{
            {{nullptr, {1,2,3}}, {nullptr, {4,5,6}}}};
        const planes::RegionLayer planesLayer{footprint, materials};
        auto regional = style;
        regional.planeRepeat = 64;
        const auto frame = [&] {
            check(renderWithRegions(view, regional, planesLayer, serial, reference), "regional serial");
            check(workers.renderWithRegions(view, regional, planesLayer, pixels, buffers), "regional pool");
            check(serial == pixels && reference.depth == buffers.depth, "regional cutout mismatch");
        };
        frame();
        for (int y = 0; y < 160; ++y) {
            for (int x = 0; x < 160; ++x) {
                const auto i = std::size_t(y) * 160 + x;
                auto expected = initial[i];
                if (x < 80 && y >= 40 && y < 53) expected = 0x040506ff;
                if (x < 80 && y >= 107 && y < 120) expected = 0x010203ff;
                check(pixels[i] == expected, "plane through two cutouts");
                if (x < 80 && y >= 40 && y < 120) check(buffers.depth[i] == 16, "plane wrote depth");
            }
        }
        const auto unmarked = pixels;
        const auto wallDepth = buffers.depth;
        const auto coverage = buffers.wallCoverage;
        PlanarSubdivision graph;
        PlanarFaces faces;
        check(buildPlanarSubdivision({{0,-16},{12,-16},{12,16},{0,16},{8,-12},{11,-12},{11,12},{8,12}},
                                     {{0,1},{1,2},{2,3},{3,0},{4,5},{5,6},{6,7},{7,4}}, graph)
              && extractPlanarFaces(graph, faces), "masked face geometry");
        const auto surrounding = faces.sides.at(graph.fragments[0][0].edge).left;
        check(footprint.replaceFaces(graph, faces, {surrounding}), "masked annulus");
        frame();
        for (int y = 0; y < 160; ++y) {
            for (int x = 0; x < 160; ++x) {
                // In the left opening, 8 < 320 / |y - 79.5| < 11 is the omitted face.
                const bool gap = x < 80 && ((y >= 40 && y <= 50) || (y >= 109 && y <= 119));
                const auto i = std::size_t(y) * 160 + std::size_t(x);
                check(pixels[i] == (gap ? style.floorColor : unmarked[i]), "masked omitted face");
            }
        }
        check(buffers.depth == wallDepth && buffers.wallCoverage == coverage, "hole changed depth");
        const auto annulus = pixels;
        std::vector<effects::Decal> marks(1);
        marks[0].surface = effects::Surface::Wall;
        marks[0].point = {16, 8, 4};
        marks[0].normal = {-1, 0, 0};
        marks[0].width = marks[0].height = 6;
        const decals::Material ink;
        regional.decals = &marks;
        regional.decalMaterials = &ink;
        regional.decalMaterialCount = 1;
        frame();
        check(pixels != annulus, "wall decal missing");
        sprites::Bank images;
        images.images.push_back({{2, 2, std::vector<Rgb>(4, {200, 200, 200})}, 1, 1, {1, 1, 1, 1}});
        std::vector<sprites::Instance> objects{{6, 1.5, 4, 8, 0}};
        const SpriteLayer spriteLayer{&images, &objects};
        regional.layers = &spriteLayer;
        regional.layerCount = 1;
        frame();
        check(pixels[30 * 160 + 60] == 0xff0000ff && buffers.depth[30 * 160 + 60] == 4,
              "near mask failed to occlude sprite");
        check(pixels[80 * 160 + 60] == 0xc8c8c8ff && buffers.depth[80 * 160 + 60] == 6 &&
              buffers.depth[80 * 160 + 90] == 6, "sprite through hole or in front of second mask");
        objects.push_back({2, 0, 4, 1, 0});
        frame();
        check(pixels[80 * 160 + 80] == 0xc8c8c8ff && buffers.depth[80 * 160 + 80] == 2,
              "sprite ahead of both masks");
        auto warped = pixels;
        FisheyeEffect fisheye{{1, 0.4}};
        check(fisheye.apply(warped, 160, 160) && warped != pixels, "warp control");
        regional.fisheye = &fisheye;
        frame();
        check(pixels == warped, "regional postprocess order");
        const planes::RegionSet empty;
        const std::vector<planes::RegionMaterials> noMaterials;
        check(render(view, regional, serial, reference) &&
              workers.renderWithRegions(view, regional, {empty, noMaterials}, pixels, buffers) &&
              serial == pixels && reference.depth == buffers.depth, "empty layer changed composition");
    }
    {
        auto portal = layer;
        portal.outsideOpening = true;
        style.maskedWalls = &portal;
        // The near opening fills the screen. The x=8 opening spans [40,120).
        draw();
        check(pixels[39 * 160 + 150] == 0x00ff00ffu && pixels[40 * 160 + 150] == style.ceilingColor &&
              pixels[119 * 160 + 150] == style.floorColor && pixels[120 * 160 + 150] == 0x00ff00ffu &&
              pixels[70 * 160 + 150] == 0x0000ffffu, "outside opening coverage");
        const std::vector<VerticalBand> bands{{face(5, 0), 3., 5., false}};
        portal.bands = &bands;
        // VE-016 bands require a regional scene. The inverse mask must
        // never bypass that constraint or consume a band's height interval.
        check(!render(view, style, serial, reference) && !workers.render(view, style, pixels, buffers),
              "mixed non-regional band layer accepted");
        portal.bands = nullptr;
        const auto saved = surfaces;
        for (const double offset : {-24., 24.}) {
            view.wallBaseContext = &offset;
            view.wallBase = [](const void* ctx, const RayHit& hit) {
                return hit.type == 1 ? *static_cast<const double*>(ctx) : 0.;
            };
            draw();
            check(pixels[70 * 160 + 150] == 0x00ff00ffu, "offscreen opening");
        }
        view.wallBase = nullptr;
        view.wallBaseContext = nullptr;
        surfaces = {face(1000, 1)};
        const auto rear = opaque.walls;
        opaque.walls.clear();
        draw();
        check(pixels[79 * 160 + 150] == 0x00ff00ffu && pixels[80 * 160 + 150] == 0x00ff00ffu,
              "subpixel opening");
        opaque.walls = rear;
        surfaces = saved;
        style.maskedWalls = &layer;
    }
    std::reverse(surfaces.begin(), surfaces.end());
    draw();
    check(initial == pixels, "input order affected visibility");
    masks[0].pop_back();
    check(!workers.render(view, style, pixels, buffers), "short mask accepted");
    masks[0].push_back(255);
    draw();
    check(initial == pixels, "retry changed output");

    // For an asymmetric diagonal, the opaque and all-covered routes must
    // sample identical texels. A nearer opaque control clips both.
    surfaces = {prepareRaySurface({3, 5}, {11, -9}, {}, 0, 1)};
    bank.textures[0].pixels = {{}, {11, 12, 13}, {20, 40, 60}, {200, 201, 202}};
    masks[0].assign(4, 1);
    opaque.walls = {prepareRaySurface({2, 2}, {2, 1}, {}, 2, 1)};
    view.wallAttenuation = {};
    draw();
    const auto diagonal = pixels;
    style.maskedWalls = nullptr;
    opaque.walls.push_back(surfaces.front());
    check(workers.render(view, style, pixels, buffers) && diagonal == pixels, "diagonal UV or shading");
    opaque.walls.clear();
    style.maskedWalls = &layer;
    masks[0].assign(4, 0);
    draw();
    check(std::all_of(pixels.begin(), pixels.end(), [&](auto c) { return c == style.floorColor; }),
          "empty mask wrote color");
    check(std::all_of(buffers.depth.begin(), buffers.depth.end(), [](double d) { return std::isinf(d); }),
          "empty mask wrote depth");
}
