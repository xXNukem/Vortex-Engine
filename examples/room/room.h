#pragma once
#include <vortex/audio/mixer.h>
#include <vortex/core/geometry/opening_groups.h>
#include <vortex/core/graphics/cell_light.h>
#include <vortex/world/actor_motion.h>
#include <array>

// Synthetic room in cell coordinates. The two leaves occupy (2,1) and (2,2).
struct Room {
    bool vertical;
    vortex::OpeningGroups doors{2};
    std::vector<int> occupancy = std::vector<int>(15,-1);
    std::array<vortex::GridActorPose,2> actors{{{{1,1}},{{4,1}}}};
    const std::array<vortex::GridPosition,2> leaves{{{2,1},{2,2}}};
    std::array<std::uint8_t,21> ambient{};
    vortex::CellLight light{2.5,1.5,1,1,10,210,90};
    vortex::audio::Mixer sound{{1,0}};

    explicit Room(bool vertical) : vertical(vertical) {
        ambient.fill(10);
        doors.addChain(0,{32,0,false},[](auto i,auto) {
            return vortex::OpeningLink{true,i==0 ? std::optional<std::size_t>{1} : std::nullopt};
        });
        if (!grid().claim(0,actors[0].position) || !grid().claim(1,actors[1].position))
            throw std::invalid_argument("Room spawn occupied");
        sound.setSamples({{{.5f,-.5f}}});
    }

    vortex::ActorGrid grid() { return {5,3,1,occupancy}; }
    auto leaf() const { return doors.at(0).pose(vertical ? vortex::Point{0,32} : vortex::Point{32,0}); }
    void request(bool permitted) {
        if (permitted) { doors.at(0).request(4); sound.play(0); }
    }
    void pulse(int proximity=0) {
        doors.advance(4,[&](std::size_t i) { return grid().occupiedNear(leaves[i],proximity); });
    }
    auto illumination() const {
        std::vector<std::uint8_t> pixels;
        light.bake(pixels,ambient.data(),5,3,7);
        return pixels;
    }
    auto move(unsigned id,int dx,int dy) {
        return grid().move(id,actors.at(id),{dx,dy,1,1,false,dx>0 ? 0u : dx<0 ? 2u : dy>0 ? 1u : 3u},
            [&](auto p,bool,int) {
                if (p.x==1 && p.y==0) return false; // obstacle
                return doors.allows(doors.findLeaf([&](auto i){return p.x==leaves[i].x && p.y==leaves[i].y;}));
            },[](auto,int){return false;},vertical ? vortex::PhaseTrigger::attempt
                                                  : vortex::PhaseTrigger::displacement,3);
    }
    // Scripted orders and access policy; every call is one application tick.
    vortex::ActorContact advance(unsigned tick) {
        auto contact=vortex::ActorContact::none;
        if (tick==0 || tick==8 || tick==9) contact=move(0,1,0).contact;
        if (tick==0) request(contact==vortex::ActorContact::terrain);
        else pulse();
        if (tick==9) {
            light.x=3.5;
            contact=move(1,-1,0).contact;
        }
        if (tick==10) light.enabled=false;
        if (tick==17) contact=move(0,0,-1).contact;
        return contact;
    }
};
