#include "vortex/render/first_person/render_workers.h"
#include "vortex/render/first_person/raycast/raycast_geometry.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <initializer_list>
#include <stdexcept>
#include <vector>

using namespace vortex;
namespace {
void require(bool ok) {
    if (!ok) throw std::runtime_error("Unexpected grid traversal");
}
bool same(const RayCellInterval& a, const RayCellInterval& b) {
    return a.x == b.x && a.y == b.y && a.enter == b.enter && a.leave == b.leave &&
           a.entryFaces == b.entryFaces && a.exitFaces == b.exitFaces;
}
constexpr RayGridBounds grid{{-2, 1}, 3, 2, 2};
void check(GridRay ray, std::initializer_list<RayCellInterval> expected) {
    GridRayTraversal cursor(grid, ray.origin, ray.direction);
    RayCellInterval cell;
    for (const auto& wanted : expected) require(cursor.next(cell) && same(cell, wanted));
    require(!cursor.next(cell) && !cursor.next(cell));
}
}

int main() {
    check({{-4, 2}, {2, 0}}, {{0,0,1,2,gridMinX,gridMaxX}, {1,0,2,3,gridMinX,gridMaxX},
                                {2,0,3,4,gridMinX,gridMaxX}});
    check({{2, 3}, {-2, 0}}, {{1,1,0,1,gridMaxX,gridMinX}, {0,1,1,2,gridMaxX,gridMinX}});
    check({{0, 5}, {0, -4}}, {{1,1,0,.5,gridMaxY,gridMinY}, {1,0,.5,1,gridMaxY,gridMinY}});
    check({{-3, 0}, {1, 1}}, {{0,0,1,3,gridMinX|gridMinY,gridMaxX|gridMaxY},
                                {1,1,3,5,gridMinX|gridMinY,gridMaxX|gridMaxY}});
    check({{0, 3}, {-1,-1}}, {{0,0,0,2,gridMaxX|gridMaxY,gridMinX|gridMinY}});
    check({{1, 2}, {0, 1}}, {{1,0,0,1,0,gridMaxY}, {1,1,1,3,gridMinY,gridMaxY}});
    check({{4, 2}, {0,1}}, {});
    check({{-2, 2}, {-1,0}}, {});
    check({{-3, 2}, {1,-1}}, {});
    check({{2, 2}, {0,0}}, {});

    const GridRay ray{{-1,2},{2,0}};
    GridRayTraversal cursor(grid, ray.origin, ray.direction);
    RayCellInterval cell;
    require(cursor.next(cell) && cursor.next(cell) && cell.x == 1);
    for (const double x : {.5, 1.5}) {
        auto surface = prepareRaySurface({x,1}, {x,3}, ray.origin, 1, 1);
        auto hit = intersectPreparedRay(surface, ray.direction);
        require(hit && hit->distance == (x+1)/2 && hit->position == .5 &&
                cell.enter < hit->distance && hit->distance < cell.leave);
    }
    // Stop this ray inside cell 1. Independent rays may run to completion.
    std::array<GridRay,256> rays;
    using Results = std::array<std::vector<RayCellInterval>,256>;
    Results serial, parallel;
    for (std::size_t i=0; i<rays.size(); ++i)
        rays[i] = {{-.5,2.5}, {double(int(i%17)-8), double(int(i%13)-6)}};
    auto collect = [](void* data, std::size_t i, GridRayTraversal& query) {
        auto& out = (*static_cast<Results*>(data))[i];
        RayCellInterval interval;
        while (query.next(interval)) {
            out.push_back(interval);
            if (i%2) break;
        }
    };
    first_person::RenderWorkers one(1), four(4);
    // Even when every range fails, the caller's exception takes precedence.
    // All workers must finish before the next batch can reuse the pool.
    std::atomic<unsigned> failures{0};
    try {
        four.visitGridRays(grid, rays.data(), rays.size(), [](void* data, std::size_t i, GridRayTraversal&) {
            ++*static_cast<std::atomic<unsigned>*>(data);
            if (i == 0) throw std::logic_error("caller");
            throw std::runtime_error("worker");
        }, &failures);
        require(false);
    } catch (const std::logic_error&) {
        require(failures == four.threadCount());
    }
    one.visitGridRays(grid, rays.data(), rays.size(), collect, &serial);
    four.visitGridRays(grid, rays.data(), rays.size(), collect, &parallel);
    for (std::size_t i=0; i<rays.size(); ++i) {
        require(serial[i].size() == parallel[i].size());
        for (std::size_t j=0; j<serial[i].size(); ++j) require(same(serial[i][j], parallel[i][j]));
    }
}
