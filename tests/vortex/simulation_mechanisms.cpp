#include "test_check.h"

#include <vortex/core/frame_sequence.h>
#include <vortex/core/geometry/box_contact.h>
#include <vortex/core/geometry/polygon.h>
#include <vortex/core/geometry/grid_contact.h>
#include <vortex/core/geometry/opening_groups.h>
#include <vortex/core/geometry/opening_geometry.h>
#include <vortex/core/graphics/indexed_light_grid.h>
#include <vortex/effects/projectile_motion.h>
#include <vortex/world/navigation.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {
using vortex_test::check;

void openings() {
    vortex::OpeningGroups groups(3);
    const auto chain=[](std::size_t id,auto) {
        return vortex::OpeningLink{id!=2,id!=2 ? std::optional<std::size_t>{2} : std::nullopt};
    };
    groups.addChain(0,{6,0,false},chain);
    groups.addChain(1,{6,0,false},chain);
    try {
        groups.addChain(0,{6,0,false},chain);
        throw std::logic_error("Duplicate drive accepted");
    } catch (const std::invalid_argument&) {}
    std::vector<std::size_t> visits;
    groups.at(1).request(2,[&](auto n){ visits.push_back(n); });
    auto pulse=[&](bool hold) {
        groups.advance(4,[&](auto n){return hold && n==2;},
            [&](auto n,const auto&,bool){visits.push_back(n);});
    };
    pulse(false); pulse(true); pulse(false);
    check(visits==std::vector<std::size_t>{1,2,1,2,1,2} &&
            groups.at(1).motion.travel()==2 && !groups.bound(2),"Grouped motion");

    std::vector<std::uint16_t> states{0x4010};
    struct Group { std::vector<vortex::Segment> faces; };
    const std::vector<Group> faces{{{{{0,0},{8,0}}}}};
    vortex::OpeningGeometry geometry;
    geometry.update({20,0x4000},states,4,{},faces,[&](const auto&) {
        return vortex::OpeningCoverage{states.front()==20,0.25};
    });
    check(geometry.barriers().size()==1 && geometry.leaves().front().a.x==6,"Published geometry");
    check(vortex::ByteOpeningCycle{20,0x4000}.advance(0x4010,124)==0x408c,"Byte endpoint");
}

void sequences() {
    unsigned display=2;
    check(vortex::advanceToFrame(display,1) && display==1 && !vortex::advanceToFrame(display,1),
            "Reverse sequence holds the endpoint");
    unsigned phase=0;
    check(!vortex::advanceFraction(phase,2,3) && vortex::advanceFraction(phase,2,3) && phase==1,
            "Fractional carry");
    vortex::LoopClock loop(4,0.25,1e-9);
    check(!loop.advance(4) && loop.advance(1.75) && loop.frame()==3,"Wrapped sampled clock");
    check(vortex::stepLoop(0,5,true)==4 && vortex::stepLoop(4,5)==0,"Change direction");
    std::array<std::uint8_t,3> frames{255,5,4};
    vortex::advanceSampledFrames(frames,[](auto& n)->vortex::SampledFrame<std::uint8_t> {
        return {n,n!=4,n==255 ? std::nullopt : std::optional{3u}};
    });
    check(frames==std::array<std::uint8_t,3>{0,0,4},"Native ordinal, changed binding and paused frame");
    vortex::FixedFrameClock clock;
    check(clock.takeBounded(10.75,3)==3 && clock.takeBounded(0.25,3)==1,"Saturated clock carry");
    check(clock.pulse(2.75) && !clock.pulse(0.5) && clock.pulse(0.5),"Sample discards overshoot");
    unsigned count=0;
    clock.run(2.5,1,0,[&]{++count; return false;});
    check(count==1 && clock.take(0.5,1)==0 && clock.take(0.5,1)==1,"Fixed clock reset");
    vortex::FramePlayback playback;
    check(playback.advance(2,1).frame==1 && playback.advance(2,1).complete &&
            !playback.advance(2,1).complete,"One completion");
    for (int run=0;run<2;++run) {
        playback.reset();
        check(playback.advance(3,2.95,0.1).complete &&
                !playback.advance(3,0,0).complete &&
                !playback.advance(3,0.1,0).complete,"One completion with changing tolerance");
    }
    vortex::FrameSequence sequence{3,vortex::Playback::alternate,true};
    const std::array<unsigned,6> expected{2,1,0,0,1,2};
    for (unsigned i=0;i<6;++i) check(sequence.sample(i).frame==expected[i],"Reverse alternating");
    vortex::SampledPhaseBank<2> phases(1);
    const std::array<unsigned,3> change{2,0,1},next{1,2,0};
    phases.advance(true,[&](auto)->const auto&{return change;},3,3,next);
    check(phases[0]==1 && phases[1]==1,"Remap before pulse");
    std::array<vortex::FrameTrack<int>,2> tracks{{
        {0,3,2,true,false,{10,11}}, {1,7,2,false,true,{20,21}}}};
    std::vector<int> log;
    auto run=[&](unsigned ticks) {
        vortex::advanceFrameTracks(tracks,ticks,[&](unsigned mask){log.push_back(-int(mask));return 0;},
            [&](auto,int value){log.push_back(value);});
    };
    run(2);
    check(log.empty(),"Exact zero holds");
    run(1);
    check(log==std::vector<int>{-3,11,-1,20},"Ordered temporal program");
}

void spatial() {
    std::vector<std::pair<int,int>> cells;
    auto visit=[&](int x,int y){cells.emplace_back(x,y);return y==0;};
    check(!vortex::traceGridCells(3,0,1,1,vortex::AxisSample::after,visit) &&
            cells==std::vector<std::pair<int,int>>{{2,0},{2,1}},"Oblique first veto");
    cells.clear();
    check(vortex::traceGridCells(2,0,0,0,vortex::AxisSample::before,visit) &&
            cells==std::vector<std::pair<int,int>>{{2,0},{1,0}},"Axial origin sample");
    using Probe=vortex::GridContact<4,8>;
    check(Probe::inset(-1, 1).side == 1 && Probe::inset(-1, 1).coordinate == -9 &&
              Probe::inset(34, 1).coordinate == 42 && Probe::inset(16, 1).side == 0,
          "Signed cell margins");
    const auto solid = [](auto x, auto y) { return x >= 32 && y >= 32; };
    const auto a = Probe::resolveAxes(12, 12, 44, 44, 1, Probe::Priority::horizontal, solid);
    const auto b = Probe::resolveAxes(12, 12, 44, 44, 1, Probe::Priority::vertical, solid);
    check(a.x == 44 && a.y == 12 && b.x == 12 && b.y == 44, "Host axis order");
    const auto edge = Probe::resolveAxes(16, 16, 31, 2, 1, Probe::Priority::vertical,
                                         [](auto x, auto y) { return x >= 32 || y < 0; });
    check(edge.x == 23 && edge.y == 10, "Both axial margins");
    const auto corner = Probe::resolveAxes(16, 16, 31, 31, 1, Probe::Priority::horizontal, solid);
    check(corner.x == 31 && corner.y == 31, "No diagonal probe");
    const auto stopped = Probe::resolveAxes(14, 14, 33, 44, 1, Probe::Priority::vertical,
                                            [](auto, auto) { return true; });
    check(stopped.x == 14 && stopped.y == 14, "No open destination");
    vortex_test::reject([] { Probe::inset(4, 2); });
    int calls=0;
    check(!Probe::leadingEdge(7,32,8,3,[&](auto,auto side,int span) {
        ++calls; return side!=24 || span!=1;
    }) && calls==1,"Leading edge veto");
    check(Probe::intersectsDiagonal(true,0,24,-2),"Diagonal footprint");
    check(vortex::forwardCrossing({1,1},{1,-1},{0,0},{2,0})==0.5,"Directed crossing");
    vortex::BoxBounds box{{-3,-1},{3,6}};
    check(box.contains({3,6}) && box.overlapsMotion({-8,0},{9,0}) &&
            vortex::crossesClearance(6,-2,2,4,4,1,1),"Local sweep and clearance");
    struct Region { std::vector<unsigned> polygons; };
    const std::array<Region,2> regions{{{{3,4}},{{3}}}};
    const auto located=vortex::locatePolygon(regions,1,[](const auto&,auto id){return id==3;});
    check(located && located->first==1 && located->second==0,"Preferred overlapping region");
    auto links=[](auto node,auto visit) {
        if (!node) {visit(1,1,0.25);visit(2,2,0.25);}
        if (node==2) {visit(0,0,0.25);visit(3,1,0.75);}
    };
    check(vortex::navigation::blockedAlongSegment(3,0,0,links,
        [](auto node,auto edge){return node==2 && edge==3;}),"Nearest connected crossing");
    for (bool lastBlocks:{false,true}) {
        std::vector<std::size_t> crossings;
        const bool blocked=vortex::navigation::blockedAlongSegment(2,0,0,
            [](auto node,auto visit) {
                if (node==0) { visit(0,1,.8); visit(1,1,.2); visit(2,1,.2); }
                else { visit(3,0,.2); visit(4,0,.5); }
            },[&](auto,auto edge) {
                crossings.push_back(edge);
                return lastBlocks && edge==0;
            });
        check(blocked==lastBlocks && crossings==std::vector<std::size_t>{2,4,0},
                "Repeated region, strict progress and last equal crossing");
    }
    const std::array<vortex::Point,3> emitters{{{5,0},{2,2},{1,0}}};
    const auto nearest=vortex::firstSquareEmitter(emitters,0,0,5,
        [](auto point){return std::optional{point};});
    check(nearest.first==emitters.begin()+1 && nearest.second==2,"First eligible emitter");
    const std::uint8_t base[]{1,2,99,3,4,99};
    const std::array<std::pair<int,int>,3> lights{{{0,0},{1,1},{-1,2}}};
    std::vector<std::uint8_t> out;
    vortex::prepareIndexedLightGrid(out,base,2,2,3,1,lights.begin(),lights.end(),
        [](auto p){return p;},[](auto& cell){if (cell>4) return false;cell=0;return true;},
        [](auto cell){return cell+1;});
    check(out==std::vector<std::uint8_t>{0,3,4,5},"Pitched bounded light grid");
}

void flights() {
    using namespace vortex::effects;
    std::vector<DirectedFlight> shots{{10,10,6,{1,1},false,0,2},{20,1,6,{1,0},false,0,2}};
    std::vector<unsigned> order;
    auto guide=[](auto&){};
    auto contact=[&](const auto& shot,auto,auto y) {
        order.push_back(shot.x);
        return y==11 ? FlightContact::stop : FlightContact::pass;
    };
    advanceFlights(shots,1,1,guide,contact);
    check(order==std::vector<unsigned>{20,10,11} && shots[0].x==11 &&
            shots[0].y==10 && shots[0].impact,"Ordered axis veto");
    advanceFlights(shots,2,1,guide,contact);
    check(shots.size()==1 && shots.front().x==23,"Impact retirement");
    // Check both sides of the world range, before and after the contact decision.
    std::vector<DirectedFlight> boundary{{0, UINT32_MAX, 3, {-1, 1}, false, 0, 2}};
    int proposals = 0;
    advanceFlights(boundary, 1, 1, guide, [&](const auto& shot, std::int64_t x, std::int64_t y) {
        if (++proposals == 1) {
            check(shot.x == 0 && x == -1 && y == UINT32_MAX, "Signed proposal before wrapping");
            return FlightContact::pass;
        }
        check(shot.x == UINT32_MAX && y == std::int64_t(UINT32_MAX) + 1, "Second axis sees first commit");
        return FlightContact::stop;
    });
    check(proposals == 2 && boundary[0].y == UINT32_MAX && boundary[0].impact, "No commit after veto");

    ProjectileSlots<RayFlight,2> slots;
    slots.admit(*slots.firstFree(),{2,3,4});
    slots.admit(*slots.firstFree(),{7,0,0});
    struct Hit { double distance; };
    slots.advanceRays([](auto&)->std::optional<RayDisplacement>{return RayDisplacement{{0,1},8};},
        [](auto&,auto,auto,double){return std::optional<Hit>{{2.0}};},
        [](auto index,auto& ray,auto hit) {
            if (index) return true;
            check(hit && ray.x==2 && ray.y==5 && ray.traveled==6,"Continuous contact");
            return false;
        });
    check(slots.size()==1 && *slots.firstFree()==0,"Stable slot reuse");
}
}

int main() {
    try { openings(); sequences(); spatial(); flights(); }
    catch (const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
}
