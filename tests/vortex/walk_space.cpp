#include <vortex/world/walk_space.h>
#include <cstdlib>
#include <iostream>
#include <limits>
using namespace vortex;
using namespace vortex::world;
static unsigned count = 0;
#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            std::cerr << "line " << __LINE__ << " " << #x << "\n";                                           \
            std::exit(1);                                                                                    \
        }                                                                                                    \
        ++count;                                                                                             \
    } while (false)

int main() {
    const WalkProfile p{{4, .001, 8}, 40, 8};
    const VerticalRange flat{0, 64};
    auto floor = [&](Point) {
        return flat;
    };
    const WalkState start{{0, 0}};
    std::vector<Segment> tmp;
    WalkSpace empty(p, {});
    auto move = [&](const WalkSpace& w, Point d) {
        return w.move(start, d, floor, {}, {}, Retry::none, true, tmp);
    };
    CHECK(move(empty, {90, 25}).state.xy.x == 90);
    CHECK(empty.placement(start, {0, 40}, {}, {}) == WalkBlock::none);
    CHECK(empty.placement(start, {0, 39.99}, {}, {}) == WalkBlock::clearance);
    CHECK(empty.placement(start, {0, 64, true}, {}, {}) == WalkBlock::clearance);
    CHECK(empty.placement({{0, 0}, 25}, {0, 64}, {}, {}) == WalkBlock::clearance);
    CHECK(move(empty, {std::numeric_limits<double>::quiet_NaN(), 0}).blocked == WalkBlock::invalid);
    WalkProfile bad = p;
    bad.slide.radius = 0;
    bool caught = false;
    try {
        WalkSpace test(bad, {});
    } catch (const std::invalid_argument&) {
        caught = true;
    }
    CHECK(caught);
    WalkBoundary wall{{{20, -60}, {20, 60}}, {}, {}, true};
    WalkSpace room(p, {wall});
    auto slide = move(room, {100, 22});
    CHECK(slide.state.xy.x > 15.9 && slide.state.xy.x < 16 && std::abs(slide.state.xy.y - 22) < 1e-8);
    CHECK(room.placement({{16, 0}}, flat, {}, {}) == WalkBlock::none);
    CHECK(room.placement({{16.01, 0}}, flat, {}, {}) == WalkBlock::wall);
    const WalkBoundary ceiling{{{-60, 20}, {60, 20}}, {}, {}, true};
    auto corner = move(WalkSpace(p, {wall, ceiling}), {100, 100});
    CHECK(corner.state.xy.x > 15.9 && corner.state.xy.y > 15.9);
    CHECK(corner.state.xy.x < 16 && corner.state.xy.y < 16);

    // Synthetic narrow point. Distinct profiles are independent of the map.
    WalkBoundary rail{{{-40, 6}, {40, 6}}, {}, {}, true};
    auto wide = p;
    wide.slide.radius = 8;
    CHECK(WalkSpace(wide, {rail}).placement(start, flat, {}, {}) == WalkBlock::wall);
    CHECK(WalkSpace(p, {rail}).placement(start, flat, {}, {}) == WalkBlock::none);
    Door d;
    d.motion = Motion::vertical;
    d.frame = {{20, -40}, {20, 40}};
    d.thickness = 4;
    auto passage = [&](double value) {
        return empty.move(start, {40, 0}, floor, {pose(d, value)}, {}, Retry::none, true, tmp);
    };
    CHECK(passage(.5).state.xy.x < 14 && passage(.5).state.xy.x > 13.9);
    CHECK(passage(.625).state.xy.x == 40);
    CHECK(passage(0).state.xy.x < 14);
    CHECK(passage(1).state.xy.x == 40);
    CHECK(empty.placement({{20, 0}}, flat, {pose(d, 0)}, {}) == WalkBlock::door);
    CHECK(empty.placement({{20, 0}}, flat, {pose(d, 1)}, {}) == WalkBlock::none);
    CHECK(empty.placement({{20, 0}, 2}, flat, {pose(d, .625)}, {}) == WalkBlock::door);
    d.motion = Motion::hinge;
    d.reverse = true;
    const auto hinge = pose(d, 1);
    const auto mid = segmentPoint(hinge.parts[0].line.a, hinge.parts[0].line.b, .5);
    CHECK(std::abs(mid.x - 20) > 30);
    CHECK(empty.placement({mid}, flat, {hinge}, {}) == WalkBlock::door);
    auto step = [&](double rise, double top) {
        VerticalRange other{rise, top};
        WalkSpace w(p, {{wall.line, flat, other, false}});
        return w.move(
            start, {40, 0}, [&](Point a) { return a.x >= 20 ? other : flat; }, {}, {}, Retry::none, true,
            tmp);
    };
    CHECK(step(8, 48).state.xy.x == 40);
    CHECK(step(8.01, 64).state.xy.x < 16);
    CHECK(step(8, 47.9).state.xy.x < 16);
    auto drop = step(-6, 64).state;
    CHECK(drop.lift == 6);
    auto pause = WalkSpace::settle(drop, 0, 384);
    CHECK(pause.lift == 6 && pause.downSpeed == 0);
    auto fall = WalkSpace::settle(drop, .0625, 384);
    CHECK(fall.lift == 5.25 && fall.downSpeed == 24);
    auto landed = WalkSpace::settle(fall, .25, 384);
    CHECK(landed.lift == 0 && landed.downSpeed == 0);
    const Cylinder actor{{12, 12}, 4, 0, 40};
    auto retry = [&](Retry order, const std::vector<Cylinder>& blocked) {
        return empty.move(start, {12, 12}, floor, {}, blocked, order, true, tmp);
    };
    auto r = retry(Retry::none, {actor});
    CHECK(r.state.xy.x == 0 && r.state.xy.y == 0 && r.blocked == WalkBlock::actor && !r.retried);
    r = retry(Retry::xThenY, {actor});
    CHECK(r.state.xy.x == 12 && r.state.xy.y == 0 && r.retried);
    r = retry(Retry::yThenX, {actor});
    CHECK(r.state.xy.x == 0 && r.state.xy.y == 12 && r.retried);
    r = retry(Retry::xThenY, {actor, {{12, 0}, 4, 0, 40}, {{0, 12}, 4, 0, 40}});
    CHECK(r.blocked == WalkBlock::actor && r.retried && !r.state.xy.x && !r.state.xy.y);
    r = retry(Retry::xThenY, {{{12, 12}, 4, 40, 60}});
    CHECK(!r.retried && r.state.xy.x == 12 && r.state.xy.y == 12);
    CHECK(empty.placement(start, flat, {}, {{{0, 0}, 4, 0, 40}}) == WalkBlock::actor);
    CHECK(move(empty, {1, 0}).state.xy.x == 1);
    // A long step cannot pass through an actor or a wall.
    const Cylinder blocker{{15, 0}, 4, 0, 40};
    CHECK(empty.move(start, {90, 0}, floor, {}, {blocker}, Retry::none, true, tmp).blocked ==
          WalkBlock::actor);
    CHECK(empty.move(start, {90, 0}, floor, {}, {{{15, 8}, 4, 0, 40}}, Retry::none, true, tmp).state.xy.x ==
          90);
    CHECK(!blocksPath({0, 0}, {-1, 0}, 4, {{6, 0}, 4, 0, 40}));
    CHECK(blocksPath({0, 0}, {16, 0}, 4, {{6, 0}, 4, 0, 40}));
    CHECK(blocksPath({0, 0}, {-1, 0}, 4, {{6, 0}, 4, 0, 40}, Occupancy::swept, Overlap::reject));
    const WalkState airborne{{0, 0}, 4, 22};
    auto failed = empty.transform(airborne, {15, 0}, floor, {}, {{{15, 0}, 4, 0, 40}, {{0, 12}, 4, 0, 40}},
                                  Retry::lateral, true, {0, 12});
    CHECK(failed.retried && failed.blocked == WalkBlock::actor && failed.state.lift == 4 &&
          failed.state.downSpeed == 22 && !failed.state.xy.x && !failed.state.xy.y);
    // Relative travel of two occupants approaching in the same tick.
    CHECK(blocksPath({0, 0}, {12, 0}, 4, blocker));
    CHECK(empty.transform(start, {45, 0}, floor, {}, {blocker}, Retry::none, true, {}, Occupancy::endpoint)
              .state.xy.x == 45);
    std::cout << "WalkSpace: " << count << " checks, no linked Vortex library\n";
}
