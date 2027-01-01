#include <vortex/gpu/column_target.h>
#include <climits>

namespace vortex::gpu {
ColumnTarget::ColumnTarget(SDL_GPUDevice* device) : device_(device), scene_(device), readback_(device) {}
ColumnTarget::~ColumnTarget() {
    if (target_) SDL_ReleaseGPUTexture(device_, target_);
}
bool ColumnTarget::replaceAtlas(const std::vector<std::uint32_t>& atlas) {
    if (atlas.empty()) return SDL_SetError("Empty column atlas");
    return scene_.replaceMaterials({ColorBlock{atlas.data(), atlas.size()}});
}
bool ColumnTarget::submit(const first_person::SpanBatch& batch, int height) {
    submitted_ = false;
    if (batch.columns.empty() || batch.columns.size() > INT_MAX || height <= 0)
        return SDL_SetError("Invalid column target dimensions");
    const int width = int(batch.columns.size());
    if (!scene_.beginFrame(width, height)) return false;
    for (int x = 0; x < width; ++x) {
        const auto col = batch.columns[x];
        if (col.first > batch.spans.size() || col.count > batch.spans.size() - col.first)
            return SDL_SetError("Invalid span range");
        for (std::size_t i = 0; i < col.count; ++i)
            scene_.appendColumnSpan(x, 0, batch.spans[col.first + i]);
    }
    if (width != width_ || height != height_) {
        SDL_GPUTextureCreateInfo info{};
        info.type = SDL_GPU_TEXTURETYPE_2D;
        info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
        info.width = width;
        info.height = height;
        info.layer_count_or_depth = 1;
        info.num_levels = 1;
        info.sample_count = SDL_GPU_SAMPLECOUNT_1;
        auto* next = SDL_CreateGPUTexture(device_, &info);
        if (!next) return false;
        if (target_) SDL_ReleaseGPUTexture(device_, target_);
        target_ = next;
        width_ = width;
        height_ = height;
    }
    submitted_ = scene_.submit(target_);
    return submitted_;
}
bool ColumnTarget::capture(std::vector<std::uint32_t>& pixels) {
    if (!submitted_) return SDL_SetError("No completed column submission");
    return readback_.capture(target_, width_, height_, pixels);
}
}
