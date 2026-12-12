#pragma once
#include <SDL3/SDL_init.h>
#include <vortex/gpu/frame_readback.h>
#include <vortex/gpu/scene_materials.h>
#include <stdexcept>

class MetalView {
public:
    explicit MetalView(std::initializer_list<vortex::Rgb> flatColors={})
        : device_(open(),SDL_DestroyGPUDevice), materials_(device_.get(),flatColors),
                  renderer_(device_.get(),SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM), readback_(device_.get()) {}
    const std::vector<std::uint32_t>& draw(const vortex::first_person::View& view,
                                           const vortex::first_person::SceneStyle& style,
                                           const vortex::TextureBank* bank=nullptr,const vortex::Texture* extra=nullptr) {
        if (!materials_.render(renderer_,view,style,bank,extra,{1,0}) ||
            !readback_.capture(renderer_.colorTarget(),view.projection.width,view.projection.height,pixels_))
            throw std::runtime_error(SDL_GetError());
        return pixels_;
    }
    SDL_GPUDevice* device() const { return device_.get(); }
    std::uint64_t atlasGeneration() const { return renderer_.spriteAtlasGeneration(); }
private:
    static SDL_GPUDevice* open() {
        if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) throw std::runtime_error(SDL_GetError());
        auto* device=SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_MSL,false,"metal");
        if (!device) throw std::runtime_error(SDL_GetError());
        return device;
    }
    struct Video { ~Video() {SDL_QuitSubSystem(SDL_INIT_VIDEO);} } video_;
    std::unique_ptr<SDL_GPUDevice,decltype(&SDL_DestroyGPUDevice)> device_;
    vortex::gpu::SceneMaterials materials_;
    vortex::gpu::SceneRenderer renderer_;
    vortex::gpu::FrameReadback readback_;
    std::vector<std::uint32_t> pixels_;
};
