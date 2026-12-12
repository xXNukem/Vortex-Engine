#pragma once
#include "vortex/core/geometry/neighborhood.h"
#include <algorithm>
#include <cmath>
#include <utility>
#include <cstdint>
#include <vector>
#include <stdexcept>

// Synchronous operations. Supply exclusive access to mutable state during a call.
// Independent examples and edge cases: tests/vortex/simulation_mechanisms.cpp.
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
// Copy a pitched index plane into persistent caller-owned scratch, then apply
// square emitters in iterator order. The center policy can veto the whole
// footprint. Neighbours observe earlier writes. Positions are signed cell pairs.
template<class Iterator,class Position,class Center,class Neighbour>
void prepareIndexedLightGrid(std::vector<std::uint8_t>& output,const std::uint8_t* source,
                             int width,int height,int pitch,int radius,Iterator first,Iterator last,
                             Position position,Center center,Neighbour neighbour) {
    if (!source || width<=0 || height<=0 || pitch<width || radius<0 ||
        std::size_t(height)>output.max_size()/pitch)
        throw std::invalid_argument("Invalid light grid");
    output.resize(std::size_t(width)*height);
    for (int y=0;y<height;++y)
        std::copy_n(source+std::size_t(y)*pitch,width,output.data()+std::size_t(y)*width);
    for (;first!=last;++first) {
        const auto [x,y]=position(*first);
        if (x<0 || y<0 || x>=width || y>=height) continue;
        if (!center(output[std::size_t(y)*width+x])) continue;
        anyNeighbor(width,height,x,y,radius,false,[&](int col,int row) {
            auto& cell=output[std::size_t(row)*width+col];
            cell=neighbour(cell);
            return false;
        });
    }
}
// Sampled light selectors. An empty field uses the game's base selector.
// publish consumes emitter order and pitch synchronously; callers can borrow
// the resulting contiguous plane until the next publication.
class IndexedLightField {
public:
    template<class Iterator,class Position,class Center,class Neighbor>
    void publish(const std::uint8_t* source,int width,int height,int pitch,int radius,
                 Iterator first,Iterator last,Position position,Center center,Neighbor neighbor) {
        if (first==last) { clear(); return; }
        prepareIndexedLightGrid(pixels_,source,width,height,pitch,radius,first,last,position,center,neighbor);
        width_=width;
    }
    void clear() { pixels_.clear(); }
    template<class Base>
    std::uint8_t sample(unsigned x,unsigned y,Base base) const {
        if (pixels_.empty()) return base();
        if (x>=unsigned(width_) || y>=pixels_.size()/width_) throw std::out_of_range("Light field cell");
        return pixels_[std::size_t(y)*width_+x];
    }
private:
    int width_{};
    std::vector<std::uint8_t> pixels_;
};

}
