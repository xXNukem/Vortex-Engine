#include "test_check.h"

#include <vortex/core/geometry/planar_faces.h>
#include <vortex/core/geometry/planar_subdivision.h>
#include <vortex/core/graphics/cell_light.h>
#include <vortex/core/graphics/indexed_light_grid.h>
#include <vortex/core/graphics/texture.h>
#include <vortex/effects/decal.h>
#include <vortex/render/first_person/planes/plane_regions.h>
#include <vortex/render/first_person/render_workers.h>
#include <vortex/render/first_person/scene_renderer.h>
#include <vortex/render/first_person/walls/wall_catalog.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <vector>

namespace {
using namespace vortex;
using namespace vortex::first_person;
using vortex_test::check;
using Pixels = std::vector<std::uint32_t>;

Texture pattern(int w, int h, std::uint8_t tag) {
    Texture texture{w, h, {}};
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            texture.pixels.push_back({tag, std::uint8_t(x * 17), std::uint8_t(y * 13)});
    return texture;
}

void ownership() {
    // At the outer rows X=1 and Y=1-column/4. A separate island starts at X=4.
    PreparedRayScene empty;
    View view{{}, {9, 9, 1, 0, 1.125, 4, 1}, 2, 4, empty};
    planes::RegionSet set;
    check(set.replace({{{1,-1}, {3,-1}, {3,-0.5}, {2,-0.5}, {2,0.5}, {3,0.5}, {3,1}, {1,1}},
                       {{4,-2}, {5,-2}, {5,2}, {4,2}}}), "concave region");
    auto tile = pattern(4, 4, 10);
    std::vector<planes::RegionMaterials> pairs{
        {{&tile}, {nullptr, {100, 50, 20}}}, {{nullptr, {5, 6, 7}}, {&tile}}};
    const planes::RegionLayer layer{set, pairs};
    SceneStyle style;
    style.planeRepeat = 2;
    style.ceilingColor = 0x121212ff;
    style.floorColor = 0x343434ff;
    RenderBuffers buffers;
    Pixels pixels;
    check(renderWithRegions(view, style, layer, pixels, buffers), "draw islands");
    const std::uint32_t bottom[] = {0x0a221aff, 0x0a220dff, 0x0a220dff, 0x0a2200ff, 0x0a2200ff,
                                    0x0a2227ff, 0x0a2227ff, 0x0a221aff, 0x0a221aff};
    check(std::equal(std::begin(bottom), std::end(bottom), pixels.begin() + 72), "absolute UV phase");
    check(pixels[3] == 0x643214ff && pixels[40] == style.ceilingColor, "solid top or odd horizon");
    check(pixels[3 * 9 + 4] == 0x0a0000ff && pixels[5 * 9 + 4] == 0x050607ff, "second island");
    check(pixels[5 * 9 + 1] == style.floorColor && pixels[3 * 9 + 7] == style.ceilingColor, "outside");

    // Move the closed end to X=1.5. X=2 now intersects only the two arms.
    check(set.replace({{{1,-1}, {3,-1}, {3,-0.5}, {1.5,-0.5}, {1.5,0.5}, {3,0.5}, {3,1}, {1,1}}}),
          "change footprint");
    pairs.resize(1);
    check(renderWithRegions(view, style, layer, pixels, buffers), "concave draw");
    for (int x = 0; x < 9; ++x) {
        const bool arm = x == 2 || x == 3 || x == 5 || x == 6;
        check(pixels[18 + x] == (arm ? 0x643214ff : style.ceilingColor), "concave arm or gap");
    }
    const CellLight light{1, 0, 1, 1, 0, 128, 255};
    view.light = &light;
    check(renderWithRegions(view, style, layer, pixels, buffers) && pixels[4] == 0x32190aff &&
          pixels[2] == 0x643214ff && pixels[6] == 0x32190aff, "solid lighting at half-open edge");
    pairs[0].ceiling = {&tile};
    tile.pixels[2] = {255, 0, 0};
    check(renderWithRegions(view, style, layer, pixels, buffers) && pixels[4] == 0x800000ff &&
          pixels[76] == pixels[4], "shared replacement or floor lighting");

    check(set.replace({}), "empty set");
    pairs.clear();
    check(renderWithRegions(view, style, layer, pixels, buffers), "empty scene");
    for (std::size_t i = 0; i < pixels.size(); ++i)
        check(pixels[i] == (i < 45 ? style.ceilingColor : style.floorColor), "empty layer painted");
}

void splitAndResize() {
    planes::RegionSet whole, split;
    check(whole.replace({{{-4096,-4096}, {4096,-4096}, {4096,4096}, {-4096,4096}}}) &&
          split.replace({{{-4096,-4096}, {4096,-4096}, {4096,0}, {-4096,0}},
                         {{-4096,0}, {4096,0}, {4096,4096}, {-4096,4096}}}), "split rectangle");
    PreparedRayScene scene;
    const CameraPose camera{-3, -1.25, 0.125};
    scene.walls.push_back(prepareRaySurface({7, 9}, {7, 0.6}, {camera.x, camera.y}, 0, 1));
    SceneStyle style;
    style.ceilingColor = 0x112233ff;
    style.floorColor = 0x654321ff;
    const CellLight single{4, 0, 3, 1, 125, 255, 190};
    IndexedLightField field;
    const std::array<std::uint8_t, 4> light{64, 190, 132, 255};
    field.publish({2, 2, 2, 4, -2, -4, 100}, light.data(), std::array<LightEmitter, 0>{});
    RenderWorkers one(1), four(4), automatic;
    RenderBuffers ref, result;
    Pixels global, pixels;
    for (int width : {31, 32, 33, 65, 640, 639}) {
        const int height = width % 2 ? 361 : 360;
        const auto p = standardProjection(width, height, camera.angle, 2, 1.4);
        View view{camera, p.columns, 4, p.planeAndSpriteFocal, scene};
        view.light = &single;
        if (width % 2) view.lightField = &field;
        for (bool fast : {false, true}) {
            PlaneBank tiles{fast ? pattern(128, 128, 11) : pattern(13, 11, 11),
                            fast ? pattern(128, 128, 22) : pattern(17, 9, 22)};
            style.planeRepeat = fast ? 256 : 64;
            style.planes = &tiles;
            check(render(view, style, global, ref), "global reference");
            style.planes = nullptr;
            const planes::RegionMaterials pair{{&tiles.floor}, {&tiles.ceiling}};
            const std::vector<planes::RegionMaterials> both(2, pair), singlePair{pair};
            check(renderWithRegions(view, style, {whole, singlePair}, pixels, result) && global == pixels,
                  "whole polygon changed global samples");
            for (auto* pool : {&one, &four, &automatic}) {
                check(pool->renderWithRegions(view, style, {split, both}, pixels, result) &&
                      global == pixels && result.wallCoverage == ref.wallCoverage, "split or pool seam");
            }
        }
    }
}

void diagonalBoundary() {
    // At -45 degrees projected rows are nearly parallel to the shared edge.
    // The FMA-rounded centers can change sides several times in one row.
    planes::RegionSet set;
    check(set.replace({{{-16,-16}, {16,16}, {-16,16}}, {{-16,-16}, {16,-16}, {16,16}}}),
          "diagonal partition");
    const planes::Surface red{nullptr, {255,0,0}}, blue{nullptr, {0,0,255}};
    const std::vector<planes::RegionMaterials> pairs{{red, red}, {blue, blue}};
    PreparedRayScene empty;
    const double angle = -std::acos(-1.) / 4;
    const auto p = standardProjection(257, 129, angle, 1, 1.5);
    const auto row = planes::projectRow({0, 0, angle}, {257, 129, p.planeAndSpriteFocal, 1, 2}, 128);
    check(row.has_value(), "diagonal reference projection");
    const CameraPose camera{0, row->x - row->y, angle};
    const View view{camera, p.columns, 2, p.planeAndSpriteFocal, empty};
    const auto projected = planes::projectRow(camera, {257, 129, p.planeAndSpriteFocal, 1, 2}, 128);
    check(projected.has_value(), "diagonal projection");
    SceneStyle style;
    style.planeRepeat = 1;
    RenderBuffers buffers;
    Pixels pixels;
    check(renderWithRegions(view, style, {set, pairs}, pixels, buffers), "diagonal row");
    for (int x = 0; x < 257; ++x) {
        const double px = std::fma(x, projected->stepX, projected->x);
        const double py = std::fma(x, projected->stepY, projected->y);
        check(pixels[128 * 257 + x] == (py >= px ? 0xff0000ffu : 0x0000ffffu), "diagonal owner");
    }
}

void roomOpening() {
    // VE-011B scenes A, B and G. At 90 degrees the side edges are exactly
    // |x-639.5| = 3*|y-359.5| in real arithmetic. Check those rounded ties
    // separately from the visible gap, without widening the rectangle.
    constexpr int width = 1280, height = 720;
    PreparedRayScene opaque;
    const auto face = [](Point a, Point b) {
        auto s = prepareRaySurface(a, b, {}, 0, 1);
        return s.facesCamera ? s : prepareRaySurface(b, a, {}, 0, 1);
    };
    opaque.walls = {face({-128,-96}, {-128,96}), face({-128,96}, {128,96}),
                    face({128,-96}, {-128,-96}), face({128,96}, {128,32}), face({128,-32}, {128,-96})};
    const std::vector<PreparedRaySurface> gap{face({128,32}, {128,-32})};
    std::vector<std::uint8_t> mask;
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x) mask.push_back(!(y % 2 && x % 2));
    const MaskedWallLayer grille{gap, [](const void* ctx, std::uint16_t) {
        return static_cast<const std::vector<std::uint8_t>*>(ctx);
    }, &mask};
    const auto wall = pattern(8, 8, 232);
    const WallCatalog catalog{nullptr, &wall};
    const auto p = standardProjection(width, height, 0, 32, std::acos(-1.) / 2);
    const View view{{}, p.columns, 64, p.planeAndSpriteFocal, opaque};
    SceneStyle style;
    catalog.bind(style);
    style.planeRepeat = 64;
    style.floorColor = 0x112233ff;
    style.ceilingColor = 0x223344ff;
    const PlaneBank tiles{pattern(13, 11, 11), pattern(17, 9, 22)};
    planes::RegionSet set;
    check(set.replace({{{-128,-96}, {128,-96}, {128,96}, {-128,96}}}), "room");
    const std::vector<planes::RegionMaterials> pairs{{{&tiles.floor}, {&tiles.ceiling}}};
    const planes::RegionLayer layer{set, pairs};
    RenderWorkers workers(4);
    RenderBuffers ref, result;
    Pixels pixels, serial, global;
    for (int mode = 0; mode < 3; ++mode) {
        if (mode == 0) opaque.walls.push_back(gap.front());
        if (mode == 1) opaque.walls.pop_back();
        if (mode == 2) style.maskedWalls = &grille;
        style.planes = &tiles;
        check(render(view, style, global, ref), "global room");
        style.planes = nullptr;
        check(renderWithRegions(view, style, layer, serial, result) && ref.wallCoverage == result.wallCoverage &&
              ref.depth == result.depth, "regional depth");
        check(workers.renderWithRegions(view, style, layer, pixels, result) && pixels == serial &&
              ref.depth == result.depth && ref.wallDepthColumns == result.wallDepthColumns &&
              ref.wallCoverage == result.wallCoverage, "worker room");
        int exterior = 0;
        for (int y = 0; y < height; ++y) {
            const auto row = planes::projectRow({}, {width, height, p.planeAndSpriteFocal, 32, 64}, y);
            check(row.has_value(), "room projection");
            const int offset = std::abs(2 * y + 1 - height);
            for (int x = 0; x < width; ++x) {
                const auto i = std::size_t(y) * width + x;
                const auto [top, bottom] = ref.wallCoverage[x];
                const bool blocked = (y >= top && y < bottom) ||
                                     (mode == 2 && ref.depth[i] < ref.wallDepthColumns[x]);
                const int side = std::abs(2 * x + 1 - width);
                bool outside = offset < 320 || side > 3 * offset;
                if (side == 3 * offset && offset > 320)
                    outside = std::abs(std::fma(x, row->stepY, row->y)) > 96;
                const auto background = y < height / 2 ? style.ceilingColor : style.floorColor;
                check(pixels[i] == (outside && !blocked ? background : global[i]), "room sample");
                if (!blocked && offset < 320) ++exterior;
            }
        }
        check(exterior == (mode == 0 ? 0 : mode == 1 ? 102400 : 25600), "opening visibility");
    }
}

void facePlanes() {
    PlanarSubdivision graph;
    PlanarFaces faces;
    check(buildPlanarSubdivision({{0,0},{10,0},{10,10},{0,10},{3,3},{7,3},{7,7},{3,7}},
                                 {{0,1},{1,2},{2,3},{3,0},{4,5},{5,6},{6,7},{7,4}}, graph)
          && extractPlanarFaces(graph, faces), "extract nested squares");
    const auto a = faces.sides.at(graph.fragments[0][0].edge).left;
    const auto b = faces.sides.at(graph.fragments[4][0].edge).left;
    planes::RegionSet set;
    check(set.replaceFaces(graph, faces, {a,b}), "publish annulus and island");
    PreparedRayScene scene;
    View view{{0,5,0}, {13,3,1,0,1.3,5,1}, 2,5,scene};
    SceneStyle style;
    style.planeRepeat = 4;
    style.ceilingColor = 0x121212ff;
    style.floorColor = 0x343434ff;
    const auto pair = [](Rgb floor, Rgb ceiling) {
        return planes::RegionMaterials{{nullptr,floor},{nullptr,ceiling}};
    };
    std::vector<planes::RegionMaterials> materials{pair({1,2,3},{4,5,6}),pair({7,8,9},{10,11,12})};
    const planes::RegionLayer layer{set, materials};
    RenderBuffers ref, result;
    Pixels pixels, serial;
    RenderWorkers one(1), four(4), automatic;
    const auto draw = [&] {
        check(renderWithRegions(view, style, layer, serial, ref), "serial face scene");
        for (auto* pool : {&one, &four, &automatic}) {
            check(pool->renderWithRegions(view, style, layer, pixels, result) && pixels == serial &&
                  result.depth == ref.depth && result.wallCoverage == ref.wallCoverage &&
                  result.wallDepthColumns == ref.wallDepthColumns, "face scene worker equivalence");
        }
    };
    // X=5 and Y=11-column on both projected rows. The middle row is the horizon.
    for (int count : {2,1,0}) {
        if (count == 1) check(set.replaceFaces(graph, faces, {a}), "omit island");
        if (!count) check(set.replaceFaces(graph, faces, {}), "omit all");
        materials.resize(std::size_t(count));
        draw();
        for (std::size_t x = 0; x < 13; ++x) {
            const bool hole = x >= 5 && x < 8;
            const bool ground = count && x > 0 && x < 12 && (!hole || count == 2);
            check(pixels[x] == (!ground ? style.ceilingColor : hole ? 0x0a0b0cff : 0x040506ff)
                  && pixels[13+x] == style.ceilingColor &&
                  pixels[26+x] == (!ground ? style.floorColor : hole ? 0x070809ff : 0x010203ff),
                  "independent face colors or background");
        }
    }
    check(set.replaceFaces(graph, faces, {a,b}), "republish");
    materials = {pair({1,2,3},{4,5,6}),pair({7,8,9},{10,11,12})};
    const auto p = standardProjection(321,180,0,1,1.25);
    view.projection = p.columns;
    view.planeAndSpriteFocal = p.planeAndSpriteFocal;
    for (double cameraX : {-2.,1.,3.,5.,12.}) {
        view.camera.x = cameraX;
        draw();
        for (int y = 0; y < 180; ++y) {
            const auto row = planes::projectRow(view.camera, {321,180,p.planeAndSpriteFocal,1,2}, y);
            check(bool(row), "project face reference");
            for (int x = 0; x < 321; ++x) {
                const double u = row->x, v = std::fma(x,row->stepY,row->y);
                const bool outside = u < 0 || u > 10 || v < 0 || v > 10;
                const bool island = u > 3 && u < 7 && v > 3 && v < 7;
                const auto top = outside ? style.ceilingColor : island ? 0x0a0b0cffu : 0x040506ffu;
                const auto bottom = outside ? style.floorColor : island ? 0x070809ffu : 0x010203ffu;
                check(pixels[std::size_t(y) * 321 + std::size_t(x)] == (y < 90 ? top : bottom), "camera vs ownership");
            }
        }
    }
    view.camera.x = 1;
    const CellLight light{4, 0, 3, 1, 125, 255, 190};
    view.light = &light;
    planes::RegionSet whole;
    check(whole.replace({{{0,0},{10,0},{10,10},{0,10}}}), "solid square");
    planes::RegionSet simple;
    check(buildPlanarSubdivision({{0,0},{10,0},{10,10},{0,10}}, {{0,1},{1,2},{2,3},{3,0}}, graph)
          && extractPlanarFaces(graph, faces) && simple.replaceFaces(graph, faces, {1}), "one face");
    for (const auto& tile : {pattern(13,11,27), pattern(128,128,45)}) {
        materials.assign(2, planes::RegionMaterials{{&tile},{&tile}});
        draw();
        const std::vector<planes::RegionMaterials> single{materials[0]};
        check(renderWithRegions(view, style, {simple,single}, pixels, result) && pixels == serial &&
              result.depth == ref.depth && result.wallCoverage == ref.wallCoverage, "one face vs two");
        check(renderWithRegions(view, style, {whole,single}, pixels, result) && pixels == serial &&
              result.wallCoverage == ref.wallCoverage, "texture and lighting phase across inner boundaries");
    }
}

void invalidInputs() {
    PreparedRayScene empty;
    View view{{}, {160, 160, 1, 0, 1, 80, 4}, 8, 80, empty};
    RenderWorkers workers(4);
    SceneStyle style;
    style.planeRepeat = 64;
    planes::RegionSet set;
    check(set.replace({{{0, 0}, {2, 0}, {2, 2}}}), "valid triangle");
    std::vector<planes::RegionMaterials> materials;
    const planes::RegionLayer layer{set, materials};
    RenderBuffers buffers;
    Pixels pixels{42};
    const auto reject = [&] {
        check(!renderWithRegions(view, style, layer, pixels, buffers) &&
              !workers.renderWithRegions(view, style, layer, pixels, buffers) &&
              pixels == Pixels{42} && buffers.wallCoverage.empty(), "regional preflight");
    };
    reject();
    materials.resize(2);
    reject();
    materials.resize(1);
    const PlaneBank bank;
    style.planes = &bank;
    reject();
    style.planes = nullptr;
    const Texture invalid{2, 1, {{}}};
    materials[0].ceiling.texture = &invalid;
    reject();
    materials[0] = {};
    const double nan = std::numeric_limits<double>::quiet_NaN();
    for (double period : {0., -1., nan, std::numeric_limits<double>::infinity()}) {
        style.planeRepeat = period;
        reject();
    }
    style.planeRepeat = 64;
    const auto original = view.projection;
    view.projection.width = 0;
    reject();
    view.projection = original;
    view.projection.focal = nan;
    reject();
    view.projection = original;
    view.projection.eyeHeight = view.wallHeight;
    reject();
    view.projection = original;
    view.camera.angle = nan;
    reject();
    view.camera = {};
    style.layerCount = 1;
    reject();
    style.layerCount = 0;
    std::vector<effects::Decal> marks(1);
    const decals::Material ink;
    style.decals = &marks;
    style.decalMaterials = &ink;
    style.decalMaterialCount = 1;
    marks[0].width = marks[0].height = 1;
    for (auto side : {effects::Surface::Floor, effects::Surface::Ceiling}) {
        marks[0].surface = side;
        marks[0].point = {8, 0, side == effects::Surface::Floor ? 0. : 8.};
        reject();
    }
    marks[0].visible = false;
    view.camera.x = 0x1p250;
    check(!workers.renderWithRegions(view, style, layer, pixels, buffers), "out-of-range row");
    view.camera.x = 0;
    check(workers.renderWithRegions(view, style, layer, pixels, buffers), "retry after row failure");
}
} // namespace

void checkRegionalScenes() {
    ownership();
    splitAndResize();
    diagonalBoundary();
    roomOpening();
    invalidInputs();
    facePlanes();
}
