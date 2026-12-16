#include "vortex/world/door_system.h"
#include <vortex/render/first_person/walls/moving_surfaces.h>
#include <vortex/world/level_validation.h>

#include <cmath>
#include <cstdio>
#include <vector>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr,"line %d %s\n",__LINE__,#x); return 1; } } while(false)

int main() {
    using namespace vortex::world;
    Door d;
    d.frame = {{0,0},{80,0}};
    d.thickness = 4;
    CHECK(d.valid());
    CHECK(pose(d,.5).parts[0].line.a.x == 40);
    d.reverse = true;
    CHECK(pose(d,.5).parts[0].line.b.x == 40);
    d.reverse = false;
    d.motion = Motion::splitHorizontal;
    auto pair = pose(d,.25);
    CHECK(pair.count == 2 && pair.parts[0].line.b.x == 30 && pair.parts[1].line.a.x == 50);
    CHECK(pose(d,1).count == 0);
    Cylinder actor{{40,0},4,0,40};
    CHECK(sweptContact(d,actor,1,0) && !sweptContact(d,actor,0,1));
    d.motion = Motion::vertical;
    std::vector<vortex::Segment> barriers;
    appendBarriers(pose(d,.5),0,40,barriers);
    CHECK(barriers.size() == 4);
    barriers.clear();
    appendBarriers(pose(d,.75),0,40,barriers);
    CHECK(barriers.empty());
    d.motion = Motion::splitVertical;
    pair = pose(d,.5);
    CHECK(pair.count == 2 && pair.parts[0].top == 16 && pair.parts[1].bottom == 48);
    CHECK(pair.parts[0].v == .5 && pair.parts[1].v == .25);
    d.motion = Motion::sequence;
    CHECK(pose(d,.75).count == 1 && pose(d,1).count == 0);
    CHECK(frameIndex(.375,8) == 3 && frameIndex(1,8) == 7);
    vortex::first_person::MovingSurfaces scene;
    scene.append(pair,{32,-40},{});
    CHECK(scene.faces.size() == 2 && scene.caps.size() == 4);
    d.motion = Motion::hinge;
    CHECK(std::abs(pose(d,1).parts[0].line.b.y-80) < 1e-10);
    CHECK(sweptContact(d,{{42,42},1,0,10},0,1));
    d.motion = Motion::translation;
    d.offset = {0,90};
    CHECK(sweptContact(d,{{40,45},2,0,20},0,1));
    Playback s;
    auto& m = d.drive;
    m.locked = true;
    s.reset(m);
    CHECK(s.state == Phase::locked && !s.request(m,Order::open,Trigger::manual));
    CHECK(s.request(m,Order::open,Trigger::external,true));
    const auto clear = [](double,double){ return false; };
    s.advance(m,.25,clear);
    CHECK(s.fraction == .25);
    s.paused = true;
    s.advance(m,2,clear);
    CHECK(s.fraction == .25);
    s.paused = false;
    s.advance(m,.25,[](double,double){ return true; });
    CHECK(s.state == Phase::obstructed && s.fraction == .25 && !s.target);
    s.advance(m,.5,clear);
    CHECK(s.state == Phase::locked && !s.fraction);
    m.locked = false;
    m.wait = .25;
    m.maximum = .75;
    m.automatic = true;
    s.reset(m);
    CHECK(s.request(m,Order::toggle,Trigger::manual));
    s.advance(m,1.25,clear);
    CHECK(s.state == Phase::closing && s.fraction == .5);
    m.condition = "test";
    CHECK(!s.request(m,Order::open,Trigger::manual));
    DoorSystem doors;
    m.condition.clear();
    m.group = 11;
    m.automatic = false;
    m.proximity = true;
    CHECK(doors.add(5,d) && !doors.add(5,d));
    d.frame.a.y = d.frame.b.y = 200;
    CHECK(doors.add(6,d));
    const Cylinder visitor{{40,185},4,0,50};
    CHECK(doors.nearest(visitor) == 6);
    CHECK(doors.advance(.25,visitor,{}));
    CHECK(doors.state(5).fraction == .25 && doors.state(6).fraction == .25);
    CHECK(!doors.advance(.5,visitor,{{{40,45},2,0,20}}));
    CHECK(doors.state(6).state == Phase::obstructed);
    return 0;
}
