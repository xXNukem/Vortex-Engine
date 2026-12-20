#include <vortex/render/first_person/scene.h>
#include <vortex/world/level_validation.h>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
namespace a=vortex::animation;
namespace p=vortex::perspective;
void check(bool value,int line) {
    if (!value) throw std::runtime_error("Sequence contract at line "+std::to_string(line));
}
#define EXPECT(...) check((__VA_ARGS__),__LINE__)
template<class F> void reject(F run) {
    try { run(); } catch (const std::logic_error&) { return; }
    throw std::runtime_error("Expected invalid sequence");
}
void clocks() {
    using namespace a;
    const auto nan=std::numeric_limits<double>::quiet_NaN();
    reject([]{ Clip c({}); });
    reject([]{ Clip c({{4,0}}); });
    reject([&]{ interval(nan); });
    reject([]{ interval(-1); });
    const Clip still({{1}});
    EXPECT(!still.animated() && still.sample(1000).image==1);
    reject([&]{still.sample(-1);});
    reject([&]{still.sample(nan);});
    reject([&]{still.select(1);});
    EXPECT(interval(10)==100000);
    std::vector<Frame> pair{{8,100000},{7,200000}};
    Clip c(pair);
    EXPECT(std::abs(c.duration()-.3)<1e-14);
    EXPECT(c.sample(.09999).frame==0 && c.sample(.1).image==7 && c.sample(.3).frame==0);
    EXPECT(c.seek(1).frame==1 && c.seek(0).frame==0);
    EXPECT(std::isfinite(c.sample(1e300).progress));
    EXPECT(tickFrame(UINT64_MAX,7,1,1)==(UINT64_MAX%7+1)%7);
    EXPECT(direction(-.25,8)==6 && direction(1,8)==0);
    EXPECT(phaseFor(4,2)==phaseFor(4,2) && phaseFor(4,2)!=phaseFor(4,3));
    EXPECT(progressFrame(1,10)==9 && progressFrame(.4,10)==4);
    Options o;
    o.mode=Mode::once;
    Clip once(pair,o);
    Player shot(once);
    EXPECT(!shot.advance(.1).complete);
    EXPECT(shot.advance(.2).complete && shot.paused() && shot.current().image==7);
    shot.restart();
    EXPECT(shot.current().image==8 && shot.advance(1e90).complete);
    o.mode=Mode::pingPong;
    EXPECT(Clip(pair,o).sample(.3).frame==0);
    std::vector<Frame> frames{{5},{6},{7},{8}};
    const Clip bounce(frames,o);
    unsigned wanted[]{0,1,2,3,2,1,0};
    for (unsigned i=0;i<7;++i) EXPECT(bounce.sample(.1*i).frame==wanted[i]);
    EXPECT(bounce.sample(.4).returning);
    o.reverse=true;
    EXPECT(Clip(frames,o).sample(0).frame==3);
    o={};
    o.mode=Mode::random;
    o.seed=21;
    const Clip first(frames,o),second(frames,o);
    unsigned seen=0;
    for (int i=0;i<4;++i) {
        seen|=1u<<first.sample(i*.1).frame;
        EXPECT(first.sample(i*.1).frame==second.sample(i*.1+.4).frame);
    }
    EXPECT(seen==15);
    o.mode=Mode::manual;
    const Clip manual(frames,o);
    Player player(manual);
    player.select(2);
    EXPECT(player.advance(13).frame==2);
    player.step(true); EXPECT(player.current().frame==1);
    player.step(); EXPECT(player.current().frame==2);
    player.seek(.99); EXPECT(player.current().frame==3);
    o={};
    o.speed=0;
    o.start=2;
    EXPECT(Clip(frames,o).sample(90).frame==2);
    o.speed=2;
    o.phase=.25;
    EXPECT(Clip(frames,o).sample(.05).frame==0);
    o.start=0;
    o.phase=0;
    o.autoplay=false;
    const Clip slow(frames,o);
    Player active(slow),offset(slow,.5);
    EXPECT(active.paused() && active.current().frame!=offset.current().frame);
    active.play(); EXPECT(active.advance(.05).frame==1);
    active.pause(); EXPECT(active.advance(.3).frame==1);
    active.play(); EXPECT(active.advance(.05).frame==2);
    o.speed=nan;
    reject([&]{Clip bad(frames,o);});
    Clip longClip(std::vector<Frame>(65536,{1,1000}));
    EXPECT(longClip.sample(65.535).frame==65535);
    reject([]{ Clip c(std::vector<Frame>(65537)); });
    const Clip ten(frames);
    for (int hz:{18,30,60,120,144,240}) {
        Player test(ten);
        int transitions=0;
        for (int i=1;i<=hz*600;++i) {
            const auto prior=test.current().frame;
            auto sample=test.advance(1./hz);
            EXPECT(sample.frame==unsigned((10*i/hz)%4));
            transitions+=prior!=sample.frame;
        }
        EXPECT(transitions==6000 && test.current().progress==0);
    }
}
void surfaces() {
    auto clip=std::make_shared<const a::Clip>(std::vector<a::Frame>{{0},{1}});
    p::SceneData data;
    auto& atlas=data.atlas;
    auto m=atlas.append({2,1,{{255,0,0},{0,255,0}}},{0,1});
    auto n=atlas.append({1,1,{{0,0,255}}});
    const auto* pixels=atlas.rgba.data();
    data.tracks.emplace(1,p::Track{clip,{m,n},0,true});
    data.tracks.emplace(2,p::Track{clip,{m,n},.5,true});
    p::Batch fixed(1000),moving(1);
    const auto key=[](const p::Quad& q){return q.tag;};
    for (auto& q:fixed) q.tag=1;
    moving[0].tag=2;
    p::AnimationBatch batch;
    batch.bind(data.tracks,fixed,moving,key,key);
    EXPECT(batch.publish(fixed,moving,atlas,0));
    EXPECT(fixed.front().tile.width==2 && moving[0].tile.width==1);
    EXPECT(!(atlas.sample(fixed.front().tile,.1,.1)&255));
    EXPECT(!batch.publish(fixed,moving,atlas,.01));
    EXPECT(batch.publish(fixed,moving,atlas,.1));
    for (auto& q:fixed) EXPECT(q.tile.start==n.start);
    EXPECT(moving[0].tile.width==2 && atlas.rgba.data()==pixels && atlas.selectionRevision==2);
    EXPECT(batch.publish(fixed,moving,atlas,.1,{1,0}));
    batch.bind({},fixed,moving,key,key);
    EXPECT(!batch.publish(fixed,moving,atlas,2));
    std::map<std::uint64_t,double> phases{{12,.75}};
    EXPECT(p::resolve(*clip,0,0,12,1,{0,0,&phases}).frame==1);
    EXPECT(p::resolve(*clip,0,.5,12,1,{0,0,&phases}).frame==0);
    data.tracks.at(2).control=1;
    batch.bind(data.tracks,fixed,moving,key,key);
    batch.publish(fixed,moving,atlas,.1,{1,1});
    EXPECT(moving[0].tile.start==n.start && fixed[0].tile.start==n.start);
    vortex::world::Mechanisms doors;
    p::Scene view;
    data.fixed=fixed; data.bindings[1]=1;
    view.bind(data);
    view.sync(data,doors,p::Camera({},0,0,320,200,160));
    view.sampleAnimations(data,.1);
    EXPECT(view.fixed.front().tile.start==n.start);
    view.bind({});
    EXPECT(view.fixed.empty() && view.actors.empty());
}
}
int main() {
    clocks();
    surfaces();
    std::cout<<"Image playback, masks, sprites and bindings passed\n";
}
