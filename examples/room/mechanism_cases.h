#pragma once
#include <vortex/effects/particle_visuals.h>
#include <vortex/effects/projectile_motion.h>
#include <vortex/effects/indexed_starfield.h>
#include <vortex/effects/surface_query.h>
#include <vortex/core/geometry/neighborhood.h>
#include <vortex/render/first_person/sprites/image_edits.h>
#include <vortex/world/actor_motion.h>
#include <vortex/render/first_person/sprites/indexed_panels.h>
#include <array>
#include <stdexcept>

namespace room_test {
inline void check(bool result,const char* message) {
    if (!result) throw std::runtime_error(message);
}
inline void neighborhoods() {
    // The predicate consumes one random draw per actual visit.
    for (bool center:{false,true}) {
        std::vector<int> visits;
        unsigned seed=0;
        bool found=vortex::anyNeighbor(5,3,0,0,1,center,[&](int x,int y) {
            visits.push_back(5*y+x);
            ++seed;
            return y==1;
        });
        check(found && visits==(center ? std::vector<int>{0,1,5} : std::vector<int>{1,5}) &&
              seed==(center ? 3u : 2u),"clipped ordered visits before stop");
    }
    int visits=0;
    vortex::anyNeighbor(5,3,std::numeric_limits<int>::max(),1,1,true,[&](int,int){++visits;return false;});
    check(visits==0,"disjoint neighborhood");
}
inline void timing() {
    vortex::ActiveClock deadline(true,10);
    check(deadline.ready(10,4) && !deadline.ready(13,4) && deadline.ready(90,4) &&
          !deadline.ready(90,4),"delayed draw emits once");
    deadline.focus(false,91);
    check(!deadline.ready(190,4),"paused presentation deadline");
    deadline.focus(true,200);
    check(deadline.ready(200,4) && !deadline.ready(201,4),"resume shows one frame immediately");
    vortex::FractionalFrames retrace;
    std::vector<unsigned> framesDue;
    for (int i=0;i<6;++i) if (auto sample=retrace.sample(2,3,2)) {
        framesDue.push_back(sample->frame);
        check(sample->complete==(sample->frame==2),"fractional sequence endpoint");
    }
    check(framesDue==std::vector<unsigned>{1,2,1,2},"retained fractional time");
    std::vector<double> intervals;
    double phase=.25;
    unsigned events=0;
    auto run=[&](double time) {
        vortex::advanceTimedMotion(phase,time,1.,1e-12,[&]{return events<2;},
            [&](double delta){intervals.push_back(delta);},[&]{++events;});
    };
    run(.5);run(4);
    check(intervals==std::vector<double>{.5,.25,1.} && events==2 && !phase,"stop on update boundary");
    vortex::sprites::Bank bank{{{{2,2,{{1,0,0},{2,0,0},{3,0,0},{4,0,0}}},0,0,{1,2,3,4}}}};
    for (unsigned tick:{0,1}) {
        check(vortex::sprites::rotateImageColumns(bank,0,2,tick,2,[](unsigned col) {
            return vortex::sprites::ColumnRun{int(col),0,2};
        }),"staggered rotation");
        check(bank.images[0].indices==(tick ? std::vector<std::uint8_t>{3,4,1,2} :
                                              std::vector<std::uint8_t>{3,2,1,4}),"phase-specific material edit");
    }
    std::array<unsigned,2> frames{0,1};
    vortex::advanceSampledFrames(frames,[](auto& pose){return vortex::SampledFrame<unsigned>{pose,true,3};});
    check(frames[0]==1 && frames[1]==2,"decisions observe sampled poses");
}
inline void sectorMovement() {
    const std::array<unsigned,2> neighbors{2,3};
    for (bool deny:{false,true}) {
        auto result=vortex::resolvePassages({1,1},{5,1},1,neighbors,2,[&](auto i,auto& proposal) {
            if (i) return deny ? vortex::PassageChoice::reject : vortex::PassageChoice::cross;
            proposal.y=2;
            return vortex::PassageChoice::proceed;
        });
        check(result.blocked==deny && result.region==(deny ? 1u : 3u) &&
              result.position.y==(deny ? 1 : 2),"ordered passage resolution");
    }
    vortex::IncrementalLine diagonal(1,1),axial(1,0);
    int x=0,y=0;
    unsigned samples=0;
    vortex::moveChannels(x,y,{diagonal,false,false,1,1,2},{axial,false,true,-1,0,3},2,
        [](bool vertical,auto candidate,auto cross,int){
            return vertical ? cross==1 : candidate>=0 && candidate<2;
        },[](auto,auto)->std::optional<vortex::AxisDisplacement>{return {};},
        [&]{return ++samples<2;});
    check(x==0 && y==2 && samples==2,"ordered movement channels and early game event");
    struct Location { int sector; };
    int commits=0;
    auto run=[&](bool cross,const std::vector<vortex::Segment>& walls,double objectOffset) {
        return vortex::moveInRegions(walls,{1,1},{5,0},{.5,0,4},0,[](auto,auto&){},0,cross,
            [](auto p){return p;},[](auto p,int)->std::optional<Location> { return Location{int(p.x/3)}; },
            [&](auto p,int){p.x+=objectOffset;return p;},[&](auto p,auto location) {
                ++commits;check(int(p.x/3)==location.sector,"final region lookup");
            });
    };
    check(!run(false,{},0).committed && !commits,"crossing veto");
    const auto contact=run(true,{{{3,0},{3,2}}},0);
    check(contact.committed && contact.constrained && contact.position.x==2.5,"swept wall contact");
    const auto corrected=run(true,{},3);
    check(corrected.committed && corrected.objectContact && corrected.position.x==9 && commits==2,"object correction");
}
inline void leavesAndMarks() {
    using namespace vortex;
    using namespace vortex::effects;
    constexpr int unit=65536;
    const first_person::SegmentView camera{0,0,unit,0,256,1,176,91*unit,-0xba2f,0xb8ba,0xba2f};
    sprites::IndexedPanels panels;
    std::vector<sprites::IndexedBillboard> actors(2);
    actors[0].placement=1;actors[0].depth=6*unit;
    actors[1].placement=0;actors[1].depth=3*unit;
    for (bool reverse:{false,true}) {
        std::vector<int> order;
        panels.compose(camera,actors,2,[&](auto i)->std::optional<sprites::IndexedPanel> {
            const int z=(i ? -4 : 4)*unit;
            return sprites::IndexedPanel{{z,0,z,unit}};
        },[](const auto& sprite){return sprite.placement==1;},[&](const auto& a,const auto& b) {
            return reverse ? a.depth<b.depth : a.depth>b.depth;
        },[&](auto id,const auto& segment,auto) {
            order.push_back(10+int(id));
            std::vector<std::uint32_t> depths(256,4*unit);
            depths[128]++;
            std::vector<int> visible;
            sprites::visitPanelColumns(segment,depths,[&](const auto& column){visible.push_back(column.x);});
            check(visible==std::vector<int>{128},"strict panel depth coverage");
        },[&](const auto& sprite){order.push_back(int(sprite.placement));});
        check(order==(reverse ? std::vector<int>{0,10,1} : std::vector<int>{1,10,0}),"mixed panel order");
    }
    std::vector<DirectedFlight> flights{{0,0,9,{1,0},false,0,2}};
    auto barrier=[](const auto&,auto x,auto) { return x>=2 ? FlightContact::stop : FlightContact::pass; };
    auto guide=[](auto&) {};
    advanceFlights(flights,2,1,guide,barrier);
    check(flights.size()==1 && flights.front().impact && flights.front().x==1,"wall stops directed flight");
    advanceFlights(flights,2,1,guide,barrier);
    check(flights.empty(),"impact released after two substeps");

    struct Hit { double distance; };
    ProjectileSlots<RayFlight,1> rays;
    rays.admit(0,{1,2,0});
    check(!rays.firstFree(),"occupied ray slot");
    auto step=[](const RayFlight&)->std::optional<RayDisplacement> { return RayDisplacement{{1,0},8}; };
    rays.advanceRays(step,[](const auto&,auto,auto,double) {return std::optional<Hit>{{3}};},
        [](auto slot,const auto& shot,const auto& hit) {
            check(slot==0 && hit && shot.x==4 && shot.y==2 && shot.traveled==3,"ray published at contact");
            return false;
        });
    check(rays.size()==0 && rays.firstFree()==0,"contact releases slot for next admission");
    struct Group { std::array<Segment,2> faces; };
    const std::vector<Group> groups{{{{{{2,2},{2,0}},{{2,0},{2,2}}}}}};
    std::vector<std::uint16_t> states{32};
    OpeningGeometry geometry;
    constexpr ByteOpeningCycle cycle{32,256};
    geometry.update(cycle,states,4,{},groups,[&](const auto&) {
        return OpeningCoverage{states.front()!=32,1.-states.front()/32.};
    });
    check(geometry.barriers().size()==1 && geometry.leaves().size()==2 &&
          geometry.leaves()[0].a.y==.25,"sector opening layers");
    auto trace=[&](Vec3 start,Vec3 end,double coverage) {
        return traceOpeningWorld(start,end,0,3,{},&groups,[](Point){return true;},
            [&](const auto&){return std::optional{LeafTravel{coverage,1.-coverage}};},
            [](auto,auto face){return std::optional{std::uint32_t(face)};});
    };
    const auto hit=trace({0,.125,1},{4,.125,1},.125);
    check(hit && hit->attached && hit->surfaceId==0 && hit->restPoint.y==1.875,"moving leaf rest position");
    const auto mark=[&](double coverage) {
        return openingMarkPose(hit->restPoint,groups[0].faces[0],{coverage,1.-coverage});
    };
    check(mark(.125)->visible && mark(.125)->point.y==.125 && !mark(0)->visible && mark(1)->visible,
          "mark follows opening and closing");
    check(!trace({0,.125,1},{4,.125,1},0),"pass through fully open leaves");
    IndexedStarfield stars;
    stars.reset(2,[](auto i){return Star{int(i)*2,0,2};});
    stars.advance({{0,0,3,1},0,0,1},[](int){return 9;},[](int z,bool){return z+2;});
    for (int repeat=0;repeat<2;++repeat) {
        std::array<std::uint8_t,3> frame{7,0,0};
        stars.draw(frame.data(),3,1,3,0);
        check(frame==std::array<std::uint8_t,3>{7,9,0},"keyed repeated star field");
    }
    const std::uint8_t source[]{1,2};
    std::array<std::uint32_t,256> palette{};
    palette[1]=0x123456ff;palette[2]=0x8090a0ff;
    std::array<std::uint32_t,2> colored{};
    IndexedMaterial{source,2,1,palette.data()}.writeChannels(colored.data(),2,
        [](unsigned channel,unsigned byte){return channel==1 ? byte : byte/2;});
    check(colored==std::array<std::uint32_t,2>{0x09342bff,0x409050ff},"indexed channel transfer");
    ParticleScene effects;
    effects.configure({{{180,40,90},{200,30,40},1.}});
    Burst burst;
    burst.count=1;burst.seed=1;burst.origin={1,1,.1};burst.direction={0,0,-1};
    burst.speedMin=burst.speedMax=2;burst.coneRadians=0;burst.decalChance=1;burst.gravity=0;
    check(effects.emit(burst)==1,"particle admission");
    check(effects.visuals().instances().size()==1 && effects.particles()[0].age==0,"published particle pose");
    effects.update(.1,{[](void*,Vec3 a,Vec3 b)->std::optional<Impact> {
        auto hit=horizontalContact(a,b,0,1);
        if (!hit) return {};
        return Impact{hit->point,hit->normal,0,Surface::Floor};
    },nullptr});
    check(effects.particles().empty() && effects.visuals().instances().empty() && effects.decals().size()==1,"particle to mark");
    effects.clear();
    check(effects.decals().empty(),"level release");
}
}
