#include "vortex/effects/effect_system.h"
#include <cassert>
#include <cstdint>
#include <optional>
using namespace vortex::effects;

namespace {
struct Query { double shift=0; bool visible=true; };
std::optional<SurfacePose> move(const void* ptr,std::uint32_t id,Vec3 rest)
{
    const auto& q=*static_cast<const Query*>(ptr);
    if (id!=7) return {};
    return SurfacePose{{rest.x,rest.y+q.shift,rest.z},{1,0,0},q.visible};
}
std::optional<Impact> hit(void*,Vec3 from,Vec3 to)
{
    if (from.x>=20 || to.x<20) return {};
    return Impact{{20,from.y,from.z},{-1,0,0},7,Surface::Wall,true,{20,from.y,from.z}};
}
}
int main()
{
    System effects({16,16});
    Burst burst;burst.origin={10,45,120};burst.direction={1,0,0};
    burst.count=1;burst.coneRadians=0;burst.speedMin=200;burst.speedMax=200;
    burst.gravity=0;burst.decalChance=1;burst.seed=17;
    const auto emitted = effects.emit(burst);
    assert(emitted == 1);
    assert(effects.particles()[0].point.x==10 && effects.particles()[0].age==0);
    effects.update(.1,{hit,nullptr});
    assert(effects.particles().empty() && effects.decals().size()==1);
    assert(effects.decals()[0].attached && effects.decals()[0].visible);
    Query q{30,true};effects.updateSurfaces({move,&q});
    assert(effects.decals()[0].point.y==75);
    assert(effects.decals()[0].restPoint.y==45);
    q={90,false};effects.updateSurfaces({move,&q});
    assert(!effects.decals()[0].visible && effects.decals().size()==1);
    q={0,true};effects.updateSurfaces({move,&q});
    assert(effects.decals()[0].visible && effects.decals()[0].point.y==45);
    effects.updateSurfaces({nullptr,nullptr});
    assert(effects.decals()[0].visible);
}
