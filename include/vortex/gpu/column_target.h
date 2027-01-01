#pragma once
#include <vortex/gpu/frame_readback.h>
#include <vortex/gpu/prepared_span_scene.h>

namespace vortex::gpu {
// Offscreen RGBA8 compositor for a portable vertical-span batch. One device
// thread. The device is borrowed through destruction. Source vectors are
// borrowed only during each call. Failures report SDL_GetError; retry by
// submitting the complete batch. See tests/vortex/column_target.cpp.
class ColumnTarget {
public:
    explicit ColumnTarget(SDL_GPUDevice* device);
    ~ColumnTarget();
    ColumnTarget(const ColumnTarget&) = delete;
    ColumnTarget& operator=(const ColumnTarget&) = delete;
    // Replace the single column-major 0xRRGGBBAA block. A failed replacement
    // preserves the last successful atlas. Offsets count pixels, not bytes.
    bool replaceAtlas(const std::vector<std::uint32_t>& atlas);
    // One column per screen x. Blank columns are cleared to opaque black.
    // Submission is asynchronous. A new submit invalidates prior captures.
    bool submit(const first_person::SpanBatch& batch, int height);
    // Synchronous row-major readback of the latest successful submission.
    bool capture(std::vector<std::uint32_t>& pixels);

private:
    SDL_GPUDevice* device_;
    PreparedSpanScene scene_;
    FrameReadback readback_;
    SDL_GPUTexture* target_{};
    int width_{}, height_{};
    bool submitted_{};
};
}
