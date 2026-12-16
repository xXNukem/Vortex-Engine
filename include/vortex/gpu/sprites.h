#pragma once
#include "vortex/render/first_person/sprites/sprite_renderer.h"
#include <SDL3/SDL_gpu.h>

#include <cstddef>
#include <memory>
#include <vector>

namespace vortex::gpu {
struct WallDepthRun;
// One ordered batch of masked billboards. The immutable Bank and device outlive
// the renderer. Submit all mutually occluding instances together in layer order.
// Main/render thread only. Attach the GPU-002/003 color and D32 targets.
class Sprites {
public:
    explicit Sprites(SDL_GPUDevice*);
    ~Sprites();
    Sprites(const Sprites&) = delete;
    Sprites& operator=(const Sprites&) = delete;
    bool initialize(SDL_GPUTextureFormat, const sprites::Bank&);
    // Update an existing atlas rectangle without reallocating its pipeline or
    // neighbouring images. The caller updates the borrowed bank after success.
    bool updateImage(std::size_t index, const sprites::Image&);
    // columnDepthLimit contains the nearest wall ray distance for each column,
    // including rows outside its silhouette. A null pointer means open space.
    bool prepare(const CameraPose&, const sprites::Projection&, const std::vector<sprites::Instance>&);
    // Borrow the matching disjoint mask runs from Walls::prepare during this
    // call. Empty coverage preserves the original column-only batch.
    bool prepare(const CameraPose&, const sprites::Projection&, const std::vector<sprites::Instance>&,
                 const std::vector<WallDepthRun>&);
    bool upload(SDL_GPUCommandBuffer*);
    void draw(SDL_GPUCommandBuffer*, SDL_GPURenderPass*) const;
    size_t uploadBytes() const;
    // Requested atlas, instance buffer and transfer buffer payload capacity.
    size_t deviceBytes() const;
private:
    friend class SceneRenderer;
    bool useSceneDepth(SDL_GPUTextureFormat, bool);
    struct State;
    std::unique_ptr<State> state_;
};
}
