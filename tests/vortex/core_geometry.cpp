#include <vortex/core/geometry/circle_sweep.h>
#include <vortex/core/geometry/segment.h>
#include <vortex/core/graphics/texture.h>
#include <vortex/render/first_person/walls/wall_raster.h>
#include <vortex/render/first_person/sprites/sprite_renderer.h>
#include <vortex/render/first_person/planes/horizontal_span.h>

#include <cstdint>
#include <vector>

using namespace vortex;
bool checkPlaneRegions();
bool checkSubdivision();
bool checkPlanarFaces();
static_assert(closestSegmentFraction({0,0}, {2,0}, {1,1}) == .5);
static_assert(closestSegmentPoint({2,3}, {2,3}, {8,9}).y == 3);
static_assert(closestSegmentPoint({2,3}, {4,3}, {8,9}).x == 4);

int main()
{
    unsigned visits = 0;
    const auto match = [&](Point p) {
        ++visits;
        return p.x <= 4 && p.y >= 1;
    };
    if (firstSegmentSample({6, -1}, {2, 3}, 0, match) || visits) return 7;
    if (firstSegmentSample({6, -1}, {2, 3}, 6, match) != 3 || visits != 3) return 8;
    if (firstSegmentSample({6, -1}, {4, 1}, 5, match) != 5 || visits != 8) return 9;
    if (firstSegmentSample({4, 1}, {8, 1}, 1, match) || visits != 9) return 10;
    const auto ray = [](Point a, Point b) {
        return raySegmentDistance(a, b, {0,0}, {1,0}, 3);
    };
    if (ray({2,0},{2,0}) != 2 || ray({2,1},{2,1}) || ray({0,1},{2,1}) ||
        ray({-1,0},{2,0}) != 0 || ray({3,0},{4,0}) != 3 || ray({4,0},{5,0}) ||
        ray({0,0},{0,1}) != 0 || ray({3,-1},{3,0}) != 3) return 6;
    const auto side = sweepCircleSegment({0,0}, {4,0}, 1, {3,-2}, {3,2});
    const auto end = sweepCircleSegment({0,0}, {4,0}, 1, {3,0}, {3,0});
    if (!side || side->time != .5 || side->normal.x != -1) return 1;
    if (!end || end->time != .5 || end->normal.x != -1) return 2;
    if (sweepCircleSegment({0,0}, {-4,0}, 1, {3,-2}, {3,2})) return 3;
    Texture target{2,2,std::vector<Rgb>(4)}, source{1,1,{{1,2,3}}};
    if (!copyTextureRegion(target, 1, 1, source) || target.pixels[3].b != 3) return 4;
    if (copyTextureRegion(target, 2, 1, source) || target.pixels[2].b != 0) return 5;
    if (rgbaPixel({255,170,54},distanceShade(420))!=rgbaPixel({178,119,37})) return 70;
    if (distanceShade(700) != 0.2 + 0.8 / 2 || distanceShade(100, {0.5,100}) != .75) return 7;
    const sprites::Image image{{1,1,{{255,255,255}}},0,0,{1}};
    sprites::Instance sprite{1,0,0,100,0};
    sprite.maxProjectedPixels = 2;
    sprites::Projection projection{320,300,100,0};
    const auto normal = sprites::project(sprite,image,{},projection);
    projection.referenceHeight = 300;
    const auto alternate = sprites::project(sprite,image,{},projection);
    if (!normal || !alternate || normal->height != 4 || alternate->height != 2) return 8;
    std::uint32_t row[4]{};
    first_person::composeHorizontalSpan(row, 1, 4, {-65536,0,65536,0},
        [](int x) { return x != 2; }, [](int, int u, int) { return u + 2; });
    if (row[0] || row[1] != 1 || row[2] || row[3] != 3) return 9;
    if (!checkPlaneRegions()) return 10;
    if (!checkSubdivision()) return 11;
    return checkPlanarFaces() ? 0 : 12;
}
