#include "vortex/effects/effect_system.h"
#include "vortex/effects/impact_response.h"
#include "vortex/effects/particle_visuals.h"
#include "static_wall.h"
#include <vortex/render/first_person/decals/perspective_paint.h>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <set>
#include <vector>

using namespace vortex::effects;
namespace {
auto coveredTexelCount(const StainLayer& layer) {
    return std::count_if(layer.texels.begin(), layer.texels.end(),
                         [](const auto& texel) { return texel.coverage != 0; });
}
}
int main() {
    // Equal seeds preserve samples, clock and velocities after a unit conversion.
    const auto full=directedSplash(), reduced=directedSplash(.25,8);
    Limits budget{160,512,true};
    System first(budget);
    budget.paint.tileWorld=24;
    System second(budget);
    assert(full.hit(first,{100,32,128},0,4,4,4,11).emitted==
           reduced.hit(second,{25,8,32},0,4,4,4,11).emitted);
    assert(full.burst(first,{100,32,128},{1,0},0,97)==76);
    assert(reduced.burst(second,{25,8,32},{1,0},0,97)==76);
    for (unsigned i=0;i<32;++i) {
        assert(first.particles().size()==second.particles().size());
        for (std::size_t j=0;j<first.particles().size();++j) {
            const auto& a=first.particles()[j];
            const auto& b=second.particles()[j];
            assert(a.material+8==b.material && a.lifetime==b.lifetime && a.velocity.z==4*b.velocity.z);
            assert(a.point.x==4*b.point.x && a.point.y==4*b.point.y && a.point.z==4*b.point.z);
        }
        first.update(1./18,{effect_test::staticWall<120,4>,nullptr});
        second.update(1./18,{effect_test::staticWall<30,4>,nullptr});
    }
    assert(!first.decals().empty() && first.decals().size()==second.decals().size());
    for (std::size_t j=0;j<first.decals().size();++j) {
        const auto& a=first.decals()[j];
        const auto& b=second.decals()[j];
        assert(a.width==96 && b.width==24 && a.tileU==b.tileU && a.tileV==b.tileV);
        for (std::size_t k=0;k<a.stain->texels.size();++k) {
            auto t=a.stain->texels[k], u=b.stain->texels[k];
            assert(t.coverage==u.coverage && t.shade==u.shade && (!t.coverage || t.material+8==u.material));
        }
    }
    vortex::perspective::PaintAtlas paint;
    vortex::perspective::Catalog catalog;
    vortex::perspective::Batch output;
    vortex::perspective::Camera eye({0,8,32},0,0,320,200,160);
    paint.reset(catalog,512,std::vector<vortex::decals::Material>(16));
    paint.append(catalog,output,second.decals(),eye);
    const auto version=catalog.patchRevision;
    assert(!output.empty() && !catalog.patches.empty());
    output.clear();
    paint.append(catalog,output,second.decals(),eye);
    assert(!output.empty() && catalog.patchRevision==version);
    output.clear();
    paint.append(catalog,output,second.decals(),eye,nullptr,nullptr,
                 [](const void*,const Decal&) {return vortex::perspective::PaintWindow{.2,.3,.4,.7};});
    assert(!output.empty() && catalog.patchRevision==version);
    for (const auto& face:output) for (const auto& corner:face.corners) {
        assert(corner.u>=.2 && corner.u<=.4 && corner.v>=.3 && corner.v<=.7);
    }
    output.clear();
    paint.append(catalog,output,second.decals(),eye,nullptr,nullptr,
                 [](const void*,const Decal&) {return vortex::perspective::PaintWindow{0,0,0,0};});
    assert(output.empty() && catalog.patchRevision==version);
    second.clear();
    output.clear();
    paint.append(catalog,output,second.decals(),eye);
    assert(output.empty());
    // Rotating the same face changes the incidence frame, not its paint grid.
    for (double side : {1.,-1.}) {
        Burst drop;
        drop.count=1;
        drop.decalChance=1;
        drop.markSizeMin=drop.markSizeMax=3;
        assert(second.emit(drop)==1);
        second.update(.01,{[](void* context,Vec3,Vec3)->std::optional<Impact> {
            return Impact{{1,2,3},{*static_cast<double*>(context),0,0},9,Surface::Wall,
                          true,{12,0,12},{0,-1,0}};
        },&side});
        assert(second.decals().size()==1 && second.decals()[0].restPoint.x==12);
    }
    System effects({256,256,true});
    DamageEvent event;event.point={100,20,128};event.direction={1,0,0};
    event.damage=10;event.maximumHealth=40;event.healthBefore=35;event.seed=3456;
    ImpactPreset preset;preset.minParticles=40;preset.maxParticles=55;preset.hardCap=64;
    preset.firstMaterial=0;preset.materialVariants=8;preset.backSprayFraction=.55;
    preset.originJitter=9;preset.maxProjectedPixels=5;
    auto response=emitImpact(effects,event,preset);
    assert(response.emitted>=40);
    std::set<std::uint32_t> materials;
    unsigned back=0, front=0, offset=0;
    for (const Particle& p:effects.particles()) {
        materials.insert(p.material);back+=p.velocity.x<0;front+=p.velocity.x>0;
        offset+=std::hypot(p.point.x-event.point.x,p.point.y-event.point.y)>.01;
        assert(p.material<8 && p.maxProjectedPixels==5);
    }
    assert(materials.size()>=4 && back>5 && front>5 && offset>5);
    ParticleVisuals visuals;
    std::vector<ParticleVisualMaterial> visualMaterials(8);
    for(auto& material:visualMaterials) {material.primary={20,110,30};material.shapeVariants=4;}
    visuals.configure(visualMaterials);
    assert(visuals.bank().images.size()==32);
    visuals.update(effects.particles());
    assert(visuals.instances().size()==effects.particles().size());
    std::set<std::size_t> shapes;
    for(const auto& instance:visuals.instances()) {
        shapes.insert(instance.image%4);
        assert(instance.maxProjectedPixels==5);
    }
    assert(shapes.size()==4);
    // Stains are persistent when the optional, finite tile budget is reached.
    System stains({16,2,true});
    Burst b;b.origin={100,10,128};b.direction={1,0,0};b.count=1;
    b.coneRadians=0;b.speedMin=b.speedMax=300;b.gravity=0;
    b.markSizeMin=b.markSizeMax=15;b.decalChance=1;b.seed=8;
    stains.emit(b);stains.update(.10,{effect_test::staticWall<120, 4>, nullptr});
    assert(!stains.decals().empty());
    const auto saved = stains.decals().front().stain;
    assert(saved);
    const auto originalCount = coveredTexelCount(*saved);
    for(int i=1;i<30;++i) {
        b.origin.y=10+i*250;b.seed=8+i;
        stains.emit(b);stains.update(.1,{effect_test::staticWall<120, 4>, nullptr});
    }
    assert(!stains.decals().empty() && stains.decals().size() <= 2);
    assert(stains.decals().front().stain == saved && coveredTexelCount(*saved) == originalCount);
    assert(saved->revision>0);
    // Zero new lifetime decay for existing stains; only level reset clears them.
    for(int i=0;i<100;++i)stains.update(1.0,{});
    assert(!stains.decals().empty() && stains.decals().front().stain == saved);
    stains.clear();assert(stains.decals().empty());
}
