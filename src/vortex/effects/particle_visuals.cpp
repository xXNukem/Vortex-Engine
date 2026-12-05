#include "vortex/effects/particle_visuals.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace vortex::effects {
namespace {
constexpr int size = 4;
bool finite(const Vec3& p)
{
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}
}

void ParticleVisuals::configure(const std::vector<ParticleVisualMaterial>& materials)
{
    bank_.images.clear();
    diameters_.clear();imageOffsets_.clear();variantCounts_.clear();
    trailPieces_.clear();trailSeconds_.clear();
    instances_.clear();
    bank_.images.reserve(materials.size());
    diameters_.reserve(materials.size());imageOffsets_.reserve(materials.size());
    variantCounts_.reserve(materials.size());
    trailPieces_.reserve(materials.size());trailSeconds_.reserve(materials.size());
    for (const auto& material:materials) {
        const unsigned variants=std::clamp(material.shapeVariants,1u,4u);
        imageOffsets_.push_back(bank_.images.size());variantCounts_.push_back(variants);
        for (unsigned variant=0;variant<variants;++variant) {
        sprites::Image image;
        image.texture.width=size;
        image.texture.height=size;
        image.anchorX=size/2;
        image.anchorY=size/2;
        image.texture.pixels.assign(size*size,material.primary);
        image.indices.assign(size*size,0);
        // A 1-3 pixel fleck, not a circular blob. With the projection cap
        // below, this resembles Outpost 33's tiny directional droplets.
        for (int y=0;y<size;++y) for (int x=0;x<size;++x) {
            // Four compact four-pixel flecks: their opaque coverage survives
            // nearest-neighbour scaling down to 2-5 logical screen pixels.
            // The old sparse 8x8 texture often vanished after projection.
            const bool fleck=variant==0 ?
                ((x==1 && y==1) || (x==1 && y==2) || (x==2 && y==2) || (x==2 && y==3)) :
                variant==1 ?
                ((x==1 && y==0) || (x==1 && y==1) || (x==2 && y==2) || (x==2 && y==3)) :
                variant==2 ?
                ((x==0 && y==1) || (x==1 && y==1) || (x==2 && y==2) || (x==3 && y==2)) :
                ((x==1 && y==2) || (x==2 && y==1) || (x==2 && y==2) || (x==3 && y==3));
            if (!fleck) continue;
            const auto idx=std::size_t(y)*size+x;
            image.indices[idx]=1;
            image.texture.pixels[idx]=material.primary;
        }
        bank_.images.push_back(std::move(image));
        }
        diameters_.push_back(std::isfinite(material.diameter) && material.diameter>0 ?
                             material.diameter : 12.0);
        trailPieces_.push_back(std::min(material.trailPieces,2u));
        trailSeconds_.push_back(std::isfinite(material.trailSeconds) && material.trailSeconds>0
            ? std::min(material.trailSeconds,.08) : .035);
    }
}

void ParticleVisuals::update(const std::vector<Particle>& particles)
{
    instances_.clear();
    instances_.reserve(particles.size()*3);
    for (const auto& particle:particles) {
        if (!finite(particle.point) || particle.material>=diameters_.size()) continue;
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
        if (seconds<=0 || !std::isfinite(particle.velocity.x) ||
            !std::isfinite(particle.velocity.y) || !std::isfinite(particle.velocity.z)) continue;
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
