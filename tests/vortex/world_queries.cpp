#include <vortex/world/level_validation.h>
#include <vortex/world/viewpoint.h>

#include "test_check.h"

#include <cmath>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {
namespace w = vortex::world;
using vortex_test::check;
using vortex_test::reject;

struct Fixture final : w::LevelSource {
    w::Level value;
    std::size_t count() const override { return 1; }
    w::Level read(w::Id) const override { return value; }
};

void publication() {
    Fixture source;
    auto& level = source.value;
    const auto image = level.addMaterial("Blue", {1, 1, {{20, 40, 80}}});
    auto& grid = level.grid;
    grid.width = 2;
    grid.height = 1;
    grid.spacing = 4;
    grid.origin = {-4, 3};
    grid.cells.resize(2);
    grid.cells[1].shape = vortex::CellShape::northEast;
    grid.cells[1].walls[0] = grid.cells[1].walls[4] = image;
    grid.channels.push_back({"state", {1, 2}});
    const auto prior = w::inspect(source, 0);
    check(prior.grid.at(1, 0)->walls[0] == 0 && !prior.grid.at(0, 1), "cell indexing");
    std::size_t n = 0;
    w::visitBoundaries(prior, [&](const w::Boundary& edge, w::Id cell) {
        check(cell == 1, "wrong cell");
        if (!n) check(edge.front == image && edge.line.a.x == 4 && edge.line.a.y == 3, "world transform");
        if (n == 2) check(edge.front == image, "diagonal material");
        ++n;
    });
    check(n == 3, "triangle");
    reject<std::out_of_range>([&] { w::inspect(source, 1); });
    grid.channels[0].samples.clear();
    reject([&] { w::inspect(source, 0); });
    grid.channels.clear();
    grid.secondaryHeights = vortex::VerticalRange{1,1.25};
    grid.cells[1].secondary = {image, image, image, image};
    grid.cells[1].secondaryMask = 2;
    n = 0;
    w::visitSecondaryFaces(w::inspect(source,0).grid, [&](vortex::Segment s, w::Id id, w::Id cell) {
        check(cell == 1 && id == image && s.a.x == 0 && s.a.y == 3 && s.b.y == 7, "band side");
        ++n;
    });
    check(n == 1, "hidden sides");
    grid.secondaryHeights->ceiling = 0;
    reject([&] { w::inspect(source, 0); });
    grid.secondaryHeights.reset();
    level.dynamics.push_back({"Lift"});
    level.dynamics.back().fragments.push_back(1);
    reject([&] { w::inspect(source, 0); });
    level.dynamics.clear();
    level.images[0].opacity = {1, 1};
    reject([&] { w::validate(level); });
    level.images.clear();
    reject([&] { w::validate(level); });
    level.materials[0].image = w::none;
    level.dynamics.push_back({"Gate", {}, .5, 7});
    reject([&] { w::validate(level); });
    level.dynamics.clear();
    grid.cells[1].space.floor = 4;
    reject([&] { w::validate(level); });
    grid.cells[1].space.floor = w::none;
    grid.spacing = std::numeric_limits<double>::max();
    reject([&] { w::validate(level); });
    grid.spacing = 4;
    auto& area = level.regions.emplace_back();
    area.routes.push_back({1, {}, {}});
    reject([&] { w::validate(level); });
    area.routes.clear();
    auto& polygon = area.polygons.emplace_back();
    polygon.routes.push_back({1, {}, {}});
    reject([&] { w::validate(level); });
    polygon.routes.clear();
    w::validate(level);
    level.properties.push_back({"height", std::numeric_limits<double>::infinity()});
    reject([&] { w::validate(level); });
    check(prior.images[0].rgb.pixels[0].b == 80, "lost previous publication");
}

void geometry() {
    using vortex::CellShape;
    using vortex::containsCellSample;
    check(containsCellSample(CellShape::northEast, 7, 2, 8) &&
          !containsCellSample(CellShape::northEast, 3, 3, 8) &&
          !containsCellSample(CellShape::southEast, 4, 3, 8) &&
          containsCellSample(CellShape::northWest, 1, 2, 8) &&
          containsCellSample(CellShape::southWest, 0, 1, 8), "quantized edges");
    struct Polygon { std::vector<vortex::Point> vertices; };
    struct Region { std::vector<Polygon> polygons; };
    Region region;
    region.polygons.push_back({{{0, 0}, {8, 0}, {8, 8}, {0, 8}}});
    const std::vector<Region> regions{region};
    const std::vector<vortex::Segment> obstacles{{{4, 0}, {4, 8}}};
    const auto at = [](const Region&, const Polygon& p, std::size_t i) { return p.vertices[i]; };
    const auto result = w::interiorViewpoint(regions, at, obstacles, 4, 1., 1e-7, 1e-6);
    check(result && result->point.x == 2 && result->point.y == 2 && result->clearance == 2, "first tie");
    check(!w::interiorViewpoint(regions, at, obstacles, 4, 2., 1e-7, 1e-6), "strict minimum");
    const auto angle = w::longestSightline(4, [](vortex::Point p) { return p.y; });
    check(std::abs(angle - vortex::math::pi / 2) < 1e-10, "heading");
}
}

int main() {
    publication();
    geometry();
}
