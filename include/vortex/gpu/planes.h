#pragma once
#include "vortex/render/first_person/planes/plane_renderer.h"
#include <SDL3/SDL_gpu.h>

namespace vortex::gpu {
// Texel rectangle in a resident linear atlas. Use a single texel for flat color.
struct PlaneTile { Uint32 x, y, width, height; };

// Device and attachments are borrowed. Record on the device's render thread.
// Uses GPU-002 depth encoding and a D32_FLOAT attachment cleared to zero.
class Planes {
public:
    explicit Planes(SDL_GPUDevice* device) : device_(device) {}
    ~Planes();
    Planes(const Planes&) = delete;
    Planes& operator=(const Planes&) = delete;
    bool initialize(SDL_GPUTextureFormat colorFormat);
    // Atlas rectangles must be in bounds. A zero dimension skips that surface.
    // The viewport matches the projection. Bind a nearest sampler and mip zero.
    void draw(SDL_GPUCommandBuffer*, SDL_GPURenderPass*, const CameraPose&,
              const planes::Projection&, double repeatPeriod, SDL_GPUTextureSamplerBinding,
              PlaneTile floor, PlaneTile ceiling) const;
private:
    SDL_GPUDevice* device_;
    SDL_GPUGraphicsPipeline* pipeline_{};
};
}
