#include <algorithm>
#include "vortex/platform/sdl_presentation.h"

#include <stdexcept>

namespace vortex::presentation {

RenderState::RenderState(SDL_Renderer* renderer) : RenderState(renderer,BlendState::Ignore) {
    if(!valid()) throw std::runtime_error(SDL_GetError());
}

RenderState::RenderState(SDL_Renderer* renderer,BlendState blend) noexcept
    : renderer_(renderer),blend_(blend) {
    if(!SDL_GetRenderLogicalPresentation(renderer,&width_,&height_,&mode_) ||
       !SDL_GetRenderScale(renderer,&scaleX_,&scaleY_) ||
       !SDL_GetRenderDrawColor(renderer,&red_,&green_,&blue_,&alpha_) ||
       (blend==BlendState::Preserve && !SDL_GetRenderDrawBlendMode(renderer,&blendMode_)))
        renderer_=nullptr;
}

bool RenderState::restore() noexcept {
    if(!renderer_) return false;
    auto* renderer=renderer_;
    renderer_=nullptr;
    const bool logical=SDL_SetRenderLogicalPresentation(renderer,width_,height_,mode_);
    const bool scale=SDL_SetRenderScale(renderer,scaleX_,scaleY_);
    const bool color=SDL_SetRenderDrawColor(renderer,red_,green_,blue_,alpha_);
    const bool blend=blend_==BlendState::Ignore || SDL_SetRenderDrawBlendMode(renderer,blendMode_);
    return logical && scale && color && blend;
}

RenderState::~RenderState() { restore(); }

FrameTexture createFrameTexture(SDL_Renderer* renderer,int width,int height,SDL_PixelFormat format,
                                SDL_TextureAccess access,SDL_ScaleMode filter,std::optional<SDL_BlendMode> blend) {
    FrameTexture texture(SDL_CreateTexture(renderer,format,access,width,height));
    if(!texture || !SDL_SetTextureScaleMode(texture.get(),filter) ||
       (blend && !SDL_SetTextureBlendMode(texture.get(),*blend))) return {};
    return texture;
}
bool drawFrame(SDL_Renderer* r,SDL_Texture* t,const void* pixels,int pitch,const SDL_FRect* destination) {
    return SDL_UpdateTexture(t,nullptr,pixels,pitch) && SDL_RenderTexture(r,t,nullptr,destination);
}
bool queueFrameTexture(SDL_Renderer* renderer,SDL_Texture* texture,const std::uint32_t* pixels,
                       int width,int outputWidth,int outputHeight,float aspect) {
    if(!aspect) return drawFrame(renderer,texture,pixels,width*int(sizeof(*pixels)));
    const float w=std::min(float(outputWidth),float(outputHeight)*aspect), h=w/aspect;
    const SDL_FRect dst{(outputWidth-w)*.5f,(outputHeight-h)*.5f,w,h};
    return drawFrame(renderer,texture,pixels,width*int(sizeof(*pixels)),&dst);
}
}
