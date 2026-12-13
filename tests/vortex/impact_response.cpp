#include "vortex/effects/impact_response.h"
#include "static_wall.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <limits>

using namespace vortex::effects;

int main()
{
    ImpactPreset preset;
    preset.minParticles=8; preset.maxParticles=34; preset.hardCap=40;
    preset.speedMin=200;preset.speedMax=500;
    preset.lifetime=.5;preset.gravity=0;preset.horizontalDamping=2.3;
    preset.markSizeMin=10;preset.markSizeMax=20;preset.decalChance=1;
    preset.firstMaterial=2;preset.materialVariants=4;
    DamageEvent event;
    event.point={10,0,128};event.direction={1,0,.1};event.damage=2;
    event.healthBefore=100;event.maximumHealth=100;event.impulse=.2;event.hitCount=1;
    event.seed=0x12345678;
    System low({128,128}), high({128,128}), repeat({128,128});
    const auto rLow=emitImpact(low,event,preset);
    assert(rLow.emitted>0 && rLow.emitted<=preset.hardCap && low.decals().empty());
    event.damage=125;event.healthBefore=40;event.impulse=8;event.hitCount=8;
    event.radiality=.2;
    const auto rHigh=emitImpact(high,event,preset);
    assert(rHigh.severity>rLow.severity);
    assert(rHigh.emitted>=rLow.emitted && rHigh.emitted<=preset.hardCap);
    const auto repeated = emitImpact(repeat, event, preset);
    assert(repeated.emitted == rHigh.emitted);
    assert(repeat.particles().size()==high.particles().size());
    bool differentShades=false;
    const auto first=high.particles().front().material;
    for(std::size_t i=0;i<high.particles().size();++i) {
        const auto& a=high.particles()[i],b=repeat.particles()[i];
        assert(a.point.x==b.point.x && a.velocity.y==b.velocity.y);
        assert(a.material==b.material && a.material>=2 && a.material<6);
        assert(std::abs(a.horizontalDamping-2.3)<1e-12 && a.visualScale>0);
        differentShades|=a.material!=first;
    }
    assert(differentShades);
    // Drag damps motion only after integrating a fixed simulation step.
    const auto vx=high.particles().front().velocity.x;
    high.update(.03,{effect_test::staticWall<30, 4>, nullptr});
    if(!high.particles().empty()) assert(std::abs(high.particles().front().velocity.x)<=
        std::max(std::abs(vx)*2.5,1000.0));
    for(int i=0;i<40;++i) high.update(.03,{effect_test::staticWall<30, 4>, nullptr});
    assert(high.particles().empty());
    assert(!high.decals().empty());
    for(const auto& d:high.decals()) assert(d.material>=2 && d.material<6);

    // On LLP64 the unsigned limit exceeds LONG_MAX. The pool remains bounded.
    System limited({2, 0});
    auto wide = preset;
    wide.minParticles = wide.maxParticles = wide.hardCap = std::numeric_limits<unsigned>::max();
    event.intensity = 3;
    const auto saturated = emitImpact(limited, event, wide);
    assert(saturated.requested == wide.hardCap && saturated.emitted == 2);

    System none;
    event.intensity = 1;
    event.damage=std::numeric_limits<double>::quiet_NaN();
    const auto rejected = emitImpact(none, event, preset);
    assert(rejected.emitted == 0 && none.particles().empty());
}
