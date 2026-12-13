#pragma once
#include "vortex/core/graphics/indexed_light_grid.h"
#include "vortex/core/graphics/color.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <utility>
#include <vector>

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

    // Compare world coordinates directly. Subtracting the centre from the
    // sample can round a point on the included side onto the excluded edge.
    int band(double value,double origin) const {
        const double inner=cellSize*.5,outer=cellSize*(radius+.5);
        if (value<origin-outer) return -2;
        if (value<origin-inner) return -1;
        if (value<origin+inner) return 0;
        return value<origin+outer ? 1 : 2;
    }
    std::uint8_t sample(double worldX,double worldY) const {
        if (!enabled) return base;
        const int distance=std::max(std::abs(band(worldX,x)),std::abs(band(worldY,y)));
        return distance==0 ? center : distance==1 ? neighbor : base;
    }

    // Grid origin denotes the lower edge of cell (0,0). The emitter centre
    // must coincide with a cell centre. The ambient image is pitched bytes.
    // The single-emitter convention replaces ambient even when it darkens.
    void bake(std::vector<std::uint8_t>& output,const std::uint8_t* ambient,int width,int height,
              int pitch,double originX=0,double originY=0,bool apply=true) const {
        if (radius<0) throw std::invalid_argument("Invalid light footprint");
        detail::copyLightGrid(output,ambient,{width,height,pitch,cellSize,originX,originY});
        const auto col=std::floor((x-originX)/cellSize),row=std::floor((y-originY)/cellSize);
        if (enabled && apply && col>=-double(radius) && col<double(width)+radius &&
            row>=-double(radius) && row<double(height)+radius)
            detail::illuminate(output,width,height,std::int64_t(col),std::int64_t(row),radius,true,
                [&](auto& value){value=center;return true;},[&](auto){return neighbor;});
    }
};

// Borrowed for one synchronous draw. A published field takes priority over
// the optional single emitter. No source leaves historical rendering intact.
struct SceneLighting {
    const CellLight* light{};
    const IndexedLightField* field{};

    explicit operator bool() const { return field || light; }
    std::uint8_t sample(double x,double y) const {
        if (field) return field->sampleWorld(x,y);
        return light ? light->sample(x,y) : 255;
    }
    // Monotonic coordinates identify constant-intensity rectangles. Used for
    // exact plane intervals, including both sides of the exterior.
    std::pair<int,int> region(double x,double y) const {
        if (field) {
            const auto& g=field->grid();
            return {g.cell(x,g.originX,g.width),g.cell(y,g.originY,g.height)};
        }
        if (light && light->enabled) return {light->band(x,light->x),light->band(y,light->y)};
        return {};
    }
};

// Byte gain in [0,255]. Round once toward zero, including exact multiples.
inline Rgb scaleLight(Rgb color,unsigned gain) {
    return {std::uint8_t(color.r*gain/255),std::uint8_t(color.g*gain/255),std::uint8_t(color.b*gain/255)};
}
}
