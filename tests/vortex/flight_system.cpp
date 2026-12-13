#include "test_check.h"

#include <vortex/effects/directed_projectiles.h>
#include <vortex/effects/particle_visuals.h>
#include <vortex/effects/ray_projectiles.h>
#include <vortex/effects/sprite_burst.h>
#include <vortex/effects/surface_query.h>
#include <vortex/render/first_person/sprites/billboard_query.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

namespace {
using namespace vortex;
using namespace vortex::effects;
using vortex_test::check;
using vortex_test::throws;

void billboards() {
    sprites::Bank bank;
    bank.images.push_back({{4,8,{}},2,4,{}});
    std::vector<sprites::Instance> actors{{1,0,1,2,0},{2,0,1,2,0},{2,0,1,2,0}};
    unsigned queries=0;
    const auto select=[&](const auto& actor,const auto& image,const auto& hit) {
        ++queries;
        check(hit.maskCell(image,8,4)==std::pair{4u,2u},"projected mask cell");
        return actor.x!=1;
    };
    const auto hit=sprites::nearestBillboard(actors,bank,{0,0},{1,0},{1,0},1,3,select);
    check(hit && hit->instance==1 && hit->hit.distance==2 && queries==2,"first solid billboard wins ties");
    check(!sprites::nearestBillboard(actors,bank,{0,0},{1,0},{1,0},1,2,select),"exclusive billboard range");
    const auto minimum = std::numeric_limits<int>::min();
    const sprites::Image mirrored{{4,8,{}}, minimum, minimum, {}};
    const sprites::Instance flipped{1, 0, 1, 2, 0, true, true};
    check(!sprites::intersectBillboard(flipped, mirrored, {0,0}, {1,0}, {1,0}, 1, 3),
          "mirroring off-image anchors stays outside the image");
    const auto nan = std::numeric_limits<double>::quiet_NaN();
    check(!sprites::intersectBillboard(actors.front(), bank.images.front(), {0,0}, {1,0}, {1,0}, nan, 3),
          "invalid elevation cannot produce a mask coordinate");
    const auto offset=sprites::unprojectOffset({12,4},{8,6},4,8);
    check(offset.x==2 && offset.y==-1,"unprojected anchor");
    const sprites::BillboardWindow window{{0,0,0},8,4,1,8};
    check(window.project({1,2}).visibility==sprites::AnchorVisibility::visible &&
          window.project({1,-2}).visibility==sprites::AnchorVisibility::outsideWidth &&
          window.project({8,0}).visibility==sprites::AnchorVisibility::outsideRange,"window half-open edges");
}

struct RayChecks : RayPolicy {
    mutable unsigned contacts{};
    mutable RayContact last{};
    mutable std::vector<RayExit> exits;
    std::optional<RayTarget> candidate;
    std::optional<RayTarget> target(const RayProjectile&,Point,Point,double) const { return candidate; }
    void impact(std::size_t,const RayProjectile&,const RayContact& contact) const {
        ++contacts;
        last=contact;
    }
    void retired(std::size_t,RayExit reason) const { exits.push_back(reason); }
};

void rayFlight() {
    RayProjectiles<1> flights;
    std::vector<sprites::Instance> poses;
    // Distinct static and moving sets coincide at the same depth in this fixture.
    constexpr Segment face{{5, 2}, {5, -2}};
    const std::vector<Segment> walls{face};
    const std::vector<Segment> leaves{face};
    const RayScene scene{&walls,&leaves,Point{0,0},.125,8};
    RayChecks rules;
    check(!flights.launch({{0,0,0},0,-1}) && !flights.size(),"negative step rejected");
    check(flights.launch({{0,0,1},0,2,2,3,4,{.25,.25}})==0 &&
          flights.full() && !flights.launch({{}}),"bounded launch");
    flights.advance(scene,poses,rules);
    check(poses.size()==1 && poses[0].x==2 && poses[0].y==-.25 && poses[0].z==.75 &&
          poses[0].image==4 && !rules.contacts,"launch pose");
    auto invalid=scene;
    invalid.leafView->x=std::numeric_limits<double>::quiet_NaN();
    const bool rejected = throws([&] { flights.advance(invalid,poses,rules); });
    check(rejected && poses.size()==1 && poses[0].x==2 && flights.full(),"invalid scene preserved state");
    flights.advance(scene,poses,rules);
    check(poses[0].x==4 && poses[0].y==-.25/3 && !rules.contacts,"visual convergence");
    rules.candidate=RayTarget{7,1};
    flights.advance(scene,poses,rules);
    check(rules.contacts==1 && rules.last.surface==RaySurface::leaf && rules.last.distance==.875 &&
          poses[0].x==4.875 && poses[0].y==0 && poses[0].z==1 && poses[0].wallImpact &&
          poses[0].image==5 && flights.size()==1,"front leaf wins wall and target ties");
    flights.advance({},poses,rules);
    check(flights.size()==0 && poses[0].image==6 && poses[0].x==4.875 && rules.contacts==1 &&
          rules.exits.back()==RayExit::impactComplete,"last image retained after freeing slot");
    flights.advance({},poses,rules);
    check(poses.empty(),"retired presentation cleared");
    check(flights.launch({{4,0,1},0,1})==0,"slot reused");
    flights.advance({nullptr,&leaves,Point{6,0}},poses,rules);
    check(rules.contacts==2 && rules.last.surface==RaySurface::target && rules.last.target==7 &&
          poses[0].x==5 && poses[0].overlaySpriteAtEqualDepth,"back face ignored and endpoint included");

    // A hit outside an opted-in viewing window is discarded before consequences.
    flights.launch({{0,0,0}});
    RayScene culled;
    culled.window=sprites::BillboardWindow{{2,0,0},8,4};
    flights.advance(culled,poses,rules);
    check(rules.contacts==2 && poses.empty() && rules.exits.back()==RayExit::outsideRange,
          "retirement before consequence");
    flights.launch({{0,0,0},0,1,0});
    flights.advance({},poses,rules);
    check(rules.contacts==3 && !flights.size() && poses.empty(),"instant impact without clip");
    rules.candidate.reset();
    flights.launch({{0,0,0},0,1,5,2});
    flights.advance({},poses,rules);
    check(flights.size()==1 && poses.at(0).x==1,"flight life");
    flights.advance({},poses,rules);
    check(!flights.size() && poses.at(0).x==2 && rules.exits.back()==RayExit::expired,"expiry");
}

void timedAdmission() {
    RayProjectiles<2> flights;
    std::vector<sprites::Instance> poses;
    auto update=[&](double elapsed,bool launch) {
        flights.update(elapsed,1,0,{},poses,RayPolicy{},[&] {
            if (launch) check(flights.launch({{0,0,1},0,1,0,3}).has_value(),"timed admission");
        });
    };
    update(10,true);
    check(poses.size()==1 && poses[0].x==1,"idle launch steps once");
    update(.5,true);
    check(poses.size()==1 && poses[0].x==1 && flights.size()==2,"joining shot waits");
    update(.5,false);
    check(poses.size()==2 && poses[0].x==2 && poses[1].x==1,"shared next tick");
    update(20,true);
    check(poses.size()==1 && poses[0].x==1 && flights.size()==1,"new admission follows catch-up");
    update(0,false);
    check(poses[0].x==1,"no debt from expired sequence");
    update(2,false);
    check(flights.size()==0 && poses.at(0).x==3,"last interval starts at expiry");
    poses.clear(); // A headless host discards the presentation immediately.
    update(.25,true);
    check(flights.size()==1 && poses.empty(),"discarding output cannot change admission timing");
    update(.75,false);
    check(poses.at(0).x==1,"admission shares the final interval");
}

struct Bolt : DirectedProjectile { unsigned id{}; };

void acquisition() {
    TargetLocks<int,2> targets(8);
    constexpr TargetWindow window{16,8,4,2,2};
    const auto sample=[](int x){return TargetColumn{x,true,x!=6,x!=9};};
    auto update=[&](LockMode mode,bool retain,bool step,const std::vector<int>& input) {
        targets.acquire(window,mode,retain,step,input,sample);
    };
    update(LockMode::fixed,false,false,{-1,6,12,16});
    check(targets.column==8 && targets.locked(0)==6 && targets.candidate==12,
          "alignment independent of focus eligibility");
    update(LockMode::track,false,false,{1});
    check(!targets.count() && targets.column==8,"no pulse");
    update(LockMode::track,false,true,{1});
    check(!targets.count() && targets.column==6,"stepped acquisition");
    update(LockMode::track,false,true,{4,15});
    check(targets.column==15 && targets.locked(0)==15,"aligned sample enables final candidate");
    update(LockMode::track,true,false,{0});
    check(targets.column==0 && targets.locked(0)==0,"held focus");
    update(LockMode::fixed,false,false,{15});
    check(targets.column==8 && targets.locked(0)==15,"wrapped alignment");
    update(LockMode::snap,false,false,{2,13});
    check(targets.column==13 && targets.locked(0)==13,"instant acquisition");
    update(LockMode::multiple,false,true,{1,4,9,10});
    check(targets.count()==2 && !targets.candidate && targets.column==8 &&
          targets.locked(0)==10 && targets.locked(1)==4 &&
          targets.locks[targets.recentSlot(0)]==10 && targets.locks[targets.recentSlot(1)]==4,
          "circular placement and resource priorities");
    update(LockMode::multiple,false,false,{1,4});
    check(targets.locked(0)==1 && targets.locks[targets.recentSlot(0)]==4,
          "slot and reverse display order");
    update(LockMode::track,true,true,{});
    check(!targets.count() && !targets.candidate,"stale locks cleared");
}

struct GuidedChecks : DirectedPolicy {
    mutable std::vector<unsigned> guided,targets,impacts;
    void guide(Bolt& bolt) const { guided.push_back(bolt.id); }
    std::optional<std::size_t> target(const Bolt& bolt,FlightPoint) const {
        targets.push_back(bolt.id);
        if (bolt.id==2) return 42;
        return {};
    }
    bool impact(const Bolt& bolt,FlightPoint next,const std::optional<Impact>& wall,
                const std::optional<std::size_t>& target) const {
        impacts.push_back(bolt.id);
        if (bolt.id==2) {
            check(target==42 && !wall,"directed target payload");
            return false;
        }
        check(wall && !target && next.y==2 && bolt.y==1 && bolt.x==2,"second axis contact");
        return true;
    }
};

void directedFlight() {
    using Pool=DirectedProjectiles<2,Bolt>;
    Pool flights;
    const auto max=std::numeric_limits<unsigned>::max();
    check(!flights.launch({{0,0,0,{1,0}}}) &&
          !flights.launch({{0,0,2,{1,0},0,max,2}}) && !flights.revision(),"invalid directed clip");
    unsigned requests=0;
    const auto count=flights.launchBatch(4,[&](unsigned i) {
        ++requests;
        return Pool::Launch{{1,1,10,{1,1},5,2,2,true},{{},i+1}};
    });
    check(count==2 && requests==2 && !flights.available(),"batch capacity");
    const auto revision=flights.revision();
    auto images=[&] {
        std::vector<unsigned> result;
        flights.publish(3,[](const Bolt&){return true;},[](const Bolt& b) {
            return FlightImages{b.id*10,3,1};
        },[&](const auto&,unsigned image) { result.push_back(image); });
        return result;
    };
    check(images().empty(),"deferred first image");
    flights.presented();
    check(images()==std::vector<unsigned>({21,11}) && images()==std::vector<unsigned>({21,11}) &&
          flights.revision()==revision,"repeat publication leaves spatial revision intact");
    const CollisionQuery terrain{[](void*,Vec3,Vec3 to)->std::optional<Impact> {
        if (to.y==2) return Impact{};
        return {};
    }};
    GuidedChecks rules;
    flights.advance(1,1,terrain,rules);
    check(rules.guided==std::vector<unsigned>({1,2}) && rules.targets==std::vector<unsigned>({2,1}) &&
          rules.impacts==std::vector<unsigned>({2,1}) && flights.revision()!=revision,"ordered guide and contact");
    check(flights.available()==1 && images()==std::vector<unsigned>{5},"immediate retirement, clip frame one");
    flights.advance(1,1,terrain,rules);
    check(images().at(0)==5 && rules.guided.size()==2,"held first frame");
    flights.advance(2,1,terrain,rules);
    check(images().at(0)==6 && rules.impacts.size()==2,"held second frame");
    flights.advance(1,1,terrain,rules);
    check(flights.records().empty() && images().empty(),"clip retirement");
    flights.launch({{0,0,2,{1,0}}});
    flights.advance(1,4);
    check(flights.records().at(0).x==4,"integral step");
    flights.advance(1,4);
    check(flights.records().empty(),"predecrement lifetime");
    flights.launch({{0,0,4,{-1,0}}});
    flights.advance(1,1);
    check(flights.records().empty(),"negative position cannot wrap");
}

void spriteEffects() {
    SpriteBurstStyle style;
    style.layers={{0,{0,1},{{0,0,0}}},{1,{2,3},{{1,.5,1}}}};
    style.fragments={{4,0,1}};
    style.releaseImages={2,3};
    style.distance=1;
    style.pulseTicks=3;
    SpriteBurst effect;
    effect.begin(style,{0,0,0},0,1,true,true);
    sprites::Bank bank;
    effect.publish(0,bank);
    check(effect.objects().empty() && effect.pulse()==0,"no bank does not advance");
    bank.images.resize(5);
    for (auto& image:bank.images) image.texture.height=2;
    bank.images[1].texture.height=4;
    effect.publish(0,bank);
    check(effect.objects().size()==1 && effect.objects()[0].image==0,"first frame");
    const auto near=[](Point p){return p.x==1;};
    const SlideSettings body{.5,0,2};
    effect.advance({{{.5,-1},{.5,1}}},body,near);
    effect.publish(0,bank);
    check(effect.objects().size()==3 && effect.objects()[0].height==2 && effect.objects()[1].y==-.5 &&
          effect.objects()[1].image==3 && effect.objects()[2].image==4,"parallel tracks and blocked fragment");
    effect.advance({},body,near);
    effect.publish(0,bank);
    check(effect.objects().size()==1 && effect.objects()[0].image==2 &&
          effect.objects()[0].x==1 && effect.pulse()==0,"release triggers pulse");
    effect.advance({},body,near);
    bank.images.resize(3);
    effect.publish(0,bank);
    check(effect.active() && effect.objects().empty(),"partial bank skips missing image");
    effect.advance({},body,near);
    check(!effect.active() && effect.pulse()==2,"pulse survives final fragment");
    effect.begin(style,{0,0,0},0,1,false);
    effect.advance({},body,near);
    check(!effect.pulse() && effect.active(),"restart does not retrigger unrelated pulse");
    effect.reset();
    check(!effect.active() && effect.objects().empty(),"effect reset");
}

void particles() {
    struct Group { std::array<Segment,2> faces; std::size_t stateIndex{}; };
    const std::vector<Group> groups{{{{{{2,2},{2,0}},{{2,0},{2,2}}}}}};
    std::vector<std::uint16_t> states;
    const std::vector<Segment> walls;
    ParticleWorld surfaces{walls,0,3,[](Point){return true;},&groups,2,
        OpeningStateView{{{8,256},4,4,5},states}};
    const auto collision=surfaces.collision();
    const auto attachment=surfaces.attachments();
    check(!surfaces.resolve(99,{}) && !surfaces.resolve(0,{}) &&
          !surfaces.trace({0,1,1},{4,1,1}),"unbound face");
    states.push_back(0);
    ParticleScene scene({2,2},false);
    Burst jet;
    jet.count=1;
    jet.speedMin=jet.speedMax=4;
    jet.gravity=jet.coneRadians=0;
    jet.decalChance=1;
    check(scene.emit(jet)==0,"disabled scene rejects emission");
    scene.setEnabled(true);
    scene.configure({{{1,2,3},{4,5,6},1}});
    const auto version=scene.visuals().bank().version.value;
    scene.emissionBatch([&](auto& emitter) {
        check(emitter.emitJets({1,1,1},{0,0},0,.01,&jet,1)==1,"fallback jet axis");
    });
    check(scene.visuals().instances().size()==1,"published particle");
    scene.advance(.5,collision,attachment);
    check(scene.particles().empty() && scene.visuals().instances().empty() && scene.decals().size()==1 &&
          scene.decals()[0].attached && scene.decals()[0].point.x==2,"particle deposited on leaf");
    states[0]=1;
    scene.advance(0,collision,attachment);
    check(scene.decals()[0].visible && scene.decals()[0].point.y==.5,"moving face without simulation time");
    states[0]=4;
    scene.advance(0,collision,attachment);
    check(!scene.decals()[0].visible,"fully retracted face");
    states[0]=0;
    scene.advance(0,collision,attachment);
    check(scene.decals()[0].visible && scene.decals()[0].point.y==1,"mark reappears");
    scene.setEnabled(false);
    scene.setEnabled(true);
    check(scene.decals().empty() && scene.visuals().bank().version.value==version,"toggle retains assets only");
}
}

int main() try {
    billboards();
    rayFlight();
    timedAdmission();
    acquisition();
    directedFlight();
    spriteEffects();
    particles();
} catch (const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
