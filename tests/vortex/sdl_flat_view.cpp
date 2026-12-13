#include "vortex/platform/sdl_flat_view.h"
#include <SDL3/SDL.h>

#include <cstdint>
#include <cstring>
#include <memory>

namespace {
using namespace vortex;
bool compare(int width,int height,float scale,bool clip,bool wall) {
    auto makeSurface=[&] { return std::unique_ptr<SDL_Surface,decltype(&SDL_DestroySurface)>(
        SDL_CreateSurface(width,height,SDL_PIXELFORMAT_RGBA32),SDL_DestroySurface); };
    auto expected=makeSurface(),actual=makeSurface();
    if(!expected || !actual) return false;
    PreparedRayScene scene;
    if(wall) scene.walls.push_back(prepareRaySurface({4,-1},{4,1},{0,0},0,6));
    const first_person::View view{{},{width,height,1,0,1,4,1},2,4,scene};
    for(auto* surface:{expected.get(),actual.get()}) {
        std::unique_ptr<SDL_Renderer,decltype(&SDL_DestroyRenderer)> owner(
            SDL_CreateSoftwareRenderer(surface),SDL_DestroyRenderer);
        auto* r=owner.get();
        SDL_Rect rect{1,1,width-2,height-2};
        if(!r || !SDL_SetRenderDrawColor(r,0,0,0,255) || !SDL_RenderClear(r) ||
           !SDL_SetRenderScale(r,scale,scale) || !SDL_SetRenderClipRect(r,clip?&rect:nullptr)) return false;
        if(surface==actual.get()) {
            if(!presentation::drawFlatView(r,view,0x141720ff,0x2d2722ff,[](const RayHit&){ return Rgb{200,80,40}; })) return false;
        } else {
            const int upperRows = (height + 1) / 2;
            const float split = float(upperRows);
            SDL_FRect upper{0,0,float(width),split},lower{0,split,float(width),height-split};
            if(!SDL_SetRenderDrawColor(r,20,23,32,255) || !SDL_RenderFillRect(r,&upper) ||
               !SDL_SetRenderDrawColor(r,45,39,34,255) || !SDL_RenderFillRect(r,&lower)) return false;
            if(!first_person::visitWallColumns(view,[](void* context,int x,const RayHit&,const ProjectedColumn& p){
                auto* renderer=static_cast<SDL_Renderer*>(context);
                const auto c=rgbaPixel({200,80,40},distanceShade(p.depth));
                return SDL_SetRenderDrawColor(renderer,c>>24,(c>>16)&255,(c>>8)&255,255) &&
                    SDL_RenderLine(renderer,float(x),p.top,float(x),p.bottom);
            },r)) return false;
        }
        if(!SDL_RenderPresent(r)) return false;
    }
    if(scale==1 && !clip) {
        const auto colorAt=[&](int x,int y) {
            Uint8 r,g,b,a;
            if(!SDL_ReadSurfacePixel(actual.get(),x,y,&r,&g,&b,&a)) return std::uint32_t{};
            return (std::uint32_t(r)<<24)|(std::uint32_t(g)<<16)|(std::uint32_t(b)<<8)|a;
        };
        const int split=(height+1)/2;
        if(colorAt(0,split-1)!=0x141720ff || colorAt(0,split)!=0x2d2722ff) return false;
        if(wall && height==8) {
            const auto ink=rgbaPixel({200,80,40},distanceShade(4));
            if(colorAt(width/2,2)!=0x141720ff || colorAt(width/2,3)!=ink ||
               colorAt(width/2,5)!=ink || colorAt(width/2,6)!=0x2d2722ff) return false;
        }
    }
    return std::memcmp(expected->pixels,actual->pixels,expected->pitch*height)==0;
}
}
int main() {
    for(int h:{8,9}) for(float s:{.75f,1.f,1.5f}) for(bool clip:{false,true})
        for(bool wall:{false,true}) if(!compare(13,h,s,clip,wall)) return 1;
    return 0;
}
