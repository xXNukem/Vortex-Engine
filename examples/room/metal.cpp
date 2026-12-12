#include "indexed_scene.h"
#include "light_scene.h"
#include "light_reference.h"
#include "metal_view.h"
#include "room_view.h"
#include <vortex/gpu/indexed_grid_scene.h>
#include <iostream>

namespace {
void require(bool ok,const char* message) {
    if (!ok) throw std::runtime_error(std::string(message)+" "+SDL_GetError());
}
void indexed(SDL_GPUDevice* device) {
    IndexedLightScene scene;
    using namespace vortex::gpu;
    FrameReadback capture(device);
    SceneRenderer target(device,SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    IndexedGridScene spans(device);
    require(target.resize(scene.width,scene.height) && spans.replace(3,2,[&](auto shape,auto zone) {
        return std::optional{scene.material(shape,zone,nullptr)};
    },scene.material(0,0,nullptr),0),"indexed materials");
    for (bool right:{false,true}) {
        scene.prepare(right);
        require(spans.beginFrame(scene.width,scene.height),"indexed frame");
        scene.planes(nullptr,IndexedGridScene::planeInterval,&spans);
        std::vector<std::uint32_t> pixels;
        require(spans.submit(target.colorTarget(),scene.columns,scene.palette) &&
                capture.capture(target.colorTarget(),scene.width,scene.height,pixels),"indexed submit");
        require(pixels==indexedReference(right),"indexed light pixels");
    }
}
}
int main() try {
    LightScene scene;
    MetalView standard;
    std::uint64_t generation{};
    for (bool right:{false,true}) {
        scene.light.y=right ? -4 : 4;
        require(standard.draw(scene.view,scene.style,nullptr,&scene.wall)==lightReference(right),"standard light pixels");
        require(!right || standard.atlasGeneration()==generation,"sprite atlas generation");
        generation=standard.atlasGeneration();
    }
    vortex::TextureBank materials;
    materials.textures.push_back(scene.wall);
    scene.style.wallContext=&materials.textures[0];
    const auto initial=standard.draw(scene.view,scene.style,&materials);
    vortex::Texture patch{1,1,{{0,255,255}}};
    const vortex::TexturePatch edit{0,&patch,0,0};
    require(materials.applyPatches(&edit,1),"edit resident wall material");
    const auto& changed=standard.draw(scene.view,scene.style,&materials);
    require(changed!=initial,"published material change");
    auto expected=lightReference(true);
    for (auto& pixel:expected) {
        if ((pixel&0x00ffff00)==0) {
            const auto value=pixel>>24;
            pixel=(value<<16)|(value<<8)|255;
        }
    }
    require(changed==expected,"updated resident wall pixels");
    auto bare=scene.style;
    bare.wallMaterial=nullptr;
    bare.planes=nullptr;
    bare.layers=nullptr;
    bare.layerCount=0;
    bare.floorColor=0x304050ff;
    bare.ceilingColor=0x102030ff;
    const auto& plain=standard.draw(scene.view,bare);
    for (unsigned y=0;y<24;++y) for (unsigned x=0;x<32;++x) {
        const auto color=y<10 ? bare.ceilingColor : y>=14 ? bare.floorColor : 0x000000ffu;
        require(plain[y*32+x]==color,"absent materials and default wall resolver");
    }
    indexed(standard.device());
    for (bool vertical:{false,true}) {
        Room simulation(vertical);
        RoomView view;
        MetalView metal{RoomView::wallColor};
        for (unsigned tick=0;tick<18;++tick) {
            simulation.advance(tick);
            const auto& cpu=view.draw(simulation);
            const auto& gpu=view.draw(simulation,[&](const auto& v,const auto& style)->const auto& {
                return metal.draw(v,style);
            });
            require(cpu==gpu && roomActorPixel(gpu,tick,vertical),"integrated room frame");
        }
    }
    return 0;
} catch (const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
