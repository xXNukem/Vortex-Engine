#include "room_view.h"
#include "mechanism_cases.h"
#include <vortex/world/navigation.h>
#include "light_scene.h"
#include "indexed_scene.h"
#include "light_reference.h"
#include <vortex/core/graphics/indexed_layers.h>
#include <vortex/audio/channel_pair.h>
#include <iostream>

namespace {
void require(bool ok,const char* message) {
    if (!ok) throw std::runtime_error(message);
}
void roomCase(bool vertical,unsigned draws) {
    Room r(vertical);
    RoomView observer;
    std::array<std::uint8_t,4096> source;
    source.fill(1);
    std::array<vortex::Rgb,256> palette{};
    palette[1]={200,100,50};
    vortex::sprites::Bank bank;
    bank.images.emplace_back();
    vortex::sprites::OpeningImage panel(source,palette);
    auto move=[&](unsigned id,int dx,int dy) {
        const auto result=r.move(id,dx,dy);
        for (unsigned i=0;i<draws;++i) observer.draw(r);
        const auto& actor=r.actors[id];
        require(result.pose.position.x==actor.position.x && result.pose.position.y==actor.position.y &&
                result.pose.heading==actor.heading && result.pose.phase==actor.phase,"published actor pose");
        return result.contact;
    };
    require(move(0,1,0)==vortex::ActorContact::terrain && r.actors[0].phase==unsigned(vertical),"blocked pose");
    r.request(false);
    require(!r.leaf().travel && r.occupancy[6]==0,"permission denied");
    r.request(true);
    for (unsigned n=1;n<=8;++n) {
        const auto pose=r.leaf();
        require(pose.travel==4*n && pose.passable==(n==8),"opening endpoint");
        require((vertical ? pose.offset.y : pose.offset.x)==pose.travel,"leaf displacement");
        panel.present(bank,0,pose,true);
        const auto revision=bank.version.value;
        panel.present(bank,0,pose,true);
        require(bank.version.value==revision,"unchanged panel residency");
        for (int y=0;y<64;++y) for (int x=0;x<64;++x) {
            const bool solid=panelReference(x,y,pose.travel,vertical);
            require(bool(bank.images[0].indices[64*y+x])==solid &&
                    bank.images[0].texture.pixels[64*y+x].r==(solid ? 200 : 0),"visible split coverage");
        }
        if (n<8) r.pulse();
    }
    r.pulse(1);
    require(r.leaf().travel==32 && !r.grid().claim(1,{1,1}),"nearby actor holds opening and owns its cell");
    require(move(0,1,0)==vortex::ActorContact::none && r.occupancy[7]==0 && r.occupancy[6]==-1,"first passage");
    r.pulse();
    require(r.leaf().travel==32,"first leaf holds");
    require(move(0,0,1)==vortex::ActorContact::none,"second leaf passage");
    r.pulse();
    require(r.leaf().travel==32,"second leaf holds");
    move(0,1,0); move(0,0,-1);
    require(move(1,-1,0)==vortex::ActorContact::occupied && r.occupancy[8]==0,"second actor occupied");
    r.pulse();
    require(r.leaf().travel==28 && !r.leaf().passable,"closing barrier");
    r.request(true);
    require(r.leaf().travel==28,"continuous reversal");
    r.pulse(); r.pulse();
    require(move(0,-1,0)==vortex::ActorContact::terrain,"blocked again");
    require(move(0,0,-1)==vortex::ActorContact::none,"continue beyond door");
    Room diagonal(vertical);
    require(diagonal.move(0,-1,0).completed==1,"free axis");
    require(diagonal.move(0,1,-1).contact==vortex::ActorContact::terrain &&
            diagonal.occupancy[5]==0 && diagonal.occupancy[6]==-1,"axis rollback");
}
void sequenceCase() {
    for (bool vertical:{false,true}) {
        for (unsigned draws:{0,1,3}) {
            Room room(vertical);
            RoomView observer;
            for (unsigned tick=0;tick<18;++tick) {
                const auto contact=room.advance(tick);
                const unsigned travel=tick<8 ? 4*(tick+1) : tick==8 ? 32 : tick<17 ? 4*(16-tick) : 0;
                const int cell=tick<8 ? 6 : tick==8 ? 7 : tick==17 ? 3 : 8;
                require(room.leaf().travel==travel && room.leaf().passable==(travel==32),"sequence passage");
                require(room.occupancy[cell]==0 && room.occupancy[9]==1,"sequence occupancy");
                const auto expected=tick==0 ? vortex::ActorContact::terrain :
                                    tick==9 ? vortex::ActorContact::occupied : vortex::ActorContact::none;
                require(contact==expected,"sequence contact");
                const unsigned phase=(unsigned(vertical)+(tick>=8)+(tick>=9)+(tick>=17))%3;
                require(room.actors[0].phase==phase,"sequence movement phase");
                require(room.illumination()[7]==(tick<9 ? 210 : tick==9 ? 90 : 10),"sequence light");
                std::vector<std::uint32_t> first;
                for (unsigned i=0;i<draws;++i) {
                    const auto& pixels=observer.draw(room);
                    require(roomActorPixel(pixels,tick,vertical),"rendered integrated actor pose and light");
                    if (i) require(pixels==first,"repeated drawing");
                    else first=pixels;
                }
            }
        }
    }
}
void navigationCase() {
    const std::array<std::vector<vortex::navigation::PositionedLink<int>>,3> links{{
        {{1,1,1}},{{2,5,5}},{}
    }};
    const auto next=vortex::navigation::nextWaypoint(3,0,2,0,3,
        [&](auto n)->const auto&{return links[n];},[](auto link){return link;},
        [](int a,int b){return std::abs(a-b);},[](auto){return true;});
    require(next && next->region==1 && next->point==5,"next portal after near transition");
    vortex::FramePlayback play;
    for (int run=0;run<2;++run) {
        require(play.advance(3,2.95,.1).complete && !play.advance(3,0).complete &&
                !play.advance(3,.1).complete,"one completion");
        play.reset();
    }
    for (bool block:{false,true}) {
        std::vector<int> crossed;
        auto hit=vortex::navigation::blockedAlongSegment(2,0,0,[](auto node,auto visit) {
            if (node==0) {visit(1,1,.2);visit(2,1,.8);}
            else visit(3,0,.5);
        },[&](auto,auto edge){crossed.push_back(edge);return block && edge==2;});
        require(hit==block && crossed==std::vector<int>{1,3,2},"third crossing");
    }
}
void regionCase() {
    struct Location { int sector; };
    int commits=0,last=-1,queries=0;
    auto run=[&](bool cross,int correction) {
        return vortex::placeInRegions(6,0,cross,[&](int p,int)->std::optional<Location> {
            ++queries;
            if (p<0) return {};
            return Location{p/5};
        },[&](int,int){return correction;},[&](int p,Location location){++commits;last=location.sector*10+p;});
    };
    require(!run(false,0) && queries==1,"sector veto before object correction");
    require(run(true,11) && last==31 && queries==3,"relocate after object");
    require(!run(true,-1) && commits==1,"invalid corrected region");
}
void lightCase() {
    Room r(false);
    const auto row=[&] {
        const auto cells=r.illumination();
        return std::vector<std::uint8_t>(cells.begin()+5,cells.begin()+10);
    };
    require(row()==std::vector<std::uint8_t>{10,90,210,90,10},"pitched indexed light");
    r.light.x+=1;
    require(row()==std::vector<std::uint8_t>{10,10,90,210,90},"moving indexed light");
    r.light.x=-.5;
    require(row()==std::vector<std::uint8_t>{90,10,10,10,10} && r.light.sample(.5,1.5)==90,
            "off-grid emitter reaches the border");
    r.light.enabled=false;
    require(r.illumination()==std::vector<std::uint8_t>(15,10),"restore ambient");
    IndexedLightScene indexed;
    for (bool right:{false,true}) {
        indexed.prepare(right);
        require(indexed.cpu()==indexedReference(right),"indexed light pixels");
    }
    LightScene s;
    vortex::first_person::RenderBuffers buffers;
    std::vector<std::uint32_t> image;
    for (bool right:{false,true}) {
        s.light.y=right ? -4 : 4;
        require(vortex::first_person::render(s.view,s.style,image,buffers),"CPU light draw");
        require(image==lightReference(right),"standard light pixels");
    }
}
void layersCase() {
    vortex::IndexedLayers layers(2);
    std::array<std::uint32_t,256> palette{};
    palette[1]=7; palette[2]=9;
    std::vector<std::uint32_t> base{1,2,3,4,5},frame=base;
    std::array<int,2> at{-1,1};
    std::array<bool,2> shown{};
    int redraws=0;
    auto set=[&](int i) {
        layers.set(i,{at[i],0,3,1},0,std::array<int,1>{i},[&](auto& pixels) {
            ++redraws; pixels={std::uint8_t(i+1),0,std::uint8_t(i+1)};
        });
        shown[i]=true;
    };
    auto check=[&](bool changed) {
        auto expected=base;
        for (int i=0;i<2;++i) if (shown[i]) for (int offset:{0,2}) {
            int x=at[i]+offset;
            if (x>=0 && x<5) expected[x]=palette[i+1];
        }
        require(layers.repaint(5,1,palette,base,frame)==changed && frame==expected,"retained composition");
    };
    set(0);set(1);check(true);set(1);check(false);
    require(redraws==2,"no source redraw");
    at[0]=1;set(0);check(true);at[1]=2;set(1);check(true);
    for (int i:{1,0}) { shown[i]=false;layers.hide(i);check(true); }
}
void audioCase() {
    vortex::ActiveClock clock(true,10);
    require(clock.sample(20)==10,"active elapsed");
    clock.focus(false,25);
    require(clock.sample(200)==0,"paused");
    clock.focus(true,950);
    require(clock.sample(953)==3,"resume excludes inactive interval");
    vortex::audio::ChannelPair channels({1,0});
    channels.setSamples({{{.4f,.5f,.6f}},{{.9f,.2f}},{{-.5f}}});
    channels.replace(0,0); channels.replace(1,1);
    float value{};
    channels.render(&value,1);require(value==1.f,"saturated sum");
    channels.replace(1,2);channels.render(&value,1);require(value==0.f,"independent playheads");
    channels.replace(1,{});channels.render(&value,1);require(value==.6f,"unaffected channel tail");
}
}
int main(int argc,char** argv) try {
    const std::string name=argc==2 ? argv[1] : "";
    if (name=="lateral" || name=="vertical") for (unsigned draws:{0,1,4}) roomCase(name=="vertical",draws);
    else if (name=="combined") sequenceCase();
    else if (name=="navigation") navigationCase();
    else if (name=="regions") {regionCase();room_test::sectorMovement();}
    else if (name=="neighborhoods") room_test::neighborhoods();
    else if (name=="timing") room_test::timing();
    else if (name=="effects") room_test::leavesAndMarks();
    else if (name=="lighting") lightCase();
    else if (name=="layers") layersCase();
    else if (name=="audio") audioCase();
    else return 2;
    return 0;
} catch (const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
