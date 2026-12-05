#include "vortex/effects/effect_system.h"
#include "vortex/effects/impact_response.h"
#include "vortex/effects/particle_visuals.h"
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <set>
using namespace vortex::effects;
namespace {
std::optional<Impact> hit(void*,Vec3 a,Vec3 b) {
    if(a.x>=120 || b.x<120)return {};
    const double t=(120-a.x)/(b.x-a.x);
    return Impact{{120,a.y+(b.y-a.y)*t,a.z+(b.z-a.z)*t},{-1,0,0},4,Surface::Wall};
}
unsigned filled(const StainLayer& l) {unsigned n=0;for(auto& t:l.texels) n+=t.coverage!=0;return n;}
}
int main() {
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
    stains.emit(b);stains.update(.10,{hit,nullptr});
    assert(!stains.decals().empty());
    auto saved=stains.decals()[0].stain;
    const auto c=filled(*saved);
    for(int i=1;i<30;++i) {
        b.origin.y=10+i*250;b.seed=8+i;
        stains.emit(b);stains.update(.1,{hit,nullptr});
    }
    assert(stains.decals().size()<=2 && stains.decals()[0].stain==saved && filled(*saved)==c);
    assert(saved->revision>0);
    // Zero new lifetime decay for existing stains; only level reset clears them.
    for(int i=0;i<100;++i)stains.update(1.0,{});
    assert(stains.decals()[0].stain==saved);
    stains.clear();assert(stains.decals().empty());
}
