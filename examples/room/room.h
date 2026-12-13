#pragma once
#include <vortex/audio/mixer.h>
#include <vortex/core/geometry/opening_groups.h>
#include <vortex/core/graphics/indexed_light_grid.h>
#include <vortex/core/timeline.h>
#include <vortex/effects/ray_projectiles.h>
#include <vortex/world/actor_motion.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

// All distances are in cells. Both scenarios use this map and script.
struct RoomSettings {
    enum class Art { full, partial, bare };
    bool vertical=false;
    vortex::PhaseTrigger gait=vortex::PhaseTrigger::displacement;
    double speed=.5;
    std::uint8_t beacon=175;
    vortex::Rgb trim{210,140,75};
    bool lights=true,projectiles=true,hud=true,audio=true;
    Art art=Art::full;
    static RoomSettings variant(bool vertical) {
        if (vertical) return {true,vortex::PhaseTrigger::attempt,.375,150,{80,155,210}};
        return {};
    }
};

enum class Order { tryDoor,launch,moveBeacon,extinguishBeacon,east,contest,moveLight,lightsOut,north };
struct Room {
    inline static const std::vector<vortex::Segment> walls{
        {{0,0},{5,0}},{{5,0},{5,3}},{{5,3},{0,3}},{{0,3},{0,0}},
        {{1,1},{2,1}},{{2,1},{2,0}},{{1,0},{1,1}}};
    RoomSettings settings;
    vortex::Timeline<Order> script{9,2,{{0,Order::tryDoor},{1,Order::launch},{4,Order::moveBeacon},
        {7,Order::extinguishBeacon},{8,Order::east},{9,Order::east},{9,Order::contest},
        {9,Order::moveLight},{10,Order::lightsOut},{17,Order::north}}};
    vortex::OpeningGroups doors;
    std::vector<int> occupancy;
    std::array<vortex::GridActorPose,2> actors{};
    std::array<std::uint8_t,21> ambient{};
    std::array<vortex::LightEmitter,2> lamps{};
    vortex::IndexedLightField lighting;
    vortex::effects::RayProjectiles<2> shots;
    std::vector<vortex::sprites::Instance> trails;
    vortex::audio::Mixer sound{{2,0}};
    unsigned impacts{},frame{};
    float pcm{};

    explicit Room(bool vertical) : Room(RoomSettings::variant(vertical)) {}
    explicit Room(RoomSettings config) : settings(config) { reset(); }
    void reset() {
        script.reset();
        const auto offset=settings.vertical ? vortex::Point{0,32} : vortex::Point{32,0};
        doors={{4,1},{32,0,false},{{2,1,offset},{2,2,offset}}};
        actors={{{{1,1}},{{4,1}}}};
        occupancy.assign(15,-1);
        for (int id:{0,1}) if (!grid().claim(id,actors[id].position))
            throw std::invalid_argument("Room spawn occupied");
        ambient.fill(10);
        lamps={{{2,1,1,210,90},{0,0,1,settings.beacon,40}}};
        lighting.publish({5,3,7,1,0,0,10},ambient.data(),lamps);
        shots={};
        trails.clear();
        frame=impacts=0;
        pcm=0;
        sound.setSamples({{{.5f,-.5f},1,{}},{{.25f,.125f},1,{}}});
    }
    vortex::ActorGrid grid() { return {5,3,1,occupancy}; }
    auto leaf() const { return doors.pose(0).value(); }
    void request(bool permitted) {
        if (doors.request(0,permitted) && settings.audio) sound.trigger(0,vortex::audio::Trigger::ifIdle);
    }
    void pulse(int proximity=0) {
        doors.update(1,[&](int x,int y){return grid().occupiedNear({x,y},proximity);});
    }
    auto move(unsigned id,int dx,int dy) {
        const auto facing=dx>0 ? 0u : dx<0 ? 2u : dy>0 ? 1u : 3u;
        return grid().move(id,actors.at(id),{dx,dy,1,1,false,facing},[&](auto p,bool,int) {
            return !(p.x==1 && p.y==0) && doors.allowsCell(p.x,p.y);
        },[](auto,int){return false;},settings.gait,3);
    }
    struct Effects : vortex::effects::RayPolicy {
        Room& room;
        vortex::effects::ProjectileImage image(const vortex::effects::RayProjectile& p) const {
            return {p.style+p.phase,p.phase ? .24 : .13};
        }
        void impact(std::size_t,const vortex::effects::RayProjectile&,const vortex::effects::RayContact&) const {
            ++room.impacts;
            if (room.settings.audio) room.sound.play(1);
        }
    };
    // These are game orders. Each system owns its own progression and contacts.
    template<class Allow>
    vortex::ActorContact advance(unsigned tick,Allow allow) {
        auto contact=vortex::ActorContact::none;
        frame=script.sample(tick,[&](Order order) {
            if (!allow(order)) return;
            switch (order) {
            case Order::tryDoor:
                contact=move(0,1,0).contact;
                request(contact==vortex::ActorContact::terrain);
                break;
            case Order::launch:
                if (settings.projectiles) shots.launch({{2.7,1.32,.42},0,settings.speed,2,12,4});
                break;
            case Order::moveBeacon: lamps[1].y=2;break;
            case Order::extinguishBeacon: lamps[1].enabled=false;break;
            case Order::east: contact=move(0,1,0).contact;break;
            case Order::contest: contact=move(1,-1,0).contact;break;
            case Order::moveLight: lamps[0].x=3;break;
            case Order::lightsOut: lamps[0].enabled=false;break;
            case Order::north: contact=move(0,0,-1).contact;break;
            }
        }).frame;
        if (tick) pulse();
        shots.advance({&walls,nullptr,{},.06},trails,Effects{{},*this});
        if (settings.lights) lighting.publish({5,3,7,1,0,0,10},ambient.data(),lamps);
        sound.render(&pcm,1);
        return contact;
    }
    vortex::ActorContact advance(unsigned tick) { return advance(tick,[](Order){return true;}); }
};
