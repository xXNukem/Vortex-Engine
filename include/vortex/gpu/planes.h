#pragma once
#include <vortex/core/graphics/indexed_radiance.h>
#include "vortex/render/first_person/planes/plane_renderer.h"
#include <SDL3/SDL_gpu.h>
#include "vortex/render/first_person/planes/horizontal_span.h"
#include <vector>

namespace vortex::gpu {
// Texel rectangle in a resident linear atlas. Use a single texel for flat color.
struct PlaneTile { Uint32 x, y, width, height; };

class Materials;
// Signed 16.16 coordinates at origin, advanced per screen pixel modulo 2^32.
// Integer texels repeat within the selected atlas rectangle.
using first_person::HorizontalUV;
struct HorizontalSpan {
    Sint32 row, begin, end, origin; // Half-open screen interval, independent of UV origin.
    PlaneTile material, alternate;
    HorizontalUV uv, alternateUV;
    SpanLight light{};
};

// Device and attachments are borrowed. Record on the device's render thread.
// Uses GPU-002 depth encoding and a D32_FLOAT attachment cleared to zero.
class Planes {
public:
    explicit Planes(SDL_GPUDevice* device) : device_(device) {}
    ~Planes();
    Planes(const Planes&) = delete;
    Planes& operator=(const Planes&) = delete;
    bool initialize(SDL_GPUTextureFormat colorFormat);
    // Alternative pipeline: one-pixel-high spans overwrite in supplied order.
    // With a nonempty alternate rectangle, primary alpha zero selects alternateUV.
    // Use {0,0,0,0} to disable selection and preserve primary RGBA verbatim.
    bool initializeHorizontalSpans(SDL_GPUTextureFormat colorFormat);
    bool prepareHorizontalSpans(int width, int height, const HorizontalSpan*, size_t count,
                                const Materials& atlas);
    bool upload(SDL_GPUCommandBuffer*);
    // Use the prepared atlas binding and a matching RGBA8 target without depth.
    void drawHorizontalSpans(SDL_GPUCommandBuffer*, SDL_GPURenderPass*, SDL_GPUTextureSamplerBinding) const;
    // Atlas rectangles must be in bounds. A zero dimension skips that surface.
    // The viewport matches the projection. Bind a nearest sampler and mip zero.
    void draw(SDL_GPUCommandBuffer*, SDL_GPURenderPass*, const CameraPose&,
              const planes::Projection&, double repeatPeriod, SDL_GPUTextureSamplerBinding,
              PlaneTile floor, PlaneTile ceiling) const;
private:
    friend class SceneRenderer;
    friend class PreparedSpanScene;
    bool uploadSpans(SDL_GPUCommandBuffer*);
    bool uploadSky(SDL_GPUCommandBuffer*,const std::vector<std::int32_t>&);
    SDL_GPUTransferBuffer* skyTransfer_{};
    SDL_GPUBuffer* skyBuffer_{};
    Uint32 skyCapacity_{};
    std::vector<std::int32_t> skyData_;
    struct Span { Uint32 left, right, row, gain; };
    struct Group {
        PlaneTile tile;
        std::vector<Span> spans;
        double elevation = 0; // Positive eye-to-plane distance for elevated runs.
    };
    void record(SDL_GPUCommandBuffer*, SDL_GPURenderPass*, const CameraPose&,
                const planes::Projection&, double, SDL_GPUTextureSamplerBinding,
                PlaneTile, PlaneTile, const std::vector<Group>*) const;
    bool initializePipeline(SDL_GPUTextureFormat format, bool horizontal, bool lit = false);
    SDL_GPUBuffer* probes_{}; // Owned and committed by SceneRenderer.
    SDL_GPUTransferBuffer* transfer_{};
    SDL_GPUBuffer* instances_{};
    Uint32 capacity_{};
    bool horizontal_{};
    float viewport_[4]{};
    std::vector<HorizontalSpan> spans_;
    SDL_GPUDevice* device_;
    SDL_GPUGraphicsPipeline* pipeline_{};
};
}
