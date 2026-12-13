#include "test_check.h"

#include <vortex/render/first_person/ray_world.h>
#include <vortex/render/first_person/walls/wall_catalog.h>

#include <cmath>
#include <cstdint>
#include <exception>
#include <iostream>
#include <vector>

namespace {
using namespace vortex;
using namespace vortex::first_person;
using vortex_test::check;
using vortex_test::reject;

RayHit center(const View& view) {
    const auto ray=columnRay(view.projection,view.projection.width/2);
    const Point origin{view.camera.x,view.camera.y};
    return view.grid ? view.grid->cast(view.scene,origin,ray,view.grid->backtrack(origin))
                     : castPreparedSceneRay(view.scene,ray);
}
void scene() {
    RayWorld world;
    const CameraPose camera{0,0,0};
    RayViewport viewport{15,8,.5,1,1.2,0,0,{1,1}};
    struct Face { Point a,b; std::uint16_t material; };
    struct Group { std::vector<Face> faces; };
    const std::vector<Group> groups{{{{{3,2},{3,-2},12}}}};
    for (bool force:{false,true}) {
        world.replace([](auto emit) {
            emit({8,5},{8,-5},10);
            emit({5,5},{5,-5},11);
        },force ? RayIndex::forceGrid : RayIndex::automatic);
        auto view=world.prepare(camera,viewport);
        check(bool(view.grid)==force && center(view).type==11 && center(view).world.x==5,"static selection");
        auto doors=world.prepare(camera,viewport,&groups,[](const auto&){return .75;});
        const auto hit=center(doors);
        check(hit.type==12 && hit.world.x==3 && hit.textureSpan==.75,"moving face");
        auto open=world.prepare(camera,viewport,&groups,[](const auto&){return 0.;});
        check(open.scene.dynamicSurfaces.empty() && center(open).type==11,"stationary camera retained moving face");
        auto moved=world.prepare({1,0,0},viewport);
        check(center(moved).distance==4,"stale camera origin");
    }
    reject([&] {
        world.replace([](auto emit){emit({NAN,0},{1,1},2);});
    }, "accepted bad source");
    check(center(world.prepare(camera,viewport)).type==11,"bad replacement lost scene");
    world.replace([](auto emit){emit({4,6},{4,-6},1);});
    const auto fresh=world.prepare(camera,viewport);
    check(center(fresh).type==1 && center(fresh).distance==4 && !fresh.grid,"stale index");
    SceneStyle style;
    TextureBank bank;
    bank.textures.resize(2);
    WallCatalog walls{&bank,nullptr,{},{10,80,40}};
    walls.bind(style);
    RenderBuffers buffers;
    std::vector<std::uint32_t> image;
    check(render(fresh,style,image,buffers) && image.at(4*15+7)==0x0a5028ff,"absent wall fallback");
    bank.textures[1]={1,1,{{30,33,90}}};
    check(render(fresh,style,image,buffers) && image.at(4*15+7)==0x1e215aff,"material replacement");
}
}
int main() try { scene();return 0; }
catch (const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
