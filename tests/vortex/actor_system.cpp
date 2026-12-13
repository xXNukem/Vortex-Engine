#include "test_check.h"

#include <vortex/world/region_actor.h>
#include <vortex/world/navigation.h>
#include <vortex/world/player_motion.h>
#include <vortex/core/geometry/grid_contact.h>
#include <vortex/render/first_person/sprites/actor_poses.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace vortex;
using vortex_test::check;
using vortex_test::throws;

void gridTraversal() {
    std::vector<int> table(15,-1);
    ActorGrid grid{5,3,1,table};
    GridActorPose actor{{0,1}};
    check(grid.claim(0,actor.position) && grid.claim(1,{2,1}),"shared grid claims");
    const bool rejected = throws<std::out_of_range>([&] { grid.place(0,actor.position,{5,2}); });
    check(rejected && table[5]==0,"Invalid placement released the source cell");
    const auto vacant=[](auto,int){return false;};
    std::vector<int> probes;
    const auto forward=[&](auto p,bool vertical,int sign) {
        check(!vertical && sign==1 && table[5]==0,"provisional movement visible to occupant");
        probes.push_back(p.x);
        return true;
    };
    unsigned publications=0;
    auto move=grid.move(0,actor,{1,0,4,1,false,3},forward,vacant,PhaseTrigger::attempt,4,[&](auto pose) {
        ++publications;
        check(pose.heading==3 && pose.position.x==0 && table[5]==0 && pose.phase==1,"veto pose");
    });
    check(move.contact==ActorContact::occupied && move.contactPosition.x==2 && !move.completed &&
          publications==1 && probes==std::vector<int>{1,2},"intermediate occupant");
    grid.release({2,1});
    probes.clear();
    move=grid.move(0,actor,{1,0,4,1,false},forward,vacant,PhaseTrigger::displacement,4);
    check(move.completed==1 && move.phaseSteps==1 && actor.phase==2 && table[9]==0 && table[5]==-1 &&
          probes==std::vector<int>{1,2,3,4},"atomic long step");
    probes.clear();
    move=grid.move(0,actor,{-1,0,4,2,false,1},[&](auto p,bool,int) {
        probes.push_back(p.x);
        return p.x!=2;
    },vacant,PhaseTrigger::displacement,4);
    check(move.contact==ActorContact::terrain && !move.phaseSteps && actor.heading==1 && table[9]==0 &&
          probes==std::vector<int>{3,2},"intermediate terrain and reversed direction");

    std::vector<int> square(16,-1);
    ActorGrid diagonal{4,4,10,square};
    actor={{9,0},7,11};
    check(diagonal.claim(0,actor.position) && diagonal.claim(1,{10,1}),"diagonal claims");
    move=diagonal.move(0,actor,{1,1,20,1,true},[](auto,bool,int){return true;},vacant,PhaseTrigger::sampled,0);
    check(move.contact==ActorContact::occupied && move.contactPosition.x==10 && move.contactPosition.y==1 &&
          actor.phase==11 && actor.position.x==9 && square[0]==0,"offset diagonal crossing");
    const auto query=[](int id)->std::optional<GridPosition> {
        if (id==1) return GridPosition{10,1};
        return {};
    };
    check(diagonal.firstWithin(30,21,20,query)==1 && !diagonal.firstWithin(30,21,19,query) &&
          !diagonal.firstWithin(30,21,20,query,1) && !diagonal.firstWithin(-1,21,20,query),
          "closed contact, excluded cell and out-of-grid query");
    for (int sign:{-1,1}) {
        std::vector<int> spans;
        const auto clear=GridContact<8,2>::passage(20,16,sign,{4,5,5},
            [&](auto edge,auto side,int span) {
                check(edge==20+sign*5 && side==(spans.empty() ? 12 : 20),"signed leading edge");
                spans.push_back(span);
                return span>0;
            });
        check(!clear && spans==std::vector<int>{2,-3},"split contact on neighboring cells");
    }
}

void gridOrders() {
    std::vector<int> table{7,-1};
    ActorGrid grid{2,1,1,table};
    GridActorPose actor{{0,0},0,3};
    int terrain=0,probes=0,reports=0;
    const auto apply=[&](GridMove order,PhaseTrigger mode,int id=7) {
        return grid.move(id,actor,order,
            [&](GridPosition p,bool vertical,int sign) {
                ++terrain;
                return !p.x && !p.y && !vertical && sign==1;
            },[&](GridPosition p,int source) {
                ++probes;
                check(!source && !p.x && !p.y,"stationary probe moved");
                return false;
            },mode,4,[&](auto pose) {
                ++reports;
                check(pose.heading==1 && table[0]==7,"stationary report");
            });
    };
    const auto select=apply({1,0,1,0,false,1},PhaseTrigger::tick);
    check(select.pose.heading==1 && !select.completed && !reports && !probes && !terrain,
          "orientation without repetitions");
    check(apply({0,0,1,1,false},PhaseTrigger::attempt).phaseSteps==1 && !actor.phase &&
          !terrain && probes==1 && reports==1,"stationary occupancy attempt");
    check(!apply({1,0,0,1,false},PhaseTrigger::displacement).phaseSteps &&
          terrain==1 && probes==2 && reports==2,"zero length axis attempt");
    check(apply({0,0,0,1,false},PhaseTrigger::tick).phaseSteps && actor.phase==1 &&
          terrain==1 && probes==3 && reports==3,"stationary tick");
    const bool rejected = throws([&] { apply({1,0,1,1,false,2},PhaseTrigger::attempt,-1); });
    check(rejected && actor.heading==1 && table[0]==7 && reports==3,"invalid actor changed placement");

    const auto outside = grid.move(7, actor, {1, 0, 1, 1, false},
        [](GridPosition& point, bool, int) {
            point.x = -1;
            return true;
        }, [](GridPosition, int) { return false; }, PhaseTrigger::displacement, 4);
    check(outside.contact == ActorContact::terrain && outside.contactPosition.x == -1 &&
          !outside.completed && !outside.phaseSteps && actor.position.x == 0 && table[0] == 7,
          "out-of-grid correction must leave the actor in its original cell");
}

// Independent reference. Walk every integral coordinate and compare the
// first obstruction against the cell-to-cell traversal, including reverse
// motion, exact corners and asymmetric crossings on both sides of a tie.
void gridObstructions() {
    std::vector<int> table(16);
    for (int units:{1,2,3,7}) {
        ActorGrid grid{4,4,units,table};
        const auto index=[&](GridPosition p){return (p.y/units)*4+p.x/units;};
        for (int x=0;x<units;++x) for (int y=0;y<units;++y)
        for (int dx=-1;dx<=1;++dx) for (int dy=-1;dy<=1;++dy) {
            if (!dx && !dy) continue;
            const GridPosition start{dx<0 ? 4*units-1-x : x,dy<0 ? 4*units-1-y : y};
            const int from=index(start);
            for (int distance=units+1;distance<=3*units;++distance)
            for (int barrier=-1;barrier<16;++barrier) {
                if (barrier==from) continue;
                bool blocked=false;
                GridPosition end{};
                for (int n=1;n<=distance;++n) {
                    end={start.x+dx*n,start.y+dy*n};
                    if (index(end)==barrier) { blocked=true;break; }
                }
                for (bool yFirst:{false,true}) {
                    std::fill(table.begin(),table.end(),-1);
                    table[from]=0;
                    if (barrier>=0) table[barrier]=1;
                    GridActorPose pose{start};
                    const auto step=grid.move(0,pose,{dx,dy,distance,1,yFirst},
                        [](auto,bool,int){return true;},[](auto,int){return false;},PhaseTrigger::displacement,2);
                    const auto final=blocked ? start : end;
                    check(step.contact==(blocked ? ActorContact::occupied : ActorContact::none) &&
                          (!blocked || (step.contactPosition.x==end.x && step.contactPosition.y==end.y)) &&
                          step.phaseSteps==unsigned(!blocked) && pose.position.x==final.x && pose.position.y==final.y &&
                          table[index(final)]==0 && table[from]==(blocked ? 0 : -1) &&
                          (barrier<0 || table[barrier]==1),"long step disagrees with unit traversal");
                }
            }
        }
    }
}

void regionMovement() {
    const std::vector<Segment> walls{{{3,-3},{3,3}}};
    const SlideSettings slide{.5,0,4};
    const auto locate=[](Point p,std::size_t)->std::optional<ActorRegion> {
        return ActorRegion{std::size_t(p.x/2),1};
    };
    struct Portal {
        std::size_t count() const { return 1; }
        void operator()(std::size_t,Point& p) const { p.x+=2; }
    };
    RegionActorMotion motion{walls,slide};
    RegionActorPose pose{{0,0}};
    RegionActorOrder order{2.,Point{4,0},true,{PhaseTrigger::displacement,0,5}};
    auto step=motion.advance(pose,order,locate,[](double arc){return ActorTurn{arc,true};},Portal{});
    check(step.motion.committed && step.motion.constrained && pose.position.x==2.5 &&
          pose.sector==1 && pose.phase==1,"portal correction re-swept against static wall");
    step=motion.advance(pose,order,locate);
    check(step.attempted && !step.displaced && !step.advanced && pose.phase==1,"blocked effective motion");
    order.cycle.trigger=PhaseTrigger::attempt;
    step=motion.advance(pose,order,locate);
    check(step.advanced && pose.phase==2 && pose.position.x==2.5,"blocked attempt animation");

    const std::vector<Segment> noWalls;
    RegionActorMotion free{noWalls,slide};
    pose={{0,0}};
    order.allowCross=false;
    step=free.advance(pose,order,locate);
    check(!step.motion.committed && pose.position.x==0 && pose.sector==0 && pose.phase==1,
          "first lookup crossing veto");
    order.allowCross=true;
    order.cycle={PhaseTrigger::attempt,0,5,1,math::pi,MirrorOnWrap::both};
    pose.phase=0;
    std::string events;
    const auto observe=[&](Point p,std::size_t sector) {
        events+='L';
        return locate(p,sector);
    };
    const auto correct=[&](Point p,std::size_t sector,unsigned& heading) {
        check(sector==1 && heading==0,"object query receives destination sector");
        events+='C';
        heading=180;
        return Point{p.x+2,p.y};
    };
    const auto attempt=[&](const auto& actor) {
        check(actor.heading==0 && actor.position.x==0,"attempt before correction");
        events+='A';
    };
    step=free.advance(pose,order,observe,[](double arc){return ActorTurn{arc,true};},{},correct,attempt);
    check(events=="ALCL" && step.motion.committed && step.motion.objectContact && pose.sector==2 &&
          pose.polygon==1 && pose.position.x==4 && pose.heading==180 && step.reversed &&
          step.wrapped && pose.phase==4 && pose.mirrored,"post-contact direction, lookup and pose");

    pose={{0,0}};
    const auto reject=[&](Point p,std::size_t sector)->std::optional<ActorRegion> {
        if (p.x>=4) return {};
        return locate(p,sector);
    };
    step=free.advance(pose,order,reject,[](double arc){return ActorTurn{arc,true};},{},correct);
    check(!step.motion.committed && pose.position.x==0 && pose.heading==180 && pose.phase==4,
          "last lookup veto retains actor reaction");
    order.target=Point{1,0};
    step=free.advance(pose,order,locate,[](double arc){return ActorTurn{arc/2,arc<180};});
    check(!step.attempted && !step.advanced && pose.heading==90 && pose.phase==4,"turn-only order");

    pose.phase=-100;
    order={{},{},true,{PhaseTrigger::tick,-120,440,40,math::pi/2,MirrorOnWrap::both}};
    step=free.advance(pose,order,locate);
    check(!step.attempted && step.reversed && step.wrapped && pose.phase==420 && !pose.mirrored,
          "signed reverse cycle retains off-stride phase");
    order.cycle.viewAngle=0;
    step=free.advance(pose,order,locate);
    check(!step.reversed && step.wrapped && pose.phase==-100 && pose.mirrored,"quarter-turn tie");
    pose={{0,0},0,0,720};
    step=free.advance(pose,{1.,Point{4,0}},locate);
    check(step.displaced && pose.heading==720 && pose.position.y==headingDisplacement(720,360,1.).y,
          "Aligned raw heading must retain complete turns through placement");
}

void roundingAndBoxes() {
    const std::vector<Segment> empty;
    const auto locate=[](Point p,std::size_t)->std::optional<ActorRegion> {
        return ActorRegion{0,std::size_t(p.x>=1),{1,0}};
    };
    const RegionActorOrder order{.5,{},true,{PhaseTrigger::displacement,0,4}};
    for (auto policy:{PoseSampling::roundedBeforeLookup,PoseSampling::roundedLocalOnCommit}) {
        RegionActorMotion motion{empty,{.1,0,4},360,policy};
        RegionActorPose pose{};
        const auto step=motion.advance(pose,order,locate);
        const bool world=policy==PoseSampling::roundedBeforeLookup;
        check(step.displaced==world && pose.phase==int(world) && pose.position.x==int(world) &&
              pose.polygon==unsigned(world),"lookup and commit rounding order");
        auto invalid=order;
        invalid.cycle.stride=0;
        const bool rejected = throws([&] { motion.advance(pose,invalid,locate); });
        check(rejected && pose.position.x==int(world),"invalid cycle changed the actor");
    }

    const auto boxes=[](std::size_t index)->std::optional<BoxBounds> {
        if (!index) return {};
        if (index==1) return BoxBounds{{5,0},{9,2}};
        return BoxBounds{{3,0},{5,2}};
    };
    const auto resolved=resolveActorBoxes(empty,{0,1},{9,1},{.5,.25,4},3,BoxBoundary::closed,boxes);
    check(resolved.x==2.75,"ordered candidate resolution with skin");
    const auto open=resolveActorBoxes(empty,{0,1},{9,1},{.5,.25,4},3,BoxBoundary::halfOpen,boxes);
    check(open.x==9,"half-open upper bound");
    const std::vector<Segment> wall{{{2,-2},{2,2}}};
    const auto swept=resolveActorBoxes(wall,{0,1},{9,1},{.5,.25,4},3,BoxBoundary::closed,boxes);
    check(std::abs(swept.x-1.25)<1e-12,"box correction checks walls again");
}

void navigationCases() {
    using namespace vortex::navigation;
    using Link=PositionedLink<Point>;
    std::vector<std::vector<Link>> regions{{{1,{8,0},{9,0}}},{}};
    std::vector<std::vector<Link>> local{{{1,{4,0},{4,0}}},{}};
    const auto decode=[](const Link& link){return link;};
    const PositionedGraph graph{regions.size(),[&](auto n)->const auto&{return regions[n];},decode};
    const auto subgraph=[&](auto) {
        return PositionedGraph{local.size(),[&](auto n)->const auto&{return local[n];},decode};
    };
    const auto cost=[](Point a,Point b){return std::abs(a.x-b.x);};
    bool valid=true;
    const auto locate=[&](Point p,std::size_t preferred)->std::optional<ActorRegion> {
        if (!valid) return {};
        return ActorRegion{preferred,std::size_t(p.x>=4 && p.x<=8)};
    };
    const auto route=[&](double x,UnlocatedPortal policy=UnlocatedPortal::reject) {
        return hierarchicalWaypoint(ActorRegion{0,std::size_t(x>4)},Point{x,0},ActorRegion{1,0},Point{11,0},
                                    1,graph,subgraph,locate,cost,policy);
    };
    check(route(0).value().x==4 && route(4).value().x==8 && route(7).value().x==8,
          "polygon before sector and exact near boundary");
    check(route(7.5).value().x==11,"near transition uses destination exit polygon");
    local[0].clear();
    check(!route(0),"missing polygon route");
    valid=false;
    check(!route(0) && route(0,UnlocatedPortal::direct).value().x==8 &&
          !route(7.5,UnlocatedPortal::direct),"unlocated entrance policy");
}

void planarMovement() {
    struct Pose { double x{},y{},angle{}; } actor;
    double elapsed=0,x=0,y=0;
    unsigned phase=0;
    WalkState state{elapsed,x,y,phase};
    const WalkCycle cycle{1,0,2,0};
    const auto speed=[](){return WalkRate{2,1};};
    const std::vector<Segment> walls{{{2,-4},{2,4}}};
    const PlanarMotion<Pose> motion{&walls,{.5,0,3}};
    std::string events;
    const auto step=[&]{events+='S';};
    const auto before=[&](auto,auto& proposed){events+='A'; proposed.x+=.5;};
    const auto after=[&](auto,auto& proposed) {
        events+='B';
        check(proposed.x==1.5,"pre-constraint then sweep");
    };
    check(!motion.advance(actor,state,{1,0,0,0},.5,cycle,speed,step,before,after) &&
          !phase && elapsed==.5 && events=="AB","partial stride");
    motion.impulse(actor,state,-1);
    check(actor.x==.5 && x==-1,"external displacement preserves partial travel");
    check(!motion.advance(actor,state,{},.5,cycle,speed,step) && phase==1 &&
          events=="ABS","tick samples displacement across calls");
    check(motion.advance(actor,state,{1,0,0,0},2,cycle,speed,step)==1 &&
          actor.x==1.5 && !phase,"stride reset and blocked movement");
    motion.advance(actor,state,{0,0,0,math::pi/2},0,cycle,speed,step);
    check(actor.angle==math::pi/2 && !phase,"turn impulse without elapsed time");
    const PlanarMotion<Pose> free{};
    actor={};
    free.advance(actor,state,{1,1,0,0},1,cycle,speed,step);
    check(std::abs(std::hypot(actor.x,actor.y)-2)<1e-12 && actor.y<0,"normalized diagonal");
    const auto previous=actor;
    const bool rejected = throws([&] {
        free.advance(actor,state,{1,1,0,std::numeric_limits<double>::quiet_NaN()},1,cycle,speed,step);
    });
    check(rejected && actor.x==previous.x && actor.y==previous.y && actor.angle==previous.angle,
          "Invalid input changed the pose");
}

void strideMarkers() {
    StrideCadence whole{2,3},split{2,3};
    check(whole.advance(13)==4 && !split.advance(1) && split.advance(1)==1 &&
          split.advance(11)==3 && !whole.advance(-4) && !split.advance(0) &&
          !whole.advance(std::numeric_limits<double>::quiet_NaN()) &&
          !split.advance(std::numeric_limits<double>::infinity()),"stride partitions");
    check(whole.advance(1)==1 && split.advance({0,0},{.6,.8})==1,"stride remainder");
    StrideCadence tolerant{2,4,.1,.01};
    check(tolerant.advance(1.95)==1 && tolerant.advance(7.98)==2 && !tolerant.advance(3.88),
          "stride slack in world units and cycles");
    check(split.advance(std::numeric_limits<double>::max())==std::numeric_limits<std::uint64_t>::max(),
          "large distance saturation");
    const bool rejected = throws([&] { StrideCadence invalid{1,0}; });
    check(rejected,"invalid stride length");
}

void channelMovement() {
    ChannelMotion motion{-1};
    int x=0,y=0,lookups=0;
    const int offsets[]{1,2,3,4};
    const auto move=[&](int direction,std::optional<unsigned> elapsed) {
        motion.advance(x,y,{0,1,direction,direction},{1,0,0,0},0,
            [&](auto){++lookups;return ChannelSlope{4,1,false};},
            [](bool,auto,auto,int){return true;},[](int,int)->std::optional<AxisDisplacement>{return {};},
            []{return true;},StrideTrack{elapsed,2,2,offsets,4,-1});
    };
    move(1,3);
    check(x==1 && !y && motion.offset()==2 && !motion.alternate(),"channel first direction");
    move(-1,1);
    check(!x && y==-1 && motion.offset()==3 && motion.alternate() && lookups==2,
          "reverse preserves error and gait remainder");
    motion.resetDirections();
    move(1,16);
    check(x==1 && y==-1 && lookups==4 && motion.alternate(),"direction reset and two marker crossings");
    move(1,{});
    check(motion.offset()==2,"rest approaches neutral offset");
}

void publication() {
    check(quantizedHeading(math::pi/4,4)==1 && quantizedHeading(-math::pi/4,4)==3 &&
          quantizedHeading(3*math::pi,720)==360,"halfway rounding of signed angle units");
    check(signedHeadingDelta(0,360,720)==-360 && signedHeadingDelta(1080,0,720)==360 &&
          signedHeadingDelta(-1080,0,720)==-360 && signedHeadingDelta(540,180,720)==-360 &&
          signedHeadingDelta(359,-359,720)==-2,"signed antipodal and seam contacts");
    for (int i=-720;i<720;++i)
        check(headingSector(i,720,8)==unsigned((i+765)%720/90),"signed nearest orientation");
    const auto offset=headingDisplacement(900,720,-2.);
    check(std::abs(offset.x)<1e-12 && offset.y==-2,"signed displacement without heading normalization");
    for (unsigned heading=0;heading<4096;++heading) {
        const sprites::DirectionalView view{heading,4096,8,256};
        for (unsigned facing=0;facing<8;++facing) {
            const auto sector=((heading+256)/512-facing)&7;
            check(view.image(10,33,facing)==18+sector,"directional frame wrap");
        }
    }
    std::vector<sprites::IndexedPlacement> placements;
    sprites::prepareIndexedActors(2,{256,4096,8,256},[](auto i) {
        return sprites::IndexedActorPose{int(i),0,1,33,i ? std::optional<unsigned>{1} : std::nullopt};
    },placements);
    check(placements.size()==2 && placements[0].image==34 && placements[1].image==9,"mixed pose table");
    sprites::Bank bank;
    bank.images.resize(2);
    bank.images[0].texture.height=4;
    bank.images[1].texture.height=6;
    std::vector<sprites::Instance> spritesOut;
    std::vector<std::uint16_t> records;
    const auto read=[](std::size_t i)->std::optional<sprites::Instance> {
        if (i==1) return {};
        return sprites::Instance{double(i),1,0,8,i/2,true};
    };
    sprites::appendActorSprites(bank,3,read,spritesOut,0,&records);
    check(records==std::vector<std::uint16_t>{0,2} && spritesOut.size()==2 && spritesOut[1].height==12 &&
          spritesOut[1].flipX && spritesOut[1].x==2,"ordered publication with absent actors");
    const bool failed = throws<std::out_of_range>([&] {
        sprites::appendActorSprites(bank,5,read,spritesOut,0,&records);
    });
    check(failed && records.size()==2 && spritesOut.size()==2,"invalid image rolled back both arrays");
}
}

int main() {
    try {
        gridTraversal();
        gridOrders();
        gridObstructions();
        regionMovement();
        roundingAndBoxes();
        navigationCases();
        planarMovement();
        strideMarkers();
        channelMovement();
        publication();
    } catch (const std::exception& e) {
        std::cerr<<e.what()<<'\n';
        return 1;
    }
}
