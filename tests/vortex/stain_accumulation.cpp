#include "vortex/effects/effect_system.h"
#include "static_wall.h"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>

using namespace vortex::effects;
namespace {
std::size_t totalCoverage(const System& system)
{
    std::size_t result = 0;
    for (const auto& decal : system.decals()) {
        if (!decal.stain) continue;
        for (const auto& texel : decal.stain->texels) result += texel.coverage;
    }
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
    const auto firstBurst = effects.emit(burst);
    assert(firstBurst == 1);
    assert(effects.decals().empty());
    effects.update(.12,{effect_test::staticWall<120, 4>, nullptr});
    const auto tiles = effects.decals().size();
    const auto original = totalCoverage(effects);
    assert(tiles>=1 && tiles<=9 && original>0);
    burst.seed=18; // A different strike is not an identical replay of the same pixels.
    const auto secondBurst = effects.emit(burst);
    assert(secondBurst == 1);
    effects.update(.12,{effect_test::staticWall<120, 4>, nullptr});
    assert(effects.decals().size() >= tiles && totalCoverage(effects) >= original);
    for(const auto& decal:effects.decals()) {
        assert(decal.stain && decal.stain->texels.size()==std::size_t(StainLayer::resolution*StainLayer::resolution));
        assert(decal.surface==Surface::Wall);
    }
    System attached({32,32,true});
    const auto attachedBurst = attached.emit(burst);
    assert(attachedBurst == 1);
    attached.update(.12,{doorHit,nullptr});
    assert(!attached.decals().empty());
    for(const auto& decal:attached.decals()) assert(decal.attached && decal.stain);
    const auto y=attached.decals()[0].point.y;
    attached.updateSurfaces({door,nullptr});
    assert(attached.decals()[0].point.y==y+25);
    attached.clear();assert(attached.decals().empty());
    // Existing independent-decals mode is intact for games that opt out.
    System originalMode({32,32});
    const auto originalBurst = originalMode.emit(burst);
    assert(originalBurst == 1);
    originalMode.update(.12,{effect_test::staticWall<120, 4>, nullptr});
    assert(originalMode.decals().size()==1 && !originalMode.decals()[0].stain);

    // The centre is representable but the brush reaches past the last tile.
    System boundary({1, 1, true});
    const auto launched = boundary.emit(burst);
    assert(launched == 1);
    boundary.update(.12, {[](void*, Vec3, Vec3) -> std::optional<Impact> {
        constexpr double edge = 96.0 * std::numeric_limits<std::int32_t>::max();
        return Impact{{edge, 0, 0}, {0, 0, 1}, 0, Surface::Floor};
    }, nullptr});
    assert(boundary.decals().empty());
}
