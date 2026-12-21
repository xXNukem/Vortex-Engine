#pragma once
#include "vortex/render/first_person/scene_renderer.h"
#include <SDL3/SDL_gpu.h>

#include <memory>
#include <vector>

namespace vortex::gpu {
struct SurfaceEffectStats {
    size_t visible{}, tileBytes{}, paletteBytes{}, frameBytes{}, deviceBytes{};
    size_t residentTiles{}, atlasBytes{}; // occupied storage, excluding spare capacity
    Uint64 paintUpdateNS{}; // Revision scanning and source encoding on dirty layers.
};
// The device outlives this render-thread owner. Supply marks in CPU composition
// order, after updating attached poses. World paint is retained until clear().
class SurfaceEffects {
public:
    explicit SurfaceEffects(SDL_GPUDevice*);
    ~SurfaceEffects();
    bool initialize(SDL_GPUTextureFormat);
    void clear();
    bool prepare(const first_person::View&, const std::vector<effects::Decal>&,
                 const std::vector<decals::Material>&, const std::vector<double>& wallDepth);
    // Record and submit the upload before drawing. On cancellation call clear()
    // before preparing another frame. Draw after base materials and before sprites.
    bool upload(SDL_GPUCommandBuffer*);
    void draw(SDL_GPUCommandBuffer*, SDL_GPURenderPass*) const;
    SurfaceEffectStats stats() const;
private:
    friend class SceneRenderer;
    bool initializePipelines(SDL_GPUTextureFormat, bool lit);
    bool lightReceivers(const first_person::View&, const class Walls&, SDL_GPUTextureFormat);
    void record(SDL_GPUCommandBuffer*, SDL_GPURenderPass*, SDL_GPUBuffer* probes) const;
    struct State;
    std::unique_ptr<State> state_;
};
}
