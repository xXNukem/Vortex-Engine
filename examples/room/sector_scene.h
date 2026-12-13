#pragma once
#include <vortex/effects/ray_projectiles.h>
#include <vortex/effects/surface_query.h>
#include <vortex/render/first_person/ray_world.h>
#include <vortex/world/opening_passages.h>
#include <vortex/world/player_motion.h>
#include <vortex/world/region_actor.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <vector>

namespace room_test {
// Second spatial convention. A single packed word governs a portal between
// two sectors. The actor has a radius, the player uses tabulated clearance,
// and effects collide with the moving faces, even between endpoints.
inline void sectorScene() {
    using namespace vortex;
    using namespace vortex::navigation;
    const auto expect=[](bool ok,const char* why){if (!ok) throw std::runtime_error(why);};
    constexpr OpeningPhases phases{{8,256},4,4,5};
    constexpr std::array<int,4> cosines{100,0,-100,0};
    constexpr std::array<unsigned,2> octant{};
    const TabulatedPassages<100,4,2> passages{phases,{20,3,8,2,1,1,2,1},cosines,octant};
    struct Sector { std::vector<unsigned> links; OpeningPortal exit; };
    const std::array<Sector,2> sectors{{{{1},{{},12,10,12,2,0}},{{},{}}}};
    struct Face { Point a,b; std::uint16_t material; };
    struct Group { unsigned stateIndex; std::array<Face,2> faces; };
    const std::vector<Group> groups{{0,{{{{12,10},{12,2},1},{{12,2},{12,10},2}}}}};
    const std::vector<Segment> walls{{{19,10},{19,2}}};
    std::vector<std::uint16_t> states{0};
    const OpeningStateView leaves{phases,states};
    OpeningGeometry geometry;
    first_person::RayWorld scene(walls,3);
    const auto visible=[&](double y) {
        const auto view=scene.prepare({8,y,0},{21,11,1,3,1.2},&groups,leaves);
        return castPreparedSceneRay(view.scene,{1,0}).type;
    };
    effects::ParticleWorld contacts{walls,0,3,[](Point){return true;},&groups,2,leaves};

    struct Visitor { double x=8,y=6,angle=0; std::size_t sector=0; } visitor;
    double elapsed=0,x=0,y=0;
    unsigned stride=0;
    const auto walk=[&] {
        PlanarMotion<Visitor>{}.advance(visitor,{elapsed,x,y,stride},{1,0,0,0},1,{1,0,3,0},
            []{return WalkRate{2,1};},[]{},{},[&](const auto& before,auto& next) {
                const auto step=passages.traverse({before.x,before.y},{next.x,next.y},before.sector,
                    sectors,states,[](const auto& s)->const auto&{return s.links;},
                    [](const auto& s,auto){return std::optional{s.exit};},[](int){return true;});
                next.x=step.movement.position.x;
                next.y=step.movement.position.y;
                next.sector=step.movement.region;
            });
    };
    const std::vector<std::vector<PositionedLink<Point>>> exits{{{1,{11,6},{13,6}}},{}};
    const PositionedGraph graph{exits.size(),[&](auto n)->const auto&{return exits[n];},
                                [](const auto& edge){return edge;}};
    const auto locate=[](Point p,auto)->std::optional<ActorRegion>{return ActorRegion{p.x>=12,0};};
    RegionActorPose scout{{5.5,6},0,0,180};
    const auto pursue=[&](double distance) {
        const auto waypoint=hierarchicalWaypoint(ActorRegion{scout.sector,scout.polygon},scout.position,
            ActorRegion{1,0},Point{16,6},1,graph,[&](auto){return graph;},locate,
            [](Point a,Point b){return std::hypot(a.x-b.x,a.y-b.y);});
        expect(bool(waypoint),"portal waypoint");
        return RegionActorMotion{geometry.barriers(),{.5,0,4}}.advance(scout,
            {distance,waypoint,true,{PhaseTrigger::displacement,0,3,1,0.,MirrorOnWrap::both}},locate);
    };

    walk();
    expect(visitor.x==9 && stride==1 && states[0]==256,"automatic request and clearance");
    geometry.update(phases,states,2,walls,groups);
    expect(visible(3)==1 && visible(9)==3,"partial retraction");
    const auto hit=contacts.trace({8,3,1},{16,3,1});
    expect(hit && hit->attached && hit->restPoint.y==7,"moving impact");
    effects::RayProjectiles<1> flight;
    std::vector<sprites::Instance> trail;
    expect(flight.launch({{8,3,1},0,8}).has_value(),"portal launch");
    flight.advance({&walls,&geometry.leaves(),Point{8,3}},trail);
    expect(!flight.size() && trail.size()==1 && trail[0].x==hit->point.x,"projectile meets same leaf");
    StrideCadence footsteps{2,3};
    auto origin=scout.position;
    const auto contact=pursue(7);
    expect(footsteps.advance(origin,scout.position)==2,"stride markers on accepted travel");
    origin=scout.position;
    expect(contact.motion.constrained && scout.position.x==11.5 && scout.heading==0 &&
           scout.phase==2 && scout.mirrored && !pursue(1).advanced,"contact and reversed gait");
    expect(!footsteps.advance(origin,scout.position),"stationary gait");
    geometry.update(phases,states,2,walls,groups);
    const auto hidden=contacts.resolve(hit->surfaceId,hit->restPoint);
    expect(visible(3)==3 && hidden && !hidden->visible && pursue(2).displaced &&
           scout.sector==1 && scout.phase==1 && footsteps.advance(origin,scout.position)==1,"open passage");
    walk();walk();
    expect(visitor.x==13 && visitor.sector==1 && !stride,"player crosses with stride wrap");
    geometry.update(phases,states,3,walls,groups);
    geometry.update(phases,states,8,walls,groups);
    const auto restored=contacts.resolve(hit->surfaceId,hit->restPoint);
    expect(visible(9)==1 && restored && restored->visible && restored->point.y==7 &&
           geometry.barriers().size()==2,"closed portal restores resting mark");
}
}
