#pragma once

#include "vortex/effects/effect_system.h"
#include "vortex/render/first_person/sprites/sprite_types.h"

#include <vector>

namespace vortex::effects {

// Optional world-space visualization for particles. Vortex's existing sprite
// renderer supplies depth tests, frustum clipping and multithreaded drawing.
// Games configure colors and world-space diameters; no textures are rebuilt
// during simulation or rendering.
struct ParticleVisualMaterial {
    Rgb primary{}, secondary{};
    double diameter = 12.0;
    unsigned trailPieces = 0; // Additional, smaller billboards behind a moving particle (0..2).
    double trailSeconds = .035;
    unsigned shapeVariants = 1; // 1..4 prebuilt asymmetric shapes per material.
};

class ParticleVisuals {
public:
    void configure(const std::vector<ParticleVisualMaterial>& materials);
    void update(const std::vector<Particle>& particles);
    void clear() { instances_.clear(); }
    const sprites::Bank& bank() const { return bank_; }
    const std::vector<sprites::Instance>& instances() const { return instances_; }

private:
    sprites::Bank bank_;
    std::vector<double> diameters_;
    std::vector<std::size_t> imageOffsets_;
    std::vector<unsigned> variantCounts_;
    std::vector<unsigned> trailPieces_;
    std::vector<double> trailSeconds_;
    std::vector<sprites::Instance> instances_;
};

} // namespace vortex::effects
