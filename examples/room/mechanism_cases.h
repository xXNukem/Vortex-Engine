#pragma once

#include <vortex/core/geometry/neighborhood.h>
#include <vortex/core/graphics/indexed_overlay.h>
#include <vortex/core/graphics/indexed_text.h>
#include <vortex/core/graphics/texture_animation.h>
#include <vortex/core/math/fixed_point.h>
#include <vortex/core/math/random.h>
#include <vortex/core/timeline.h>
#include <vortex/effects/directed_projectiles.h>
#include <vortex/effects/indexed_starfield.h>
#include <vortex/effects/particle_visuals.h>
#include <vortex/effects/impact_response.h>
#include <vortex/render/first_person/decals/perspective_paint.h>
#include <vortex/effects/sprite_burst.h>
#include <vortex/effects/surface_query.h>
#include <vortex/render/first_person/sprites/image_animation.h>
#include <vortex/render/first_person/sprites/indexed_actors.h>
#include <vortex/world/region_actor.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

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
inline void stageTiming() {
    enum class Part { reveal,read,confirm,done };
    using Gate=vortex::StageGate;
    vortex::Countdown gate(3,vortex::Expiry::belowZero);
    check(!gate.advance(3) && gate.advance(1) && gate.overrun()==1,"strict cue");
    vortex::StageSequence<Part,unsigned> title{Part::done};
    title.start({{Part::reveal,1,Gate::interval,4},{Part::read,1,Gate::interval,2}},Part::done);
    std::vector<Part> entries;
    title.advanceIntervals(4,[&](Part stage){entries.push_back(stage);});
    check(entries==std::vector<Part>{Part::read,Part::done},"cascade cue order");
    title.start({{Part::reveal,2},{Part::read,2,Gate::intervalOnPulse,3,true},
                 {Part::confirm,1,Gate::releaseFirst,5}},Part::done);
    for (bool press:{true,false}) {
        title.awaitPresentation();
        check(!title.advance(5).advanced && title.pending() && !title.time(),"await presentation");
        title.presented();
        check(title.advance(2).advanced && title.advance(1).entered &&
              title.stage()==Part::read && title.index()==1 &&
              !title.advance(1,false).advanced && title.advance(0).advanced &&
              title.frame()==1 && title.advance(9,true,true,true).entered,"scripted reveal and reading");
        check(!title.advance(6,true,true,true).complete && !title.advance(1).advanced,
              "held key must be released");
        const auto answer=title.advance(press?0:5,true,press);
        check(answer.complete && answer.confirmed==press && title.stage()==Part::done,
              "scripted confirmation and timeout");
        title.restart();
    }
}

inline void frameTiming() {
    using Event=vortex::FrameAction;
    for (auto origin:{vortex::IntervalOrigin::publication,vortex::IntervalOrigin::selection}) {
        vortex::PulsedFrames<unsigned> shot;
        shot.start({2,3,origin});
        check(shot.advance(5,true)==Event::publish &&
              shot.advance(0,false)==Event::none &&
              shot.pending()==(origin==vortex::IntervalOrigin::selection) &&
              shot.advance(3,true)==Event::publish && shot.frame()==1 &&
              shot.advance(3,false)==Event::complete,"pulse and tick scheduling");
    }
    double elapsed=0;
    constexpr vortex::TimedFrames signal{3,5,20};
    check(!signal.advance(elapsed,.5) && signal.sample(elapsed).frame==2 &&
          signal.advance(elapsed,.25) && !signal.advance(elapsed,.25),"one-shot clip in seconds");
    vortex::FixedFrameClock transfer;
    check(transfer.takeBounded(8,3,5,0)==1 && transfer.takeBounded(2,3,5,0)==1,
          "bounded update rate");
    vortex::ActiveClock gauges(true,0);
    check(gauges.periods(1,4,true).steps==1 && gauges.periods(8,4,true).steps==2,
          "gauge sampling on absolute tick boundaries");
    const std::uint8_t strip[]{0,1,1,0};
    std::array<std::uint32_t,256> ink{0x111111ff,0x444444ff};
    std::array<std::uint32_t,4> page{};
    vortex::IndexedMaterial{strip,2,2,ink.data()}.writeScrolled(page.data(),2,1);
    check(page==std::array<std::uint32_t,4>{ink[1],ink[0],ink[0],ink[1]},"scroll and publish");
}

inline void presentationTiming() {
    vortex::ActiveClock reset(true,1000);
    check(reset.ready(1000,10) && !reset.ready(1,10) && !reset.ready(10,10) &&
          reset.ready(11,10) && !reset.ready(11,10),"backwards presentation clock");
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
    check(intervals==std::vector<double>{.5,.25,1.} && events==2 && phase == 0,"stop on update boundary");
}

inline void synchronizedAnimation() {
    vortex::sprites::Bank bank{{{{2,2,{{1,0,0},{2,0,0},{3,0,0},{4,0,0}}},0,0,{1,2,3,4}}}};
    bank.images.push_back(bank.images.front());
    vortex::TextureBank source,target;
    source.textures={bank.images[0].texture,bank.images[1].texture};
    source.textures[1].pixels[0].r=9;
    target.textures.push_back(source.textures[0]);
    const auto patch=[](unsigned image) {
        return std::array<vortex::TexturePlacement,1>{{{0,image,0,0}}};
    };
    vortex::TextureAnimation material{2,.25};
    vortex::sprites::SpriteProgram program;
    program.flows.push_back({0,2,1,{{0,0,2},{1,0,2}}});
    program.ranges.push_back({0,{{2,vortex::Playback::loop}}});
    vortex::sprites::SpritePlayback<unsigned> playback{.25};
    vortex::sprites::WrappedHeights lift{.25,1,2,2};
    std::vector<vortex::sprites::Instance> lights{{1,1,0,1,0}};
    for (unsigned frame:{1,0}) {
        playback.update(.25,program,lights,&bank);
        lift.update(.25,lights,[](auto){return true;});
        check(material.update(.25,target,source,patch) && lights[0].image==frame &&
              lights[0].z==frame && target.textures[0].pixels[0].r==(frame ? 9 : 1),
              "synchronized image and material");
        const auto revision=target.revision;
        check(material.update(0,target,source,patch) && revision==target.revision,
              "replaying a material frame changed its revision");
        check(bank.images[0].indices==(frame ? std::vector<std::uint8_t>{3,2,1,4} :
                                              std::vector<std::uint8_t>{3,4,1,2}),"staggered frame edit");
    }
    std::array<unsigned,2> frames{0,1};
    vortex::advanceSampledFrames(frames,[](auto& pose){return vortex::SampledFrame<unsigned>{pose,true,3};});
    check(frames[0]==1 && frames[1]==2,"decisions observe sampled poses");
}
inline void sectorMovement() {
    const std::vector<vortex::Segment> boundary{{{5,-1},{5,3}}};
    const vortex::RegionActorMotion motion{boundary,{.5,0,4}};
    for (bool cross:{false,true}) {
        vortex::RegionActorPose actor{{1,1}};
        const auto step=motion.advance(actor,{5.,vortex::Point{6,1},cross,
            {vortex::PhaseTrigger::attempt,0,5}},[](auto p,std::size_t)->std::optional<vortex::ActorRegion> {
            return vortex::ActorRegion{std::size_t(p.x/3),0};
        });
        check(step.attempted && step.displaced==cross && actor.phase==1 && actor.sector==unsigned(cross)
              && std::abs(actor.position.x-(cross ? 4.5 : 1.))<1e-8,"regional motion, contact, phase");
    }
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
inline void compassAndText() {
    using namespace vortex;
    const auto ray=math::scaleDirection16(4,0,-65536);
    const auto offset=math::projectFixed16(1,ray.y,0,-65536);
    const std::array<std::array<std::uint8_t,2>,4> compass{{{1,2},{3,4},{5,6},{7,8}}};
    std::array<std::uint8_t,6> strip{};
    IndexedTransform t;
    t.flipX=t.flipY=t.columnMajor=t.wrapX=true;
    check(offset.depth==4 && blitIndexed(compass,{int(offset.lateral),0,3,2},strip.data(),
          3,2,3,{0,0,3,2},-1,t) && strip==std::array<std::uint8_t,6>{4,2,8,3,1,7},
          "reflected compass seam");
    std::array<std::uint32_t,256> palette{};
    palette[4]=0x123456ff;
    palette[7]=0x556677ff;
    std::array<std::uint32_t,18> frame{};
    IndexedOverlay panel{frame.data(),6,3,6};
    panel.draw({strip.data(),3,2,palette.data()},2,0);
    math::ByteCycle<2> values{{4,7},0};
    std::array<std::uint8_t,2> glyph{values.next(),values.next()};
    const GlyphRun run{"XX",[&](auto,auto){return BitmapGlyph{{3},{glyph.data(),2,1}};}};
    const TextCanvas<std::uint32_t> caption{frame.data(),6,3,6,palette.data()};
    check(caption.draw(run,{0,2,1},{1,2}).fits && frame[2]==palette[4] && frame[10]==palette[7] &&
          frame[12]==palette[7] && !frame[15],"first caption with overlay");
    check(caption.draw(run,{0,2,1}).fits && frame[16]==palette[4],"full caption");
}
inline void panelOrder() {
    using namespace vortex;
    constexpr int unit=65536;
    const sprites::IndexedProjection camera{0,0,unit,0,256,164,1,176,91*unit,unit/4};
    sprites::IndexedActorLayer layer;
    sprites::Bank bank;
    auto& actorImage=bank.images.emplace_back();
    actorImage.texture.width=actorImage.texture.height=64;
    actorImage.indices.assign(4096,8);
    const sprites::IndexedActorBatch actors{bank,2,{0,4,4},[unit](std::size_t i) {
        return sprites::IndexedActor{{(i?6:3)*unit,0,0,0}};
    }};
    std::array<std::uint8_t,4096> panel{};
    panel.fill(5);
    std::array<std::array<std::uint8_t,1>,1> selectors{};
    std::array<IndexTranslation,1> tables{};
    tables[0][5]=16;
    const auto lighting=IndexedLighting{selectors,tables}.withCells(nullptr,[](const void*,int x,int) {
        return std::uint8_t(x==4 ? 0 : 1);
    });
    std::vector<std::uint32_t> depths(256,4*unit);
    depths[128]++;
    for (bool reverse:{false,true}) {
        std::vector<int> order;
        const sprites::IndexedPanelBatch leaves{-0xba2f,0xb8ba,0xba2f,2,
            [&](auto i)->std::optional<sprites::IndexedPanel> {
                const int z=(i ? -4 : 4)*unit;
                return sprites::IndexedPanel{{z,0,z,unit}};
            },[&](auto id,const auto&) {
                order.push_back(10+int(id));
                return sprites::IndexedPanelMaterial{panel.data(),{},INT32_MAX,1,std::pair{4,0}};
            },1,[&](const auto& a,const auto& b) {
                return reverse ? a.depth<b.depth : a.depth>b.depth;
            },[&](const auto& sprite){order.push_back(int(sprite.placement));}};
        const auto& columns=layer.prepare(camera,depths,lighting,actors,&leaves);
        check(order==(reverse ? std::vector<int>{0,10,1} : std::vector<int>{1,10,0}),"mixed panel order");
        std::vector<int> visible;
        for (int x=0;x<256;++x)
            for (const auto& span:columns[x]) if (span.offset==16) visible.push_back(x);
        check(visible==std::vector<int>{128},"strict panel depth and cell lighting");
    }
}

inline void flightAndBurst() {
    using namespace vortex;
    using namespace vortex::effects;
    TargetLocks<int,1> locks;
    locks.acquire({16,8,2,0,1},LockMode::snap,false,true,std::array<int,1>{2},
                  [](int x){return TargetColumn{x};});
    struct Contacts : DirectedPolicy {
        int stop;
        std::optional<std::size_t> target(const DirectedProjectile&,FlightPoint p) const {
            return p.x>=stop ? std::optional<std::size_t>{0} : std::nullopt;
        }
    };
    const Contacts policy{{},locks.locked(0)};
    DirectedProjectiles<1> flights;
    check(flights.launch({{0,0,9,{1,0},7,2,1}}),"admit directed flight");
    flights.advance(2,1,{},policy);
    check(flights.records().front().impact && flights.records().front().x==1,"stop on target");
    const auto image=[&] {
        unsigned index=0;
        flights.publish(0,[](auto&){return true;},[](auto&){return FlightImages{1};},
                        [&](auto&,unsigned i){index=i;});
        return index;
    };
    const auto firstImage = image();
    check(firstImage == 7 && image() == firstImage, "stable first impact image");
    flights.advance(1,1);
    check(image()==8,"last impact image");
    flights.advance(1,1);
    check(flights.available()==1 && !image(),"release impact");
    {
        auto style = vortex::effects::directedSplash(.25,0,1);
        style.contact.decalChance=1;
        vortex::effects::Limits budget{160,32,true};
        budget.paint.tileWorld=24;
        vortex::effects::System fluid(budget);
        check(style.hit(fluid,{0,0,1},0,3,3,3,44).emitted>0,"contact");
        check(style.burst(fluid,{0,0,1},{1,0},0,33)==76,"release");
        fluid.update(.05,{[](void*, vortex::effects::Vec3, vortex::effects::Vec3)
            -> std::optional<vortex::effects::Impact> {
            return vortex::effects::Impact{{24,0,0},{0,0,1},1,vortex::effects::Surface::Floor};
        },nullptr});
        vortex::perspective::PaintAtlas paint;
        vortex::perspective::Catalog atlas;
        vortex::perspective::Batch marks;
        paint.reset(atlas,32,{{}});
        paint.append(atlas,marks,fluid.decals(),{{0,0,12},0,-.4,320,200,160});
        check(!marks.empty() && !atlas.patches.empty(),"perspective accumulated paint");
    }
    SpriteBurstStyle flash;
    flash.layers.push_back({0,{0,1},{{0,0,.5}}});
    SpriteBurst burstEffect;
    sprites::Bank images;
    images.images.resize(2);
    images.images[0].texture={1,1,{{255,255,255}}};
    images.images[1].texture={1,1,{{255,128,64}}};
    burstEffect.begin(flash,{1,0,0},0,1);
    for (unsigned i:{0,1}) {
        burstEffect.publish(0,images);
        check(burstEffect.objects().size()==1 && burstEffect.objects()[0].image==i,"burst publication");
        burstEffect.advance({}, {.5,0,2},[](auto){return false;});
    }
    check(!burstEffect.active(),"expired burst");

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
}

inline void starsAndMarks() {
    using namespace vortex;
    using namespace vortex::effects;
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
