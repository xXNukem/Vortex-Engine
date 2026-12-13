#pragma once

#include "vortex/render/first_person/scene_renderer.h"

#include <SDL3/SDL_render.h>

#include <cstdint>

namespace vortex::presentation {

// Optional CPU and SDL integration for a flat scene. The caller owns the renderer
// and presents after return. Uses its current viewport, scale, clipping and blend
// mode. SDL lines include both projected endpoints; the upper half owns the odd
// horizon row. Colors are RGBA8888. Lookup receives each hit and returns base RGB.
// Main thread only. Drawing stops at the first failure and may leave partial output.
template<class Lookup>
bool drawFlatView(SDL_Renderer* renderer,const first_person::View& view,
                  std::uint32_t ceiling,std::uint32_t floor,const Lookup& lookup,
                  first_person::Timing timing={}) {
    const auto& p=view.projection;
    if(p.width<=0 || p.height<=0) return true;
    const auto color=[renderer](std::uint32_t c) {
        return SDL_SetRenderDrawColor(renderer,Uint8(c>>24),Uint8(c>>16),Uint8(c>>8),Uint8(c));
    };
    const int floorRows = p.height / 2;
    const float split = float(p.height - floorRows);
    const SDL_FRect upper{0,0,float(p.width),split};
    const SDL_FRect lower{0,split,float(p.width),float(p.height)-split};
    if(!color(ceiling) || !SDL_RenderFillRect(renderer,&upper) ||
       !color(floor) || !SDL_RenderFillRect(renderer,&lower)) return false;
    auto column=[&](int x,const RayHit& hit,const ProjectedColumn& projected) {
        return color(rgbaPixel(lookup(hit),distanceShade(projected.depth,view.wallAttenuation))) &&
               SDL_RenderLine(renderer,float(x),projected.top,float(x),projected.bottom);
    };
    return first_person::visitWallColumns(view,[](void* context,int x,const RayHit& hit,const ProjectedColumn& p) {
        return (*static_cast<decltype(column)*>(context))(x,hit,p);
    },&column,timing);
}
}
