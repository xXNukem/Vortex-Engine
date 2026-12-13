#pragma once
#include "vortex/core/geometry/neighborhood.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

// Synchronous operations. Supply exclusive access to mutable state during a call.
// Independent examples and edge cases in simulation_mechanisms.cpp and light_field.cpp.
namespace vortex {
// First emitter whose square influence contains the sample (exclusive outer
// edge). getPosition returns an optional point in the sample's coordinates.
template<class Emitters,class Position>
auto firstSquareEmitter(const Emitters& emitters,double x,double y,double radius,Position getPosition) {
    for (auto it=emitters.begin();it!=emitters.end();++it) {
        const auto point=getPosition(*it);
        if (!point) continue;
        const double distance=std::max(std::abs(x-point->x),std::abs(y-point->y));
        if (distance<radius) return std::pair{it,distance};
    }
    return std::pair{emitters.end(),0.0};
}

// Lower left or upper left origin, according to the host's world axes. The
// origin is the included corner of (0,0). Pitch is in bytes. Positive cell
// size in world units. The outside value also applies to non-finite samples.
struct LightGrid {
    int width{},height{},pitch{};
    double cellSize{1},originX{},originY{};
    std::uint8_t outside{255};

    // -1 and count identify the two exterior intervals, even when a division
    // would round a valid point immediately below a boundary up to that edge.
    int cell(double value,double origin,int count) const {
        if (count<=0 || !(value>=origin)) return -1;
        const auto edge=[&](int i) { return std::fma(double(i),cellSize,origin); };
        if (value>=edge(count)) return count;
        int i=int(std::min(double(count-1), (value-origin)/cellSize));
        while (i>0 && value<edge(i)) --i;
        while (i+1<count && value>=edge(i+1)) ++i;
        return i;
    }
};

// Signed cell coordinates. The square footprint is clipped independently
// of its centre. At radius zero only the centre is affected.
struct LightEmitter {
    int x{},y{},radius{1};
    std::uint8_t center{255},neighbor{127};
    bool enabled{true};
};

namespace detail {
inline void copyLightGrid(std::vector<std::uint8_t>& output,const std::uint8_t* source,LightGrid grid) {
    const auto [width,height,pitch,size,x,y,outside]=grid;
    if (!source || width<=0 || height<=0 || pitch<width ||
        std::size_t(height)>output.max_size()/pitch || !(size>0) ||
        !std::isfinite(size) || !std::isfinite(x) || !std::isfinite(y))
        throw std::invalid_argument("Invalid light grid");
    output.resize(std::size_t(width)*height);
    for (int row=0;row<height;++row)
        std::copy_n(source+std::size_t(row)*pitch,width,output.data()+std::size_t(row)*width);
}

template<class Center,class Neighbor>
void illuminate(std::vector<std::uint8_t>& output,int width,int height,std::int64_t x,std::int64_t y,int radius,
                bool clipExterior,Center center,Neighbor neighbor) {
    if (x>=0 && y>=0 && x<width && y<height) {
        if (!center(output[std::size_t(y)*width+x])) return;
    } else if (!clipExterior) return;
    anyNeighbor(width,height,x,y,radius,false,[&](int col,int row) {
        auto& cell=output[std::size_t(row)*width+col];
        cell=neighbor(cell);
        return false;
    });
}
}

// Copy a pitched index plane into persistent caller-owned scratch, then apply
// square emitters in iterator order. The center policy can veto the whole
// footprint. Neighbours observe earlier writes. Positions are signed cell pairs.
// Here an exterior centre skips the entire emitter.
template<class Iterator,class Position,class Center,class Neighbour>
void prepareIndexedLightGrid(std::vector<std::uint8_t>& output,const std::uint8_t* source,
                             int width,int height,int pitch,int radius,Iterator first,Iterator last,
                             Position position,Center center,Neighbour neighbour) {
    if (radius<0) throw std::invalid_argument("Invalid light radius");
    detail::copyLightGrid(output,source,{width,height,pitch});
    for (;first!=last;++first) {
        const auto [x,y]=position(*first);
        if (x<0 || y<0 || x>=width || y>=height) continue;
        detail::illuminate(output,width,height,int(x),int(y),radius,false,center,neighbour);
    }
}

// One published plane for indexed selectors and standard RGB byte gains.
// All inputs are borrowed synchronously, including the pitched ambient image.
// Only publish/clear between frames. Concurrent readers can borrow pixels()
// until the next publication. Invalid dimensions or negative radii throw
// invalid_argument. A failed publication keeps the previous plane available.
class IndexedLightField {
public:
    // Rebuild from ambient on every publication. Maximum intensity wins at
    // overlaps, independent of order. An empty list publishes ambient only.
    template<class Emitters>
    void publish(LightGrid grid,const std::uint8_t* ambient,const Emitters& emitters) {
        detail::copyLightGrid(next_,ambient,grid);
        for (const LightEmitter& e:emitters) {
            if (e.radius<0) throw std::invalid_argument("Invalid light radius");
            if (!e.enabled) continue;
            detail::illuminate(next_,grid.width,grid.height,e.x,e.y,e.radius,true,
                [&](auto& value){ value=std::max(value,e.center);return true; },
                [&](auto value){ return std::max(value,e.neighbor); });
        }
        commit(grid);
    }

    // Ordered selectors may be non-monotone. An empty range uses the caller's
    // base selector instead of copying the plane. The original overload maps
    // unit cells from (0,0) and leaves the exterior at full intensity.
    template<class Iterator,class Position,class Center,class Neighbor>
    void publish(const std::uint8_t* source,int width,int height,int pitch,int radius,
                 Iterator first,Iterator last,Position position,Center center,Neighbor neighbor) {
        if (first==last) { clear(); return; }
        prepareIndexedLightGrid(next_,source,width,height,pitch,radius,first,last,position,center,neighbor);
        commit({width,height,pitch});
    }

    // Optional cache for a source revision that identifies all inputs.
    // Invalidate with clear() when replacing the source or a policy. The
    // revision becomes current only after successful publication.
    template<class... Args>
    bool refresh(std::uint64_t revision,Args&&... args) {
        if (current(revision)) return false;
        publish(std::forward<Args>(args)...);
        revision_=revision;
        return true;
    }
    bool current(std::uint64_t revision) const { return revision_==revision; }
    void clear() { pixels_.clear();grid_={};revision_.reset(); }
    const LightGrid& grid() const { return grid_; }
    const std::vector<std::uint8_t>& pixels() const { return pixels_; }

    // Outside a nonempty grid, checked cell queries throw. World queries
    // return grid.outside and use half-open cell bounds on both axes.
    template<class Base>
    std::uint8_t sample(unsigned x,unsigned y,Base base) const {
        if (pixels_.empty()) return base();
        if (x>=unsigned(grid_.width) || y>=unsigned(grid_.height)) throw std::out_of_range("Light field cell");
        return pixels_[std::size_t(y)*grid_.width+x];
    }
    std::uint8_t sampleWorld(double x,double y) const {
        const auto col=grid_.cell(x,grid_.originX,grid_.width);
        const auto row=grid_.cell(y,grid_.originY,grid_.height);
        if (col<0 || row<0 || col>=grid_.width || row>=grid_.height) return grid_.outside;
        return pixels_[std::size_t(row)*grid_.width+col];
    }
private:
    void commit(LightGrid grid) {
        grid_=grid;
        pixels_.swap(next_);
        revision_.reset();
    }
    LightGrid grid_{};
    std::optional<std::uint64_t> revision_;
    std::vector<std::uint8_t> pixels_,next_;
};
}
