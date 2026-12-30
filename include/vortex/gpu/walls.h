#pragma once
#include "vortex/render/first_person/scene_renderer.h"
#include "vortex/render/first_person/vertical_spans.h"
#include <SDL3/SDL_gpu.h>

#include <memory>
#include <vector>

namespace vortex::detail { class WorkerPool; }

namespace vortex::gpu {
class Materials;

// Additional disjoint coverage from masked walls in physical pixels.
// Depth is unrounded forward distance, begin inclusive and end exclusive.
struct WallDepthRun {
    int x, begin, end;
    double distance;
};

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
    // Alternative pipeline for ordered prepared spans. Use a linear RGBA8 target
    // without depth and a Materials::initializeSamples atlas. Load the target
    // to preserve untouched pixels. Prepare, upload, then draw with its binding.
    bool initializeVerticalSpans(SDL_GPUTextureFormat colorFormat);
    bool prepareVerticalSpans(int width, int height, const first_person::ColumnSpans* columns,
                              const first_person::VerticalSpan* spans, size_t count,
                              const Materials& atlas);
    // Resolve each nearest hit to a valid atlas column and contiguous row range.
    // After a successful prepare, upload outside a pass, then draw inside one.
    // Bind an RGBA8 linear atlas with a nearest sampler. The instance data and
    // viewport belong to the last prepared view. Callers serialize all methods.
    bool prepare(const first_person::View&, ResolveWall, const void* context);
    // Optionally collect the unrounded nearest hit for every column in the same traversal.
    bool prepare(const first_person::View&, ResolveWall, const void* context,
                 std::vector<double>* spriteColumnDepth);
    // Also prepare style.maskedWalls. ResolveWall must select the atlas column
    // matching style.wallMaterial. Pass both outputs to Sprites::prepare.
    // On failure discard this batch and retry prepare before upload.
    bool prepare(const first_person::View&, ResolveWall, const void* context,
                 std::vector<double>& opaque, const first_person::SceneStyle&, std::vector<WallDepthRun>&);
    bool upload(SDL_GPUCommandBuffer*);
    void draw(SDL_GPUCommandBuffer*, SDL_GPURenderPass*, SDL_GPUTextureSamplerBinding) const;
    size_t uploadBytes() const;
private:
    struct Column { float x, first, end, depth, top, rowsPerPixel, shade, texX, texY, rows, lightScale; };
    friend class SceneRenderer;
    bool prepareRanges(const first_person::View&, ResolveWall, const void*, std::vector<double>&,
                       const first_person::SceneStyle&, std::vector<WallDepthRun>&, vortex::detail::WorkerPool&);
    bool prepareColumns(const first_person::View&, ResolveWall, const void*, std::vector<double>*, int, int);
    bool prepareMasks(const first_person::View&, ResolveWall, const void*, const std::vector<double>&,
                      const first_person::SceneStyle&, std::vector<WallDepthRun>&, int, int);
    std::vector<std::unique_ptr<Walls>> batches_;
    std::vector<WallDepthRun> runs_;
    int firstColumn_ = 0;
    friend class SurfaceEffects;
    struct LitColumn { Column base; float face, u, inverseHeight; };
    std::vector<LitColumn> litColumns_;
    bool lit_{};
    struct BoundarySample { int y,row; };
    struct ColumnSampling {
        double top{},height{};
        int rows{},first{},end{};
        bool centerOut{};
        std::vector<BoundarySample> exceptions;
    };
    void appendColumn(Column,const ProjectedColumn&);
    bool appendWall(const first_person::View&, int x, const RayHit&, const ProjectedColumn&,
                    WallTexels, int begin, int end);
    std::vector<ColumnSampling> sampling_;
    bool initializePipeline(SDL_GPUTextureFormat format, bool prepared, bool lit = false);
    SDL_GPUBuffer* probes_{}; // Owned and committed by SceneRenderer.
    struct SpanInstance { Uint32 x, begin, end, reverse, base, phase, step, divisor; SpanLight light; };
    std::vector<SpanInstance> spans_;
    bool prepared_{};
    SDL_GPUDevice* device_;
    SDL_GPUGraphicsPipeline* pipeline_{};
    SDL_GPUTransferBuffer* transfer_{};
    SDL_GPUBuffer* instances_{};
    Uint32 capacity_{};
    float viewport_[4]{};
    std::vector<Column> columns_;
};
}
