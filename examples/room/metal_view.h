#pragma once
#include "room_view.h"
#include <vortex/gpu/frame_readback.h>
#include <vortex/gpu/device.h>
#include <vortex/gpu/overlay_pass.h>
#include <vortex/gpu/scene_materials.h>

#include <SDL3/SDL_init.h>

#include <cstdint>
#include <stdexcept>
#include <vector>

class MetalView {
public:
    MetalView()
        : materials_(open(),{}),
                  renderer_(device_.handle(),SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM), readback_(device_.handle()) {}
    const std::vector<std::uint32_t>& draw(const vortex::first_person::View& view,
                                           const vortex::first_person::SceneStyle& style,
                                           const vortex::TextureBank* bank=nullptr,const vortex::Texture* extra=nullptr) {
        if (!materials_.render(renderer_,view,style,bank,extra,{1,0}))
            throw std::runtime_error(SDL_GetError());
        return capture(view,nullptr);
    }
    const auto& frame(RoomView& observer,const Room& room) {
        return observer.draw(room,[&](const auto& view,const auto& style,const auto& catalog,const auto* hud)->const auto& {
            if (!materials_.renderCatalog(renderer_,view,style,catalog,{1,0}))
                throw std::runtime_error(SDL_GetError());
            return capture(view,hud);
        });
    }
    SDL_GPUDevice* device() const { return device_.handle(); }
    std::uint64_t atlasGeneration() const { return renderer_.spriteAtlasGeneration(); }
private:
    const std::vector<std::uint32_t>& capture(const vortex::first_person::View& view,
                                               const std::vector<std::uint32_t>* hud) {
        auto* target=renderer_.colorTarget();
        if (hud) target=overlay_.compose(target,RoomView::layout,{hud});
        if (!target || !readback_.capture(target,view.projection.width,view.projection.height,pixels_))
            throw std::runtime_error(SDL_GetError());
        return pixels_;
    }
    SDL_GPUDevice* open() {
        if (!device_.openOffscreen(SDL_GPU_SHADERFORMAT_MSL,"metal"))
            throw std::runtime_error(SDL_GetError());
        return device_.handle();
    }
    struct Video {
        Video() { if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) throw std::runtime_error(SDL_GetError()); }
        ~Video() { SDL_QuitSubSystem(SDL_INIT_VIDEO); }
    } video_;
    vortex::gpu::Device device_;
    vortex::gpu::SceneMaterials materials_;
    vortex::gpu::SceneRenderer renderer_;
    vortex::gpu::FrameReadback readback_;
    vortex::gpu::OverlayPass overlay_{device_.handle()};
    std::vector<std::uint32_t> pixels_;
};
