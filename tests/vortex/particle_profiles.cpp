#include <vortex/effects/impact_response.h>
#include <vortex/effects/particle_visuals.h>
#include <vortex/effects/surface_query.h>
#include <vortex/render/first_person/decals/perspective_paint.h>

#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <vector>

using namespace vortex::effects;
namespace {
int checks=0;
#define CHECK(test) do { if (!(test)) { std::cerr<<__LINE__<<" "<<#test<<"\n"; std::exit(1); } ++checks; } while(false)

bool near(double a,double b) { return std::abs(a-b)<1.e-9; }

std::optional<Impact> floorHit(void*,Vec3 a,Vec3 b) {
    if (b.z>a.z) return {};
    if (auto h=horizontalContact(a,b,0,1)) return Impact{h->point,h->normal,7,Surface::Floor};
    return {};
}

Burst drop() {
    Burst p;
    p.origin={48,48,1};
    p.direction={0,0,-1};
    p.coneRadians=0;
    p.count=1;
    p.speedMin=p.speedMax=4;
    p.gravity=0;
    p.lifetime=2;
    p.decalChance=1;
    p.seed=127;
    p.markSizeMin=p.markSizeMax=2;
    return p;
}

void profiles() {
    System system({8,8}), sparks({2,0});
    ContactProfile bounce;
    bounce.mode=ContactMode::bounce;
    bounce.restitution=.5;
    bounce.paint=false;
    bounce.secondary=&sparks;
    bounce.onContact=drop();
    bounce.onContact.seed=0;
    bounce.onContact.count=3;
    bounce.onContact.decalChance=0;
    CHECK(system.emit(drop())==1);
    auto r=system.step(.5,{floorHit,nullptr},bounce);
    CHECK(r.accepted && r.contacts==1 && r.bounces==1 && !r.saturated);
    CHECK(system.particles().size()==1 && system.decals().empty());
    const auto p=system.particles().front();
    CHECK(near(p.point.z,.5+bounce.separation) && near(p.velocity.z,2));
    CHECK(near(p.age,.5) && near(p.lifetime,1.5));
    CHECK(r.emitted==2 && r.rejected==1 && sparks.particles().size()==2);
    CHECK(sparks.particles()[0].age==0 && sparks.particles()[0].velocity.z>0);
    CHECK(sparks.decals().empty());
    auto bad=bounce;
    bad.secondary=&system;
    CHECK(!system.step(1,{},bad).accepted);
    bad=bounce;
    bad.restitution=std::numeric_limits<double>::quiet_NaN();
    CHECK(!system.step(1,{},bad).accepted);
    CHECK(!system.step(0,{},bounce).accepted);
    CHECK(system.particles().front().age==.5);
    system.update(1.5);
    CHECK(system.particles().empty());

    // A solid fragment retains its position until expiry.
    bounce.secondary=nullptr;
    bounce.restSpeed=2.1;
    CHECK(system.emit(drop())==1);
    r=system.step(.5,{floorHit,nullptr},bounce);
    CHECK(r.resting==1 && !r.bounces);
    CHECK(system.particles().front().velocity.z==0);
    CHECK(system.step(.5,{floorHit,nullptr},bounce).contacts==0);
    CHECK(system.particles().front().age==1 && near(system.particles().front().point.z,bounce.separation));
    system.step(1,{floorHit,nullptr},bounce);
    CHECK(system.particles().empty());

    // A repeated zero-time contact must never trap the simulation.
    const auto trapped=[](void*,Vec3 a,Vec3)->std::optional<Impact>{
        return Impact{a,{0,0,1},2,Surface::Other};
    };
    bounce.restSpeed=0;
    bounce.contactLimit=3;
    bounce.restitution=1;
    CHECK(system.emit(drop())==1);
    r=system.step(.5,{trapped,nullptr},bounce);
    CHECK(r.saturated==1 && r.contacts==3 && r.bounces==3);
    CHECK(system.particles().front().lifetime==1.5);

    system.clear();
    auto oblique=drop();
    oblique.direction={3,0,-4};
    oblique.speedMin=oblique.speedMax=5;
    bounce.tangentRetention=.25;
    CHECK(system.emit(oblique)==1);
    r=system.step(.5,{floorHit,nullptr},bounce);
    CHECK(r.bounces==1 && near(system.particles()[0].velocity.x,.75));
    CHECK(near(system.particles()[0].point.x,48+.75+.1875));

    system.clear();
    ContactProfile coating;
    coating.markShape=MarkShape::Drop;
    CHECK(system.emit(drop())==1);
    r=system.step(.5,{floorHit,nullptr},coating);
    CHECK(r.contacts==1 && system.particles().empty());
    CHECK(system.decals().size()==1 && system.decals().front().shape==MarkShape::Drop);
    CHECK(system.decals().front().surfaceId==7);
    system.clear();
    CHECK(system.decals().empty());
}

void cadence() {
    EmissionClock clock;
    System system({2,0});
    const auto p=drop();
    CHECK(clock.emit(system,p,4,.125)==0);
    CHECK(clock.emit(system,p,4,0)==0);
    CHECK(clock.emit(system,p,4,.125)==1);
    const auto seed=system.particles().front().randomState;
    CHECK(clock.emit(system,p,4,.25)==1 && system.particles().back().randomState!=seed);
    CHECK(clock.emit(system,p,400,1)==0);
    system.clear();
    CHECK(clock.emit(system,p,4,.125)==0);
    clock.reset();
    CHECK(clock.emit(system,p,4,.25)==1 && system.particles().front().randomState==seed);
    for (unsigned hz : {18u,60u,144u}) {
        EmissionClock continuous;
        System stream({100,0});
        for (unsigned tick=0;tick<hz;++tick) continuous.emit(stream,p,6,1./hz);
        CHECK(stream.particles().size()==6);
    }
    ParticleScene scene({4,0});
    scene.configure({{{110,170,200},{},1,0}});
    CHECK(scene.emit(p)==1 && scene.visuals().instances().size()==1);
    CHECK(scene.step(.5,{floorHit,nullptr},{}).contacts==1);
    CHECK(scene.visuals().instances().empty());
    scene.setEnabled(false);
    CHECK(!scene.step(1,{},{}).accepted);
}

void paintBudget() {
    System system({1,1,true,2});
    unsigned id=0;
    const CollisionQuery trace{[](void* ctx,Vec3 a,Vec3 b){
        auto hit=floorHit(nullptr,a,b);
        if (hit) hit->surfaceId=*static_cast<unsigned*>(ctx);
        return hit;
    },&id};
    for (id=0;id<3;++id) {
        CHECK(system.emit(drop())==1);
        system.update(.5,trace);
    }
    CHECK(system.decals().size()==2);
    const auto revision=system.decals().front().stain->revision;
    id=0;
    CHECK(system.emit(drop())==1);
    system.update(.5,trace);
    CHECK(system.decals().size()==2 && system.decals().front().stain->revision>revision);
    const auto stats=system.statistics();
    CHECK(stats.rejectedMarks==1 && stats.repaints==1 && stats.peak.tiles==2);
    system.clear();
    CHECK(system.decals().empty() && !system.statistics().peak.tiles);
}
void boundaries() {
    const CollisionQuery floor{floorHit,nullptr};
    auto p=drop();
    p.count=3;
    System none({0,0,true});
    EmissionClock clock;
    CHECK(none.emit(p)==0 && clock.emit(none,p,8,1)==0);
    System one({1,0,true});
    CHECK(clock.emit(one,p,1,.5)==0);
    CHECK(clock.emit(one,p,1,.5)==1 && one.emit(p)==0);
    ContactProfile rest;
    rest.mode=ContactMode::rest;
    rest.secondary=&none;
    rest.onContact=p;
    const auto report=one.step(.5,floor,rest);
    CHECK(report.resting==1 && report.rejected==3 && !report.emitted);
    CHECK(one.decals().empty() && none.particles().empty());
    CHECK(one.step(1,floor,rest).contacts==0 && one.particles().size()==1);
    one.step(.5,floor,rest);
    CHECK(one.particles().empty());

    ParticleScene scene({2,1,true});
    scene.configure({{{20,30,40},{},1,0}});
    CHECK(scene.emit(p)==2 && scene.visuals().instances().size()==2);
    ContactProfile bad;
    bad.secondary=&one;
    bad.onContact.lifetime=-1;
    CHECK(!scene.step(.5,floor,bad).accepted && one.particles().empty());
    CHECK(!scene.step(0,floor,{}).accepted && scene.particles().front().age==0);
    CHECK(scene.step(.5,floor,{}).contacts==2 && scene.decals().size()==1);
    CHECK(scene.emit(p)==2);
    scene.setEnabled(false);
    CHECK(scene.particles().empty() && scene.decals().empty() && scene.visuals().instances().empty());
    CHECK(scene.emit(p)==0);
    scene.setEnabled(true);
    CHECK(scene.emit(p)==2 && scene.visuals().instances().size()==2);
    scene.clear();
    CHECK(scene.particles().empty() && scene.decals().empty() && scene.visuals().instances().empty());
}

void saturation() {
    Limits limits{1,1,true,100};
    limits.atlasTiles=1;
    System small(limits);
    CHECK(small.limits().maxPaintTiles==1);
    limits.atlasTiles=0;
    System none(limits);
    CHECK(none.emit(drop())==1);
    none.update(.5,{floorHit,nullptr});
    CHECK(none.decals().empty() && none.statistics().rejectedMarks==1);
    limits.atlasTiles=SIZE_MAX;
    limits.maxPayloadBytes=sizeof(Particle)+sizeof(Decal)+sizeof(StainLayer);
    System exact(limits);
    CHECK(exact.limits().maxPaintTiles==1);
    for(unsigned n=0;n<4096;++n) {
        auto p=drop();
        p.origin.x+=96*n;
        CHECK(exact.emit(p)==1 && exact.emit(p)==0);
        exact.update(.5,{floorHit,nullptr});
    }
    const auto stats=exact.statistics();
    CHECK(stats.peak.bytes==limits.maxPayloadBytes && stats.rejectedParticles==4096);
    CHECK(stats.rejectedMarks==4095 && stats.current.tiles==1);
    limits.maxPayloadBytes=0;
    CHECK(System(limits).emit(drop())==0);
    for(auto policy:{DecalOverflow::retireOldest,DecalOverflow::reject}) {
        Limits single{2,1};
        single.overflow=policy;
        System marks(single),target({8,0});
        ContactProfile contact;
        contact.secondary=&target;
        contact.onContact=drop();
        contact.onContact.count=3;
        contact.maxSecondaryPerStep=2;
        CHECK(marks.emit(drop()) && marks.emit(drop()));
        const auto report=marks.step(.5,{floorHit,nullptr},contact);
        CHECK(report.emitted==2 && report.rejected==4 && marks.statistics().secondaryRejected==4);
        CHECK(marks.statistics().retiredMarks==(policy==DecalOverflow::retireOldest));
        CHECK(marks.statistics().rejectedMarks==(policy==DecalOverflow::reject));
    }
}

void atlasCapacity() {
    namespace view=vortex::perspective;
    System paint({1,1,true,1});
    auto p=drop();
    p.markSizeMin=p.markSizeMax=12;
    const auto stamp=[&] {
        CHECK(paint.emit(p)==1);
        paint.update(.5,{floorHit,nullptr});
        CHECK(paint.decals().size()==1);
    };
    stamp();
    view::PaintAtlas atlas;
    view::Catalog catalog;
    view::Batch batch;
    const view::Camera eye({0,48,32},0,0,320,200,160);
    const auto rejects=[&](const std::vector<Decal>& marks) {
        const auto revision=catalog.patchRevision;
        try { atlas.append(catalog,batch,marks,eye); }
        catch (const std::length_error&) { return catalog.patchRevision==revision && batch.empty(); }
        return false;
    };
    atlas.reset(catalog,0,{{}});
    atlas.append(catalog,batch,{},eye);
    CHECK(rejects(paint.decals()));
    atlas.reset(catalog,1,{{}});
    atlas.append(catalog,batch,paint.decals(),eye);
    CHECK(!batch.empty() && !catalog.patches.empty());
    const auto revision=catalog.patchRevision;
    batch.clear();
    CHECK(rejects({paint.decals().front(),paint.decals().front()}));
    stamp();
    atlas.append(catalog,batch,paint.decals(),eye);
    CHECK(!batch.empty() && catalog.patchRevision>revision);
    bool overflow=false;
    try { atlas.reset(catalog,std::numeric_limits<std::size_t>::max(),{}); }
    catch (const std::length_error&) { overflow=true; }
    CHECK(overflow);
}

void neutralInput() {
    Spray event;
    event.seed=1234;
    event.strength=.6;
    event.radiality=.8;
    ImpactPreset preset;
    System a({9,8}),b({9,8});
    const auto first=emitSpray(a,event,preset);
    const auto second=emitSpray(b,event,preset);
    CHECK(first.requested>9 && first.emitted==9 && second.emitted==9);
    CHECK(a.decals().empty() && b.decals().empty());
    for (unsigned i=0;i<first.emitted;++i) {
        CHECK(a.particles()[i].randomState==b.particles()[i].randomState);
        CHECK(a.particles()[i].velocity.x==b.particles()[i].velocity.x);
    }
    a.clear();
    event.strength=1.1;
    CHECK(emitSpray(a,event,preset).emitted==0 && a.particles().empty());
    event.strength=std::numeric_limits<double>::quiet_NaN();
    CHECK(emitSpray(a,event,preset).emitted==0 && a.particles().empty());
}
}
int main() {
    profiles();
    cadence();
    paintBudget();
    boundaries();
    saturation();
    atlasCapacity();
    neutralInput();
    std::cout<<checks<<" particle checks passed\n";
}
