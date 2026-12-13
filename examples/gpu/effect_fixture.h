#pragma once
#include "vortex/gpu/particle_sprites.h"
#include "vortex/render/first_person/decals/decal_material.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

struct EffectFixture {
    using Decal=vortex::effects::Decal;
    using Surface=vortex::effects::Surface;
    using Vec=vortex::effects::Vec3;
    vortex::effects::System simulation{{256,512,true,4096}};
    vortex::gpu::ParticleSprites visuals;
    std::vector<vortex::decals::Material> palette{{{210,72,48},{45,20,91},193},{{20,195,140},{90,65,21},116}};
    std::vector<Decal> marks;
    std::size_t baseCount{};
    int tick{};
    unsigned burstCount=16;
    double door{};
    void init(vortex::sprites::Bank& bank) {
        visuals.install(bank,{{{240,100,212},{150,25,212},5,2,.035,3}});
    }
    void reset(int count,bool sparse=false,bool individual=false) {
        marks.clear();simulation.clear();tick=0;door=0;
        for(int i=0;i<count;++i) {
            Decal d;
            d.material=i%2;d.width=d.height=96;
            d.surface=i%2?Surface::Floor:Surface::Ceiling;
            const int column = i / 8;
            d.point = {48. + 96 * column, double(i % 8 - 4) * 96 + 48, d.surface == Surface::Floor ? 0. : 76.};
            d.normal={0,0,d.surface==Surface::Floor?1.:-1.};
            if(sparse && i>7) d.point.x=-1000-i*96.;
            if(i<2) {
                d.surface=Surface::Wall;d.point={235,-8,33};
                d.normal={i==0?-1.:1.,0,0};d.attached=true;d.restPoint=d.point;
            } else if(i==2 || i==3) {
                d.point={73,19,0};d.surface=Surface::Floor;d.normal={0,0,1};
            } else if(i==4) {
                d.point={87,40,76};d.surface=Surface::Ceiling;d.normal={0,0,-1};
            }
            if(individual && i==5) {
                d.point={114.5,-3,44};d.surface=Surface::Wall;
                double length=std::hypot(78.,55.);
                d.normal={-78/length,55/length,0};d.width=58;d.height=46;
            }
            d.stain=std::make_shared<vortex::effects::StainLayer>();
            auto& layer=*d.stain;
            layer.left=6;layer.top=5;layer.right=25;layer.bottom=27;
            for(int y=5;y<27;++y) for(int x=6;x<25;++x) {
                int dx=x-15,dy=y-15;
                if (dx * dx + dy * dy < 98) {
                    const auto coverage = std::uint8_t(15 + (x * 19 + y * 13) % 239);
                    layer.texels[y * 32 + x] = {d.material, coverage, std::uint8_t((x + y) % 8)};
                }
            }
            ++layer.revision;marks.push_back(std::move(d));
        }
        // The extra rotated mark starts from the first floor sample.
        constexpr std::size_t floorSample = 2;
        if (individual && marks.size() > floorSample) {
            Decal mark = marks[floorSample];
            mark.stain.reset();
            mark.width = 31;
            mark.height = 17;
            mark.rotation = .37;
            mark.point.x += 3;
            mark.variation = 17;
            marks.push_back(std::move(mark));
        }
        baseCount=marks.size();
    }
    static std::optional<vortex::effects::Impact> collide(void*,Vec a,Vec b) {
        if(b.z>=0 || a.z<0) return {};
        double t=a.z/(a.z-b.z);
        return vortex::effects::Impact{{a.x+(b.x-a.x)*t,a.y+(b.y-a.y)*t,0},{0,0,1},1,Surface::Floor};
    }
    void simulate(bool active) {
        if(active && tick%12==0) {
            vortex::effects::Burst b;
            b.origin={72,22,10};b.direction={.3,.15,-1};b.count=burstCount;b.seed=53+tick;
            b.speedMin=55;b.speedMax=90;b.decalChance=1;b.lifetime=.8;
            simulation.emit(b);
        }
        simulation.update(1./60,{collide,nullptr});
        ++tick;
    }
    void gather(std::vector<vortex::sprites::Instance>& objects) {
        objects.resize(8);
        visuals.append(simulation,objects);
        marks.resize(baseCount);
        marks.insert(marks.end(),simulation.decals().begin(),simulation.decals().end());
        if(baseCount>=2) for(int i=0;i<2;++i) marks[i].point.x=marks[i].restPoint.x+door;
    }
    void step(bool active,std::vector<vortex::sprites::Instance>& objects) {
        simulate(active);
        gather(objects);
    }
};
