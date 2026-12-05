#include "vortex/effects/effect_system.h"

#include <cassert>
#include <cmath>
#include <cstdint>
#include <optional>

using namespace vortex::effects;

namespace {
std::optional<Impact> floorHit(void*, Vec3 a, Vec3 b)
{
    if (a.z>0 && b.z<=0) {
        const double fraction=a.z/(a.z-b.z);
        return Impact{{a.x+(b.x-a.x)*fraction,a.y+(b.y-a.y)*fraction,0},{0,0,1},17,Surface::Floor};
    }
    return {};
}

std::optional<Impact> wallHit(void*, Vec3 a, Vec3 b)
{
    if (a.x<20 && b.x>=20) {
        const double fraction=(20-a.x)/(b.x-a.x);
        return Impact{{20,a.y+(b.y-a.y)*fraction,a.z+(b.z-a.z)*fraction},{-1,0,0},42,Surface::Wall};
    }
    return {};
}
}

int main()
{
    System effects({4,3});
    Burst burst;
    burst.count=10;burst.seed=1234;burst.origin={0,0,10};
    burst.direction={1,0,0};burst.coneRadians=0;burst.speedMin=burst.speedMax=100;
    burst.gravity=0;burst.lifetime=2;burst.decalChance=1;burst.material=8;
    assert(effects.emit(burst)==4 && effects.particles().size()==4);
    for (const auto& particle:effects.particles()) {
        assert(std::abs(particle.velocity.x-100)<1e-8);
        assert(std::abs(particle.velocity.y)<1e-8);
        assert(std::abs(particle.velocity.z)<1e-8);
    }
    effects.update(0.3,{wallHit,nullptr});
    assert(effects.particles().empty() && effects.decals().size()==3);
    for (const auto& mark:effects.decals()) {
        assert(mark.surface==Surface::Wall && mark.surfaceId==42 && mark.material==8);
        assert(mark.point.x==20 && mark.point.z==10);
        assert(mark.width>0 && mark.height>0);
    }
    effects.clear();
    burst.origin={0,0,12};burst.direction={0,0,-1};burst.gravity=0;
    burst.decalChance=0;burst.count=2;burst.seed=77;
    assert(effects.emit(burst)==2);
    effects.update(0.2,{floorHit,nullptr});
    assert(effects.decals().empty() && effects.particles().empty()); // Sparks need no stains.
    effects.clear();
    burst.origin={0,0,12};burst.decalChance=1;burst.count=2;
    assert(effects.emit(burst)==2);
    effects.update(0.2,{floorHit,nullptr});
    assert(effects.decals().size()==2);
    assert(effects.decals()[0].surface==Surface::Floor && effects.decals()[0].surfaceId==17);
    // Invalid profiles are rejected without touching live state.
    burst.coneRadians=4;
    assert(effects.emit(burst)==0 && effects.decals().size()==2);
    burst.coneRadians=0;
    burst.direction={0,0,0};
    assert(effects.emit(burst)==0); // No silently invented direction.
    burst.direction={0,0,-1};
    burst.count=1;
    System twin({4,3});
    effects.clear();
    assert(effects.emit(burst)==1 && twin.emit(burst)==1);
    const auto& a=effects.particles()[0];
    const auto& b=twin.particles()[0];
    assert(a.velocity.x==b.velocity.x && a.velocity.y==b.velocity.y && a.velocity.z==b.velocity.z);
    return 0;
}
