#pragma once
#include "vortex/effects/particle_visuals.h"

#include <cstddef>
#include <vector>

namespace vortex::gpu {
// Install the particle images in the host's immutable sprite bank before
// Sprites::initialize. Append to the same ordered instance batch as objects
// which can occlude the particles. Simulation and collision queries stay on CPU.
class ParticleSprites {
public:
    void install(sprites::Bank& bank,const std::vector<effects::ParticleVisualMaterial>& materials) {
        visuals_.configure(materials);
        firstImage_=bank.images.size();
        const auto& images=visuals_.bank().images;
        bank.images.insert(bank.images.end(),images.begin(),images.end());
    }
    void append(const effects::System& system,std::vector<sprites::Instance>& batch) {
        visuals_.update(system.particles());
        for(auto sprite:visuals_.instances()) {
            sprite.image+=firstImage_;
            batch.push_back(sprite);
        }
    }
private:
    effects::ParticleVisuals visuals_;
    std::size_t firstImage_{};
};
}
