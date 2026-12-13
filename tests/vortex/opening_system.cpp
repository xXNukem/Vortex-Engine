#include "test_check.h"

#include "indexed_column.h"

#include <vortex/render/first_person/raycast/raycast_geometry.h>
#include <vortex/render/first_person/sprites/indexed_panels.h>
#include <vortex/world/opening_passages.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <vector>

namespace {
using namespace vortex;
using namespace vortex::sprites;

using vortex_test::check;
using vortex_test::reject;


using Texture64=std::array<std::uint8_t,4096>;
Texture64 pattern() {
    Texture64 pixels{};
    for (int u=0;u<64;++u)
        for (int v=0;v<64;++v) pixels[u*64+v]=(u*5+v*7)%89;
    return pixels;
}

// Independent inverse mapping. A keyed source texel or the uncovered gap
// must leave the background untouched, even when palette[0] has a colour.
int reference(const Texture64& pixels,int x,int y,int dx,int dy,bool shared,bool open) {
    if (open || dx==32 || dy==32) return 0;
    if ((x>=32-dx+int(shared) && x<32+dx) || (y>=32-dy && y<32+dy)) return 0;
    const int u=x<32 ? x+dx : x-dx;
    const int v=y<32 ? y+dy : y-dy;
    return pixels[64*u+v];
}

void compare(OpeningPose pose,const Texture64& source,bool shared) {
    std::array<Rgb,256> palette{};
    for (int i=0;i<256;++i) palette[i]={std::uint8_t(i),12,33};
    Image image;
    sampleOpeningImage(image,source.data(),palette,pose,shared);
    for (int x=0;x<64;++x) {
        std::vector<first_person::VerticalSpan> spans;
        appendSplitIndexedColumn64(source.data(),x,openingSplit(pose,shared),{},x,32,1,31,32,spans);
        std::array<int, 64> column;
        check(sprite_test::readColumn(spans, column), "invalid split column span");
        for (int y=0;y<64;++y) {
            const int expected=reference(source,x,y,int(pose.offset.x),int(pose.offset.y),shared,pose.passable);
            check(column[y]==(expected ? expected : -1),"split column coverage");
            check(image.indices[y*64+x]==expected && image.texture.pixels[y*64+x].r==expected,
                    "opening image coverage");
        }
    }
}

void splitEndpoints() {
    Texture64 opaque;
    opaque.fill(11);
    const auto source=pattern();
    const OpeningGroup retracted{{32,32,true},{0,1}};
    for (bool shared:{false,true}) {
        compare(retracted.pose(),opaque,shared);
        compare(retracted.pose({9,0}),opaque,shared);
        compare(retracted.pose({0,7}),opaque,shared);
        for (int travel=0;travel<=32;++travel) {
            const OpeningGroup group{{32,unsigned(travel),false},{0,1}};
            compare(group.pose({32,0}),source,shared);
            compare(group.pose({0,32}),source,shared);
            compare(group.pose({15.5,31.75}),source,shared);
        }
    }
    reject([&] {
        openingSplit({0,false,false,{-0.1,0}});
    }, "invalid offset accepted");
}

void chains() {
    std::vector<std::size_t> order;
    const auto link=[&](auto id,auto previous) {
        check(previous==(order.empty() ? std::nullopt : std::optional{order.back()}),"predecessor");
        order.push_back(id);
        return std::optional<std::size_t>{(id+2)%3};
    };
    check(visitOpeningChain(3,0,link)==OpeningChainStatus::cycle &&
            order==std::vector<std::size_t>{0,2,1},"script cycle or visit order");
    order.clear();
    check(visitOpeningChain(2,0,link)==OpeningChainStatus::outOfBounds && order.size()==1,
            "invalid script link delivered");
    order.clear();

    OpeningGroups doors(3,{2,1});
    reject([&] {
        doors.addChain(0,{8,0,false},[](auto,auto){return OpeningLink{true,0};});
    }, "opening cycle accepted");
    check(!doors.bound(0),"failed chain modified binding");
    for (auto head:{0,1}) doors.addChain(head,{8,0,false},[](auto id,auto) {
        if (id==2) return OpeningLink{false,{},OpeningCell{3,5}};
        return OpeningLink{true,2,OpeningCell{int(id),2,{32,0},OpeningAxis::alongX}};
    });
    check(!openingPanel(doors,2) && !doors.bound(2) && doors.near(0,3,5,0) && doors.near(1,3,5,0),
            "mapped passive attachment");
    reject([&] {
        doors.addChain(2,{8,0,false},[](auto,auto){return OpeningLink{false,{},OpeningCell{3,4}};});
    }, "shared attachment remapped");
    check(doors.near(1,3,5,0),"failed attachment edit changed geometry");
    check(doors.request(1,true) && doors.request(1,true,OpeningOrder::close) &&
            doors.pose(1)->closing && doors.pose(1)->travel==2,"ordered close jumped");
    doors.update(1,[](int,int){return false;},[&](OpeningChange event){
        check(event.driven==(event.leaf==1) && event.pose.travel==0,"passive publication");
        order.push_back(event.leaf);
    });
    check(order==std::vector<std::size_t>{1,2},"chain update order");
}

void sharedBank() {
    const auto source=pattern();
    std::array<Rgb,256> palette{};
    Bank bank;
    bank.images.resize(2);
    OpeningImage a(source,palette),b(source,palette);
    const auto draw=[&] {
        a.present(bank,0,{8,false,false,{8,0}});
        b.present(bank,1,{8,false,false,{0,8}});
    };
    draw();
    const auto version=bank.version.value,first=bank.imageRevision(0);
    draw();
    draw();
    check(bank.version.value==version,"two retained openings evicted each other");
    const auto expected=bank.images[1].indices;
    bank.editImage(1).indices.clear();
    draw();
    check(bank.imageRevision(0)==first && bank.images[1].indices==expected,"incorrect slot refresh");
    bank.version.invalidate();
    const auto global=bank.version.value;
    draw();
    check(bank.imageRevision(0)>global && bank.imageRevision(1)>global,"global refresh missed a slot");
}

void grid(bool vertical) {
    const Point offset=vertical ? Point{0,32} : Point{32,0};
    OpeningGroups doors{{4,30,255},{32,0,false},{{2,1,offset},{2,2,offset}}};
    check(doors.atCell(2,2)==1 && !doors.allowsCell(2,1) && doors.allowsCell(3,1),"cell contact");
    check(!doors.request(1,false) && !doors.request(2,true) && !doors.pose(2),"locked/missing leaf");
    std::vector<std::size_t> events;
    const auto observe=[&](OpeningChange event) {
        check(event.driven && doors.pose(event.leaf)->travel==event.pose.travel,"publication order");
        events.push_back(event.leaf);
    };
    check(doors.request(1,true,OpeningOrder::onlyClosed,observe) &&
            !doors.request(0,true,OpeningOrder::onlyClosed),"first order");
    check(events==std::vector<std::size_t>{0,1} && doors.pose(0)->travel==4,"linked first step");
    doors.accrue(281);
    check(!doors.update(4) && doors.update(6) && !doors.update(25) && doors.pose(0)->travel==8,
            "byte clock and discarded overshoot");
    auto source=pattern();
    std::array<Rgb,256> palette{};
    OpeningImage panel(source,palette);
    Bank bank;
    bank.images.emplace_back();
    auto draw=[&](bool open) {
        std::vector<Instance> instances;
        panel.appendGroup(bank,0,doors,1,instances,true);
        check(instances.size()==(open ? 0u : 2u),"group draw count");
        if (!open) {
            check(instances[0].x==2.5 && instances[0].y==1.5 && instances[1].y==2.5,"published centers");
            check(std::any_of(bank.images[0].indices.begin(),bank.images[0].indices.end(),
                                [](auto i){return i!=0;}),"missing image");
        } else {
            check(std::all_of(bank.images[0].indices.begin(),bank.images[0].indices.end(),
                                [](auto i){return i==0;}),"residual endpoint texels");
        }
    };
    draw(false);
    const auto revision=bank.version.value;
    draw(false);
    check(bank.version.value==revision && doors.pose(1)->travel==8,"draw changed state");
    source.fill(11);
    panel.invalidate();
    draw(false);
    check(bank.version.value!=revision && bank.images[0].indices[0]==11,"source refresh");
    bank.editImage(0).indices[0]=0;
    draw(false);
    check(bank.images[0].indices[0]==11,"bank refresh");
    for (int i=0;i<6;++i) doors.update(100);
    draw(true);
    check(doors.allowsCell(2,1) && doors.allowsCell(2,2) && doors.near(0,3,3,1),"linked passage");
    events.clear();
    doors.update(30,[](int x,int y){return x==2 && y==2;},observe);
    check(events.empty() && doors.allowsCell(2,1),"hold by second leaf");
    doors.update(30);
    check(doors.pose(0)->closing && doors.pose(1)->travel==28 && !doors.allowsCell(2,2),"closing contact");
    draw(false);
    check(doors.request(1,true) && !doors.pose(0)->closing && doors.pose(0)->travel==28,"continuous reversal");
    doors.update(30);
    check(doors.pose(0)->passable,"reopened");
    doors.update(30);
    doors.update(30);
    check(doors.request(1,true,OpeningOrder::holdOpen) && doors.pose(0)->passable,"forced hold");
    for (int i=0;i<8;++i) doors.update(30);
    check(!doors.pose(0)->travel && !doors.pose(1)->closing,"fully closed");
}

void projected(bool reverse,bool vertical) {
    // At 2x, the centered unit frame projects to [64,192) x [0,128).
    // Looking from the other side reverses U, with the same depth and V.
    constexpr int unit=65536,scale=2;
    const auto source=pattern();
    const Point offset=vertical ? Point{0,32} : Point{32,0};
    OpeningGroups doors{{8,1},{32,0,false},{{1,0,offset}}};
    const int origin=reverse ? 5*unit/2 : unit/2;
    const int forward=reverse ? -unit : unit;
    const first_person::SegmentView projection{origin,unit/2,forward,0,128,scale,64,31*unit,-unit,unit,unit};
    const IndexedProjection view{origin,unit/2,forward,0,128,64,scale,64,31*unit,unit/2};
    Bank bank;
    std::vector<IndexedBillboard> sprites;
    std::vector<std::uint32_t> wall(256,unit+1);
    wall[75]=unit;
    IndexedPanels layers;
    IndexedSpriteSpans output;
    doors.request(0,true);
    for (int travel:{8,16,24,32,24}) {
        int materials=0;
        layers.prepare({projection,view,bank,sprites,wall},1,
            [&](auto id){return openingPanel(doors,id,true);},[](const auto&){return false;},
            [](const auto& a,const auto& b){return a.depth>b.depth;},
            [&](auto,const auto& panel) {
                ++materials;
                check(panel.crossesCenter && panel.firstDepth==unit,"center hit");
                return IndexedPanelMaterial{source.data()};
            },[](auto,int){return IndexedSpriteStyle{};},[](const auto&){},output);
        check(materials==(travel==32 ? 0 : 1),"open panel resolved a material");
        for (int x=0;x<256;++x) {
            std::array<int, 128> rows;
            check(sprite_test::readColumn(output.columns.at(x), rows), "invalid projected column span");
            for (int y=0;y<128;++y) {
                const int u=reverse ? (191-x)/2 : (x-64)/2;
                const int expected=(x<64 || x>=192 || x==75) ? 0 :
                    reference(source,u,y/2,vertical?0:travel,vertical?travel:0,true,travel==32);
                check(rows[y]==(expected ? expected : -1),"projected orientation, key or depth");
            }
        }
        doors.update(1);
    }
}

void panelHeightLimit() {
    constexpr int unit = 65536;
    constexpr int limit = std::numeric_limits<int>::max() / 2;
    first_person::SegmentView view{0, 0, unit, 0, 8, 1, 2, limit, -unit, unit, unit};
    IndexedPanels layers;
    int emitted = 0;
    auto compose = [&](int numerator) {
        view.heightNumerator = numerator;
        layers.compose(view, {}, 1, [](auto) { return IndexedPanel{{1, 1, 1, -1}, {}}; },
                       [](const auto&) { return false; },
                       [](const auto& a, const auto& b) { return a.depth > b.depth; },
                       [&](auto, const auto& panel, auto) {
                           check(panel.firstHeight == limit && panel.lastHeight == limit, "Panel height");
                           ++emitted;
                       },
                       [](const auto&) {});
    };
    compose(limit);
    try {
        compose(limit + 1);
        check(false, "Overflowing panel accepted");
    } catch (const std::overflow_error&) {
        check(emitted == 1, "Invalid panel emitted");
    }
    compose(limit);
    check(emitted == 2, "Panel scratch unusable after rejection");
}

void gatedClock() {
    using namespace std::chrono_literals;
    using Counter = GatedCounter<std::uint8_t, 1000, 1, 3>;
    constexpr std::chrono::milliseconds firstWrap{253}; // Starts at 3 and ticks once per ms.
    const Counter::Time start{};
    Counter clock(start);
    clock.advance(start + firstWrap);
    check(clock.value()==0,"native counter wrap");
    clock.inhibit(true,start+253500us);
    clock.advance(start+255ms);
    check(clock.value()==0 && !clock.active(),"inhibited additions");
    check(!clock.beginFrame(true,start+255750us) && clock.value()==3,"resume reset");
    check(clock.beginFrame(true,start+256ms) && clock.value()==4,"oscillator phase");
    clock.advance(start);
    clock.advance(start+256500us);
    clock.reset();
    clock.advance(start+257ms);
    check(clock.value()==4,"backwards sample or reset lost fractional phase");
}

void sectors() {
    constexpr OpeningPhases phases{{12,0x400},8,9,10,0x800,true};
    constexpr std::array<int,4> cosine{100,0,-100,0};
    constexpr std::array<unsigned,2> octant{0,0};
    const TabulatedPassages<100,4,2> passages{phases,{40,10,20,6,2,1,5,2},cosine,octant};
    struct Region { std::vector<unsigned> links; OpeningPortal face; };
    std::array<Region,3> regions{{
        {{1},{{0,0},100,30,100,10,0}},
        {{2},{{100,0},4,30,4,10,1}},
        {{},{}}
    }};
    std::vector<std::uint16_t> states{0,0};
    const auto move=[&](Point before,Point desired) {
        return passages.traverse(before,desired,0,regions,states,
            [](const Region& r)->const auto&{ return r.links; },
            [](const Region& r,auto){ return std::optional{r.face}; },[](int angle){return angle==3;});
    };
    auto& face=regions[0].face;
    face.permitted=false;
    const auto locked=move({88,21},{94,21});
    check(locked.denied && locked.movement.position.x==89 && states[0]==0,"locked clearance");
    face.permitted=true;
    const auto approach=move({88,25},{94,25});
    check(!approach.denied && approach.movement.position.x==90 && approach.movement.position.y==23 &&
            states[0]==0x400,"request and guided correction");
    Point actor{96,20};
    passages.constrain(face,{88,20},actor,states,10,true);
    check(actor.x==90 && actor.y==20,"approach clearance");

    struct Face { Point a,b; std::uint16_t material; };
    struct Group { std::size_t stateIndex; std::array<Face,2> faces; };
    const std::vector<Group> groups{{0,{{{{100,30},{100,10},3},{{100,10},{100,30},7}}}}};
    OpeningGeometry geometry;
    const OpeningStateView view{phases,states};
    check(view(groups[0])==1 && !view.sample(2),"missing opening word");
    geometry.update(phases,states,4,{},groups);
    check(states[0]==0x404 && geometry.barriers().size()==1 && geometry.leaves().size()==2 &&
            geometry.leaves()[0].a.y==20 && geometry.leaves()[1].a.y==20,"partial leaf geometry");
    for (bool reverse:{false,true}) for (double y:{15.,25.}) {
        PreparedRayScene scene;
        const Point camera{reverse ? 150. : 50.,y};
        prepareOpeningSurfaces(scene,camera,groups,view);
        const auto hit=castPreparedSceneRay(scene,{reverse ? -1. : 1.,0});
        if (reverse==(y==25))
            check(hit.distance==50 && hit.type==(reverse?7:3) && hit.textureSpan==.5,"visible facing leaf");
        else check(hit.distance>50,"opposite leaf leaked");
    }
    geometry.update(phases,states,4,{},groups);
    check(view(groups[0]) == 0 && geometry.barriers().size()==1 && geometry.leaves().empty() &&
            move({99,20},{101,20}).movement.blocked,"retraction precedes passage");
    geometry.update(phases,states,1,{},groups);
    check(geometry.barriers().empty() && geometry.leaves().empty(),"released barrier");
    check(move({99,20},{107,20}).movement.blocked && states[0]==0x409,"later portal veto");
    const auto crossed=move({99.25,20.25},{100.75,20.25});
    check(crossed.movement.region==1 && crossed.movement.position.x==100.75 &&
            crossed.movement.position.y==20.25 && states[0]==0x40a,"fractional crossing and hold");
    geometry.update(phases,states,2,{},groups);
    check(states[0]==12 && !passages.approach(face,{90,20},{95,20},states),"peak release");
    geometry.update(phases,states,3,{},groups);
    check(!passages.approach(face,{95,20},{90,20},states) &&
            passages.approach(face,{90,20},{96,20},states) && states[0]==0x40a,"directional reopening");
}
} // namespace

int main() {
    try {
        splitEndpoints();
        chains();
        sharedBank();
        panelHeightLimit();
        gatedClock();
        sectors();
        for (bool vertical:{false,true}) {
            grid(vertical);
            projected(false,vertical);
            projected(true,vertical);
        }
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
