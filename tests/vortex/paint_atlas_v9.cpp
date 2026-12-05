#include "vortex/effects/effect_system.h"
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
using namespace vortex::effects;
namespace {
std::optional<Impact> wall(void*, Vec3 a, Vec3 b) {
    if(a.x>=120 || b.x<120) return {};
    const double t=(120-a.x)/(b.x-a.x);
    return Impact{{120,a.y+(b.y-a.y)*t,a.z+(b.z-a.z)*t},{-1,0,0},7,Surface::Wall};
}
std::uint64_t imageHash(const System& system) {
    std::uint64_t value=1469598103934665603ull;
    for(const auto& d:system.decals()) if(d.stain)
        for(const auto& t:d.stain->texels) {
            value^=unsigned(t.coverage)+unsigned(t.shade)*257u;
            value*=1099511628211ull;
        }
    return value;
}
Burst burst(unsigned seed=1) {
    Burst b;b.origin={100,11,120};b.direction={1,0,0};b.count=1;
    b.coneRadians=0;b.speedMin=b.speedMax=300;b.gravity=0;
    b.markSizeMin=b.markSizeMax=35;b.decalChance=1;b.seed=seed;
    return b;
}
}
int main() {
    static_assert(StainLayer::resolution==32,"Outpost-like cell has 32x32 texels");
    // Compact sparse indexed cells grow per level; the independent decal budget
    // is NOT a hidden global stop limit for accumulated paint.
    System large({8,2,true,std::numeric_limits<std::size_t>::max()});
    auto b=burst();
    for(unsigned i=0;i<600;++i){
        b.origin.y=double(i)*400;b.seed=i+1;
        assert(large.emit(b)==1);
        large.update(.1,{wall,nullptr});
    }
    assert(large.decals().size()>1024);
    assert(large.particles().empty());
    const auto count=large.decals().size();
    const auto hash=imageHash(large);
    for(unsigned i=0;i<100;++i)large.update(5.0,{});
    assert(large.decals().size()==count && imageHash(large)==hash);
    large.clear();assert(large.decals().empty());

    // Budget is available explicitly to games with strict RAM constraints.
    System capped({8,2,true,2});
    for(unsigned i=0;i<12;++i){
        b=burst(i+1);b.origin.y=i*400;
        capped.emit(b);capped.update(.1,{wall,nullptr});
    }
    assert(capped.decals().size()<=2);

    // A caller can choose a different, reusable splatter profile without
    // modifying the paint system or introducing a blood-specific type.
    Limits configured{8,2,true};
    configured.paint.lobeCount=2;
    configured.paint.satelliteCount=0;
    configured.paint.centerRadius=.8;
    System compact(configured);
    System detailed({8,2,true});
    const auto compare=burst(81);
    compact.emit(compare);detailed.emit(compare);
    compact.update(.1,{wall,nullptr});detailed.update(.1,{wall,nullptr});
    assert(!compact.decals().empty() && !detailed.decals().empty());
    assert(imageHash(compact)!=imageHash(detailed));

    // Independent decals preserve their old separate allocation policy.
    System legacy({8,2,false});
    legacy.emit(compare);legacy.update(.1,{wall,nullptr});
    assert(legacy.decals().size()==1 && !legacy.decals()[0].stain);
}
