#pragma once
#include <vortex/render/first_person/scene_renderer.h>

// Every wall uses one material, both actors share an image. The same view
// and style are consumed by the standard CPU and device renderers.
struct LightScene {
    vortex::PreparedRayScene geometry;
    vortex::Texture wall{1,1,{{255,0,0}}};
    vortex::PlaneBank planes{{1,1,{{0,255,0}}},{1,1,{{0,0,255}}}};
    vortex::sprites::Bank bank{{{{1,1,{{255,255,255}}},0,1,{1}}}};
    std::vector<vortex::sprites::Instance> actors{{4,2,0,1,0},{4,-2,0,1,0}};
    vortex::first_person::SpriteLayer sprites{&bank,&actors};
    vortex::CellLight light{5,4,8,0,10,210,90};
    vortex::first_person::View view{{},{32,24,1,0,1,16,1},2,16,geometry,nullptr,{1,1},150,&light};
    vortex::first_person::SceneStyle style;
    LightScene() {
        geometry.walls.push_back(vortex::prepareRaySurface({8,-8},{8,8},{0,0},0,1));
        style.wallContext=&wall;
        style.wallMaterial=[](const void* ctx,const vortex::RayHit&) {
            return vortex::first_person::WallSample{static_cast<const vortex::Texture*>(ctx),0,{}};
        };
        style.planes=&planes;
        style.planeRepeat=1;
        style.layers=&sprites;
        style.layerCount=1;
    }
    LightScene(const LightScene&)=delete;
};
