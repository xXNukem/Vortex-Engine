#pragma once

#include <vortex/core/graphics/texture_bank.h>
#include "vortex/gpu/planes.h"
#include "vortex/gpu/walls.h"

#include <memory>
#include <optional>
#include <vector>

namespace vortex::gpu {
// A null texture selects the flat RGB value. Textures contain resolved palette RGB.
struct SurfaceMaterial { const Texture* texture; Rgb color; std::optional<TextureRevision> revision{}; };

// Resident, linear RGBA8 atlas for opaque wall and plane materials. Material
// IDs are indices into the supplied list. Only creation borrows the source pixels.
// Create and destroy on the rendering thread while the SDL GPU device is alive.
class Materials {
public:
    explicit Materials(SDL_GPUDevice* device) : device_(device) {}
    ~Materials();
    Materials(const Materials&) = delete;
    Materials& operator=(const Materials&) = delete;
    // Build on the render thread. A failed upload preserves the current atlas.
    static bool replace(std::unique_ptr<Materials>& current, SDL_GPUDevice* device,
                        const std::vector<SurfaceMaterial>& sources);
    bool initialize(const std::vector<SurfaceMaterial>&);
    // Create a persistent row-major sample atlas. Each word is 0xRRGGBBAA.
    bool initializeSamples(Uint32 width, Uint32 height, const std::vector<Uint32>& samples);
    bool contains(PlaneTile tile) const;
    size_t sampleCount() const { return sampleCount_; }
    bool update(size_t id,const Texture&); // Replace texels within an existing tile.
    struct BankBinding { size_t source,material; };
    // Update only changed textures. Each successful rectangle is committed
    // separately so a retry resumes without re-uploading preceding rectangles.
    bool synchronize(const TextureBank&,const std::vector<BankBinding>&);
    // Material ID must be valid; textureX is a column in the source material.
    WallTexels wall(size_t id,int textureX) const;
    size_t tileCount() const { return tiles_.size(); }
    PlaneTile tile(size_t id) const { return tiles_.at(id); }
    SDL_GPUTextureSamplerBinding binding() const { return {atlas_,sampler_}; }
private:
    template<class Pixel>
    bool uploadAtlas(Uint32 width, Uint32 height, const Pixel* pixels);
    Uint32 width_{}, height_{};
    size_t sampleCount_{};
    SDL_GPUDevice* device_;
    SDL_GPUTexture* atlas_{};
    SDL_GPUSampler* sampler_{};
    std::vector<PlaneTile> tiles_;
    std::vector<std::optional<TextureRevision>> revisions_;
};
}
