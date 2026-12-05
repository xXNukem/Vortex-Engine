#include "vortex/effects/effect_system.h"

#include <cassert>
#include <cstddef>
#include <cstdint>

using namespace vortex::effects;
namespace {
std::optional<Impact> staticWall(void*, Vec3 a, Vec3 b)
{
    if (a.x>=120 || b.x<120) return {};
    const double t=(120-a.x)/(b.x-a.x);
    return Impact{{120,a.y+(b.y-a.y)*t,a.z+(b.z-a.z)*t},{-1,0,0},4,Surface::Wall};
}
std::size_t covered(const System& system)
{
    std::size_t result=0;
    for (const auto& d:system.decals()) if(d.stain)
        for (const auto& t:d.stain->texels) result+=t.coverage;
    return result;
}
std::optional<SurfacePose> door(const void*,std::uint32_t id,Vec3 rest)
{
    if (id!=3) return {};
    return SurfacePose{{rest.x,rest.y+25,rest.z},{-1,0,0},true};
}
std::optional<Impact> doorHit(void*,Vec3 a,Vec3 b)
{
    if(a.x>=120||b.x<120)return {};
    return Impact{{120,0,120},{-1,0,0},3,Surface::Wall,true,{120,0,120}};
}
}
int main()
{
    System effects({32,32,true});
    Burst burst;
    burst.origin={100,0,120};burst.direction={1,0,0};
    burst.count=1;burst.coneRadians=0;burst.speedMin=burst.speedMax=300;
    burst.gravity=0;burst.decalChance=1;burst.seed=17;
    burst.markSizeMin=burst.markSizeMax=35;burst.material=2;
    assert(effects.emit(burst)==1);
    assert(effects.decals().empty());
    effects.update(.12,{staticWall,nullptr});
    const auto tiles=effects.decals().size(),original=covered(effects);
    assert(tiles>=1 && tiles<=9 && original>0);
    burst.seed=18; // A different strike is not an identical replay of the same pixels.
    assert(effects.emit(burst)==1);
    effects.update(.12,{staticWall,nullptr});
    assert(effects.decals().size()>=tiles && covered(effects)>=original);
    for(const auto& decal:effects.decals()) {
        assert(decal.stain && decal.stain->texels.size()==std::size_t(StainLayer::resolution*StainLayer::resolution));
        assert(decal.surface==Surface::Wall);
    }
    System attached({32,32,true});
    assert(attached.emit(burst)==1);
    attached.update(.12,{doorHit,nullptr});
    assert(!attached.decals().empty());
    for(const auto& decal:attached.decals()) assert(decal.attached && decal.stain);
    const auto y=attached.decals()[0].point.y;
    attached.updateSurfaces({door,nullptr});
    assert(attached.decals()[0].point.y==y+25);
    attached.clear();assert(attached.decals().empty());
    // Existing independent-decals mode is intact for games that opt out.
    System originalMode({32,32});
    assert(originalMode.emit(burst)==1);
    originalMode.update(.12,{staticWall,nullptr});
    assert(originalMode.decals().size()==1 && !originalMode.decals()[0].stain);
}
