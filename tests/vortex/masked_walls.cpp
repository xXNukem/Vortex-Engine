#include "test_check.h"

#include <vortex/core/geometry/planar_faces.h>
#include <vortex/core/geometry/planar_subdivision.h>
#include <vortex/core/graphics/texture_bank.h>
#include <vortex/render/first_person/planes/plane_regions.h>
#include <vortex/render/first_person/postprocess/fisheye_effect.h>
#include <vortex/render/first_person/render_workers.h>
#include <vortex/render/first_person/walls/wall_catalog.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

int main() {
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
