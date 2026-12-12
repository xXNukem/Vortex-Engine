#pragma once
#include "vortex/core/graphics/indexed_light_grid.h"
#include "vortex/core/graphics/texture.h"
#include <array>

namespace vortex {
// One square emitter in world units. (x,y) is the centre of its cell. Inner
// and outer upper edges are exclusive. Radius counts neighboring cells.
// Intensities are byte selectors when baking, linear RGB gain / 255 in the
// standard renderer. Move the emitter between frames, keep it immutable
// during a draw. No material or atlas ownership.
struct CellLight {
    double x{},y{},cellSize{1};
    int radius{1};
    std::uint8_t base{255},center{255},neighbor{255};
    bool enabled=true;

    unsigned centerGain() const { return enabled ? center : base; }
    unsigned neighborGain() const { return enabled ? neighbor : base; }

    std::uint8_t sample(double worldX,double worldY) const {
        if (!enabled) return base;
        const double dx=worldX-x,dy=worldY-y;
        const auto inside=[&](double half){return dx>=-half && dx<half && dy>=-half && dy<half;};
        if (inside(cellSize*.5)) return center;
        return inside(cellSize*(radius+.5)) ? neighbor : base;
    }

    // Grid origin denotes the lower edge of cell (0,0). The emitter centre
    // must coincide with a cell centre. The ambient image is pitched bytes.
    void bake(std::vector<std::uint8_t>& output,const std::uint8_t* ambient,int width,int height,
              int pitch,double originX=0,double originY=0,bool apply=true) const {
        if (!(cellSize>0) || radius<0) throw std::invalid_argument("Invalid light footprint");
        const auto col=std::floor((x-originX)/cellSize),row=std::floor((y-originY)/cellSize);
        const bool active=enabled && apply && col>=0 && col<width && row>=0 && row<height;
        const std::pair<int,int> cell=active ? std::pair{int(col),int(row)} : std::pair{-1,-1};
        prepareIndexedLightGrid(output,ambient,width,height,pitch,radius,&cell,&cell+1,
            [](auto p){return p;},[&](auto& value){value=center;return true;},[&](auto){return neighbor;});
        // An external emitter can overlap border cells even without a center
        // inside the published grid. Native indexed lists retain their skip policy.
        if (enabled && apply && !active && col>=-double(radius) && col<double(width)+radius &&
            row>=-double(radius) && row<double(height)+radius) {
            anyNeighbor(width,height,std::int64_t(col),std::int64_t(row),radius,false,[&](int cx,int cy) {
                output[std::size_t(cy)*width+cx]=neighbor;
                return false;
            });
        }
    }
};
inline Rgb scaleLight(Rgb color,unsigned gain) {
    return {std::uint8_t(color.r*gain/255),std::uint8_t(color.g*gain/255),std::uint8_t(color.b*gain/255)};
}
}
