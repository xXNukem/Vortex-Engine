#pragma once
#include "vortex/render/first_person/scene_renderer.h"
#include <SDL3/SDL_gpu.h>

namespace vortex::gpu {
// Atlas texel coordinates for one hit, resolved by the host from its material.
struct WallTexels { int x, firstRow, rows; };
using ResolveWall = WallTexels (*)(const void*, const RayHit&);

// Main-thread wall pass. Device and bound atlas/sampler are borrowed.
// Target dimensions must match the prepared View. Use a D32_FLOAT attachment,
// clear it to zero and store it for subsequent passes. Greater depth is nearer.
class Walls {
public:
    explicit Walls(SDL_GPUDevice* device) : device_(device) {}
    ~Walls();
    Walls(const Walls&) = delete;
    Walls& operator=(const Walls&) = delete;

    bool initialize(SDL_GPUTextureFormat colorFormat);
    // Resolve each nearest hit to a valid atlas column and contiguous row range.
    // After a successful prepare, upload outside a pass, then draw inside one.
    // Bind an RGBA8 linear atlas with a nearest sampler. The instance data and
    // viewport belong to the last prepared view. Callers serialize all methods.
    bool prepare(const first_person::View&, ResolveWall, const void* context);
    // Optionally collect the unrounded nearest hit for every column in the same traversal.
    bool prepare(const first_person::View&, ResolveWall, const void* context,
                 std::vector<double>* spriteColumnDepth);
    bool upload(SDL_GPUCommandBuffer*);
    void draw(SDL_GPUCommandBuffer*, SDL_GPURenderPass*, SDL_GPUTextureSamplerBinding) const;
    size_t uploadBytes() const;
private:
    struct Column { float x, first, end, depth, top, rowsPerPixel, shade, texX, texY, rows; };
    SDL_GPUDevice* device_;
    SDL_GPUGraphicsPipeline* pipeline_{};
    SDL_GPUTransferBuffer* transfer_{};
    SDL_GPUBuffer* instances_{};
    Uint32 capacity_{};
    float viewport_[4]{};
    std::vector<Column> columns_;
};
}
