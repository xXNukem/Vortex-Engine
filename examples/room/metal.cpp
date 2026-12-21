#include "field_scene.h"
#include "grid_scene.h"
#include "light_scene.h"
#include "light_reference.h"
#include "metal_view.h"
#include "room_view.h"
#include <vortex/gpu/indexed_grid_scene.h>

#include <algorithm>
#include <cstdint>
#include <exception>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void require(bool ok,const char* message) {
    if (!ok) throw std::runtime_error(std::string(message)+" "+SDL_GetError());
}
void indexed(SDL_GPUDevice* device) {
    IndexedLightScene scene;
    FieldScene field;
    MetalView standard;
    using namespace vortex::gpu;
    FrameReadback capture(device);
    SceneRenderer target(device,SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    IndexedGridScene spans(device);
    require(spans.replace(3,scene.lighting(),[&](auto shape) {
        return std::optional{scene.material(shape)};
    },scene.material(0),0),"indexed materials");
    const auto check=[&](IndexedLightScene& frame,const auto& expected) {
        require(target.resize(frame.width,frame.height),"indexed frame");
        std::vector<std::uint32_t> pixels;
        require(spans.render(target.colorTarget(),frame.frame,frame.workers,frame.view()) &&
                capture.capture(target.colorTarget(),frame.width,frame.height,pixels),"indexed submit");
        require(pixels==expected,"indexed light pixels");
    };
    for (bool right:{false,true}) {
        scene.prepare(right);
        check(scene,indexedReference(right));
        scene.prepare(right,{nullptr,[](const void*,vortex::Receiver,int,int,unsigned,double u,double) {
            return u<.5 ? 0x804020u : 0x2080ffu;
        }});
        const auto lit=scene.cpu();
        require(lit!=indexedReference(right),"missing indexed gain");
        check(scene,lit);
    }
    std::uint64_t generation{};
    for (unsigned i=0;i<6;++i) {
        field.update(i);
        check(field.indexed,fieldReference(i,true));
        require(standard.draw(field.view,field.style,nullptr,&field.wall)==fieldReference(i,false),"field RGB geometry");
        if (i) require(generation==standard.atlasGeneration(),"light must not invalidate shared sprites");
        generation=standard.atlasGeneration();
    }
    scene.masked = true;
    require(spans.replace(
                3, scene.lighting(), [&](auto shape) { return std::optional{scene.material(shape)}; },
                scene.material(0), 0),
            "masked indexed materials");
    scene.prepare(false);
    check(scene, indexedReference(false));
    for (double t : {0., 1.}) {
        scene.pulse(t);
        check(scene, scene.cpu());
        scene.pulse(t, true);
        check(scene, scene.cpu());
    }
    GridScene grid;
    require(spans.replace(4,grid.tables(),[&](auto slot) {
        return std::optional{grid.image(unsigned(slot))};
    },grid.image(4),0),"tabulated catalog");
    require(target.resize(grid.width,grid.height),"tabulated target");
    for (const bool reverse:{false,true,false}) {
        const auto view=grid.prepare(reverse);
        std::vector<std::uint32_t> pixels;
        require(spans.render(target.colorTarget(),grid.frame,grid.workers,view) &&
                capture.capture(target.colorTarget(),grid.width,grid.height,pixels),"tabulated draw");
        require(pixels==grid.reference(reverse),"tabulated geometry and material");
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
    const vortex::first_person::WallCatalog catalog{&materials};
    catalog.bind(scene.style);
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
    using Art=RoomSettings::Art;
    for (bool vertical:{false,true}) for (auto art:{Art::full,Art::partial,Art::bare}) {
        auto setup=RoomSettings::variant(vertical);
        setup.art=art;
        Room simulation(setup);
        RoomView view(setup);
        MetalView metal;
        for (unsigned tick=0;tick<18;++tick) {
            simulation.advance(tick);
            const auto& cpu=view.draw(simulation);
            const auto& gpu=metal.frame(view,simulation);
            require(cpu.size() == gpu.size(), "backend frame dimensions");
            if (cpu!=gpu) {
                const auto i=std::mismatch(cpu.begin(),cpu.end(),gpu.begin()).first-cpu.begin();
                std::cerr<<"backend mismatch, vertical="<<vertical<<" art="<<int(art)<<" tick="<<tick
                         <<" x="<<i%128<<" y="<<i/128<<" CPU="<<std::hex<<cpu[i]<<" GPU="<<gpu[i]<<'\n';
            }
            if (art==Art::full) require(roomSurfacePixels(gpu,tick,vertical),"device projectile and wall geometry");
            require(cpu==gpu && roomActorPixel(gpu,tick,vertical),"integrated room frame");
            const auto snapshot=gpu;
            require(metal.frame(view,simulation)==snapshot,"repeat device draw");
        }
        simulation.settings.lights=simulation.settings.hud=false;
        require(view.draw(simulation)==metal.frame(view,simulation),"optional passes disabled");
    }
    return 0;
} catch (const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
