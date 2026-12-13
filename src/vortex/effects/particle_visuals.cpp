#include "vortex/effects/particle_visuals.h"
#include "emission_checks.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <utility>
#include <vector>

namespace vortex::effects {
namespace {
// Four opaque texels per shape keep the flecks visible after nearest sampling.
constexpr int side = 4;
constexpr std::array<std::uint8_t, side * side> masks[] = {
    {0,0,0,0,  0,1,0,0,  0,1,1,0,  0,0,1,0},
    {0,1,0,0,  0,1,0,0,  0,0,1,0,  0,0,1,0},
    {0,0,0,0,  1,1,0,0,  0,0,1,1,  0,0,0,0},
    {0,0,0,0,  0,0,1,0,  0,1,1,0,  0,0,0,1},
};
}

void ParticleVisuals::configure(const std::vector<ParticleVisualMaterial>& materials)
{
    ParticleVisuals next;
    next.bank_.images.reserve(materials.size());
    next.diameters_.reserve(materials.size());
    next.imageOffsets_.reserve(materials.size());
    next.variantCounts_.reserve(materials.size());
    next.trailPieces_.reserve(materials.size());
    next.trailSeconds_.reserve(materials.size());
    for (const auto& material : materials) {
        const auto variants = std::clamp(material.shapeVariants, 1u, unsigned(std::size(masks)));
        next.imageOffsets_.push_back(next.bank_.images.size());
        next.variantCounts_.push_back(variants);
        for (unsigned variant = 0; variant < variants; ++variant) {
            sprites::Image image;
            image.texture.width = image.texture.height = side;
            image.anchorX = image.anchorY = side / 2;
            image.texture.pixels.assign(side * side, material.primary);
            const auto& mask = masks[variant];
            image.indices.assign(mask.begin(), mask.end());
            next.bank_.images.push_back(std::move(image));
        }
        next.diameters_.push_back(std::isfinite(material.diameter) && material.diameter>0 ?
                             material.diameter : 12.0);
        next.trailPieces_.push_back(std::min(material.trailPieces,2u));
        next.trailSeconds_.push_back(std::isfinite(material.trailSeconds) && material.trailSeconds>0
            ? std::min(material.trailSeconds,.08) : .035);
    }
    *this=std::move(next);
}

void ParticleVisuals::update(const std::vector<Particle>& particles)
{
    instances_.clear();
    instances_.reserve(particles.size()*3);
    for (const auto& particle:particles) {
        if (!emission::finite(particle.point) || particle.material>=diameters_.size()) continue;
        const double diameter=diameters_[particle.material]*(.75+.07*(particle.randomState&7))*
            (std::isfinite(particle.visualScale) ? std::clamp(particle.visualScale,.1,4.) : 1.);
        // Screen-size cap in DOS logical pixels; scales with presentation
        // resolution and is enforced inside the existing Vortex sprite pass.
        const std::size_t image=imageOffsets_[particle.material]+
            (particle.randomState%variantCounts_[particle.material]);
        instances_.push_back({particle.point.x,particle.point.y,particle.point.z,
                              diameter,image,false,false,false,false,
                              particle.maxProjectedPixels});
        // A short streak makes a fast spray perceptible without new geometry,
        // texture generation, custom drawing or a second thread pool.
        const unsigned trail=trailPieces_[particle.material];
        const double seconds=std::min(particle.age*.85,trailSeconds_[particle.material]);
        if (seconds<=0 || !emission::finite(particle.velocity)) continue;
        for (unsigned part=1;part<=trail;++part) {
            const double offset=seconds*double(part)/trail;
            instances_.push_back({particle.point.x-particle.velocity.x*offset,
                particle.point.y-particle.velocity.y*offset,
                particle.point.z-particle.velocity.z*offset,
                diameter*(part==1?.66:.43),image});
        }
    }
}

} // namespace vortex::effects
