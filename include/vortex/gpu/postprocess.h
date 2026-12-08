#pragma once
#include "vortex/render/first_person/postprocess/fisheye_effect.h"
#include <SDL3/SDL_gpu.h>

namespace vortex::gpu {
// Device must outlive this owner. Use one instance per format/view.
// Render all scene color into sceneTarget(), then composite() before HUD.
class Postprocess {
public:
    explicit Postprocess(SDL_GPUDevice* device) : device_(device) {}
    ~Postprocess();
    Postprocess(const Postprocess&) = delete;
    Postprocess& operator=(const Postprocess&) = delete;
    bool prepare(SDL_GPUTextureFormat, int width, int height, FisheyeEffect::Settings);
    SDL_GPUTexture* sceneTarget(SDL_GPUTexture* output) const { return active_ ? scene_ : output; }
    void composite(SDL_GPUCommandBuffer*, SDL_GPUTexture* output) const;
    // Records into the borrowed command buffer. Inactive effects succeed without
    // opening a pass. On failure the command buffer remains owned by the caller.
    bool tryComposite(SDL_GPUCommandBuffer*, SDL_GPUTexture* output) const;
private:
    SDL_GPUDevice* device_;
    SDL_GPUTexture* scene_{};
    SDL_GPUGraphicsPipeline* pipeline_{};
    SDL_GPUSampler* sampler_{};
    SDL_GPUBuffer* boundaries_{};
    FisheyeEffect::Settings cached_{};
    bool cacheBoundaries(int,int,FisheyeEffect::Settings,double extent);
    SDL_GPUTextureFormat format_{};
    int width_{}, height_{};
    bool active_{};
    struct Frame { Uint32 x[4], y[4], width,height,count,padding; } frame_{};
};
}
