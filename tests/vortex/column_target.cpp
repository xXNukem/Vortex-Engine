#include <vortex/gpu/column_target.h>
#include <vortex/gpu/device.h>
#include <SDL3/SDL.h>
#ifdef TEST_FRAME_LAYERS
#include <vortex/platform/frame_layers.h>
#endif
#include <cstdio>

namespace {
bool columns(SDL_GPUDevice* device) {
    vortex::gpu::ColumnTarget target(device);
    vortex::first_person::SpanBatch batch;
    std::vector<std::uint32_t> pixels;
    if (target.capture(pixels) || target.submit(batch, 4) || target.replaceAtlas({})) return false;
    constexpr std::uint32_t red = 0xff0000ff, green = 0x00ff00ff;
    if (!target.replaceAtlas({red, green})) return false;
    batch.spans.push_back({0, 2, 0, 0, 1, 1, 0});
    batch.endColumn();
    if (!target.submit(batch, 2) || !target.capture(pixels) ||
        pixels != std::vector<std::uint32_t>{red, green})
        return false;
    batch.columns.push_back({5, 1});
    if (target.submit(batch, 3) || target.capture(pixels)) return false;
    batch.columns.back() = {0, 0};
    if (target.replaceAtlas({}) || !target.submit(batch, 3) || !target.capture(pixels)) return false;
    return pixels.size() == 6 && pixels[0] == red && pixels[1] == 255 && pixels[2] == green &&
           pixels[5] == 255;
}

#ifdef TEST_FRAME_LAYERS
bool layers(SDL_Renderer* renderer) {
    using namespace vortex::presentation;
    FrameTarget source;
    FrameLayers layers;
    OutputExtent extent;
    if (!extent.initialize(renderer) || !source.prepare(renderer, 8, 8, FrameSource::Gpu)) return false;
    auto* texture = source.beginGpu();
    if (!texture || !layers.bind(renderer, texture, 8, 8) || layers.hasOverlay() || layers.upload({0}) ||
        !layers.upload(std::vector<std::uint32_t>(64, 0x443322ff)) || !layers.bind(renderer, texture, 8, 8) ||
        !layers.hasOverlay())
        return false;
    if (!extent.queue(renderer, [&](int w, int h) { return layers.queue(w, h, 0); })) return false;
    auto* surface = SDL_RenderReadPixels(renderer, nullptr);
    if (!surface) return false;
    Uint8 r, g, b, a;
    bool ok = SDL_ReadSurfacePixel(surface, 0, 0, &r, &g, &b, &a) && r == 0x44 && g == 0x33 && b == 0x22;
    SDL_DestroySurface(surface);
    layers.resize(16, 8);
    return ok && !layers.hasOverlay() && !layers.queue(0, 0, 0);
}
#endif
}
int main() {
    if (!SDL_Init(SDL_INIT_VIDEO)) return 77;
    int status = 77;
    {
        vortex::gpu::Device device;
        if (device.openOffscreen(SDL_GPU_SHADERFORMAT_MSL | SDL_GPU_SHADERFORMAT_DXIL |
                                 SDL_GPU_SHADERFORMAT_SPIRV))
            status = columns(device.handle()) ? 0 : 1;
    }
#ifdef TEST_FRAME_LAYERS
    if (status == 0) {
        auto* window = SDL_CreateWindow("Frame layers", 64, 64, SDL_WINDOW_HIDDEN);
        auto* renderer = window ? SDL_CreateGPURenderer(nullptr, window) : nullptr;
        if (!renderer || !layers(renderer)) status = 1;
        if (renderer) SDL_DestroyRenderer(renderer);
        if (window) SDL_DestroyWindow(window);
    }
#endif
    if (status == 1) std::fprintf(stderr, "Column target or frame layer check failed: %s\n", SDL_GetError());
    SDL_Quit();
    return status;
}
