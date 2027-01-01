#include <vortex/effects/grid_ray.h>

#include <cmath>
#include <stdexcept>

namespace {
void require(bool ok) {
    if (!ok) throw std::runtime_error("Unexpected finite grid intersection");
}
}

int main() {
    using namespace vortex;
    using namespace effects;
    const RayGridBounds grid{{0, 0}, 4, 4, 10};
    const auto world = [](int x, int y) {
        return VerticalRange{0, x == 1 ? 4. : 10., x == 2 && y == 0};
    };
    GridCast cast(grid, {5, 5, 3}, {40, 5, 3}, world, 2);
    require(cast.hit() && cast.hit()->id == 2 && cast.hit()->distance == 15 && cast.hit()->normal.x == -1);
    cast.cylinder(11, {21, 5}, 1, 1, 5, 2);
    require(cast.hit()->surface == GridSurface::wall);
    cast.cylinder(17, {10, 5}, 1, 1, 5, 1);
    cast.cylinder(21, {12, 5}, 2, 1, 5, 2);
    cast.cylinder(22, {12, 5}, 2, 1, 5, 2);
    require(cast.hit()->surface == GridSurface::actor && cast.hit()->id == 21 && cast.hit()->distance == 5);
    GridCast high(grid, {5, 5, 6}, {40, 5, 6}, world);
    require(high.hit() && high.hit()->id == 1 && high.hit()->distance == 5);
    GridCast down(grid, {5, 5, 7}, {5, 5, 0}, world);
    require(down.hit() && down.hit()->surface == GridSurface::floor && down.hit()->distance == 7);
    down.cylinder(42, {5, 5}, 1, 0, 4);
    require(down.hit()->normal.z == 1 && down.hit()->id == 42 && down.hit()->distance == 3);
    GridCast rising(grid, {2, 5, 2}, {9, 5, 16}, world);
    require(rising.hit() && rising.hit()->surface == GridSurface::ceiling && rising.hit()->normal.z == -1 &&
            std::abs(rising.hit()->point.x - 6) < 1e-8);
    GridCast corner(grid, {15, 5, 1}, {25, 15, 1}, world);
    require(corner.hit() && corner.hit()->id == 2 && corner.hit()->normal.x == -1);
    GridCast shortRay(grid, {5, 5, 3}, {6, 5, 3}, world);
    shortRay.cylinder(0, {9, 5}, 2, 1, 4);
    require(!shortRay.hit());
    shortRay.cylinder(0, {5, 5}, 2, 1, 4);
    require(shortRay.hit() && shortRay.hit()->distance == 0);
}
