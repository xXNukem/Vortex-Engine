#pragma once
#include "indexed_scene.h"
#include <vortex/render/first_person/walls/wall_catalog.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

// Both views borrow the same published field for the whole instant. The
// RGB camera looks north toward y=1.75. Its wall and actors never change.
struct FieldScene {
    std::array<std::uint8_t,33> ambient{};
    std::array<vortex::LightEmitter,2> lamps{{{2,1,1,210,90},{6,1,1,210,90}}};
    vortex::IndexedLightField field;
    IndexedLightScene indexed{8};
    vortex::PreparedRayScene geometry;
    vortex::Texture wall{1,1,{{85,0,0}}};
    vortex::PlaneBank planes{{1,1,{{0,85,0}}},{1,1,{{0,0,85}}}};
    vortex::sprites::Bank bank{{{{1,1,{{85,85,85}}},0,1,{1}}}};
    std::vector<vortex::sprites::Instance> actors{{2.5,1.1,.2,.8,0},{6.5,1.1,.2,.8,0}};
    vortex::first_person::SpriteLayer sprites{&bank,&actors};
    vortex::first_person::View view{{4.5,-.5,std::acos(-1.)/2},{32,24,0,1,2,8,1},2,8,
                                    geometry,nullptr,{1,1},150,nullptr,&field};
    vortex::first_person::WallCatalog walls{nullptr,&wall};
    vortex::first_person::SceneStyle style;
    FieldScene() {
        ambient.fill(10);
        for (unsigned y=0;y<3;++y) ambient[y*11+9]=ambient[y*11+10]=255;
        geometry.walls.push_back(vortex::prepareRaySurface({0,1.75},{9,1.75},{4.5,-.5},0,1));
        walls.bind(style);
        style.planes=&planes;
        style.planeRepeat=1;
        style.layers=&sprites;
        style.layerCount=1;
    }
    void update(unsigned step) {
        if (step==1) std::swap(lamps[0],lamps[1]);
        if (step==2) lamps[0].x=3;
        if (step==3) lamps[1].enabled=false;
        if (step==4) lamps[0].enabled=false;
        if (step==5) lamps[0]={4,1,4,147,147};
        field.publish({9,3,11,1,0,0,10},ambient.data(),lamps);
        indexed.prepare(field,1,2,6);
    }
};
