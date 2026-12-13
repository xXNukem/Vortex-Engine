#include "vortex/effects/particle_visuals.h"

#include <cassert>
#include <cmath>
#include <cstddef>

int main()
{
    using namespace vortex::effects;
    ParticleVisuals visuals;
    visuals.configure({{{20, 190, 40}, {}, 13, 0, .035, 4}});
    constexpr unsigned masks[] = {0x4620, 0x4422, 0x0c30, 0x8640};
    assert(visuals.bank().images.size() == 4);
    for (std::size_t i = 0; i < 4; ++i) {
        const auto& image = visuals.bank().images[i];
        assert(image.indices.size() == 16);
        for (unsigned pixel = 0; pixel < 16; ++pixel)
            assert(image.indices[pixel] == ((masks[i] >> pixel) & 1u));
    }

    visuals.configure({{{20,190,40},{3,50,12},13,1,.045},{{20,30,18},{2,5,4},9,0}});
    assert(visuals.bank().images.size()==2);
    for (const auto& image:visuals.bank().images) {
        assert(vortex::validTexture(image.texture));
        assert(image.indices.size()==image.texture.pixels.size());
        unsigned opaque=0;
        for (auto index:image.indices) opaque+=index!=0;
        assert(opaque>=4 && opaque<image.indices.size());
    }
    System system({64,128});
    Burst burst;
    burst.origin={14,28,101};burst.direction={1,0,0};
    burst.count=12;burst.gravity=0;burst.decalChance=0;burst.seed=1234;
    const auto emitted = system.emit(burst);
    assert(emitted == 12);
    // The first rendered frame must contain droplets exactly at the origin.
    visuals.update(system.particles());
    assert(visuals.instances().size()==12);
    for (const auto& sprite:visuals.instances()) {
        assert(sprite.x==14 && sprite.y==28 && sprite.z==101);
        assert(sprite.height>0);
    }
    system.update(1.0/18);
    visuals.update(system.particles());
    assert(visuals.instances().size()==24); // Core + one trailing billboard each.
    bool moved=false;
    for(const auto& sprite:visuals.instances()) moved |= std::abs(sprite.x-14)>.01 ||
                                                         std::abs(sprite.y-28)>.01 ||
                                                         std::abs(sprite.z-101)>.01;
    assert(moved);
    for (unsigned i=0;i<12;++i) {
        const auto& core=visuals.instances()[i*2];
        const auto& tail=visuals.instances()[i*2+1];
        assert(tail.height<core.height);
        assert(std::abs(core.x-tail.x)+std::abs(core.y-tail.y)+std::abs(core.z-tail.z)>.1);
    }
    visuals.clear();
    assert(visuals.instances().empty());
    return 0;
}
