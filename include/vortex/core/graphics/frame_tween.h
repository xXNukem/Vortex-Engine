#pragma once
#include "indexed_blit.h"

#include <climits>
#include <cstdint>
#include <stdexcept>

namespace vortex {
// Integer animation at a signed offset, in the same units as duration.
// Truncate each displacement towards zero before adding its origin. Offsets
// beyond the endpoints extrapolate (for travel off screen). Invalid intervals,
// unrepresentable coordinates and negative rectangle sizes throw before writing.
// See tests/vortex/timeline.cpp.
class FrameTween {
public:
    FrameTween(int offset,int duration) : offset_(offset),duration_(duration) {
        if (duration<=0) throw std::invalid_argument("Invalid animation interval");
    }
    int between(int from,int to) const {
        return coordinate(from+(std::int64_t(to)-from)*offset_/duration_);
    }
    // Position and size have independent rounding.
    IndexedRect rectangle(IndexedRect from,IndexedRect to) const {
        const auto w=between(from.width,to.width),h=between(from.height,to.height);
        if (w<0 || h<0) throw std::invalid_argument("Negative animated size");
        return {between(from.x,to.x),between(from.y,to.y),w,h};
    }
    // Half-open edges move independently from a common point. This differs
    // from interpolating the width, even on a perfectly centred expansion.
    IndexedRect expand(int x,int y,IndexedRect target) const {
        if (target.width<0 || target.height<0) throw std::invalid_argument("Negative reveal size");
        const int left=between(x,target.x),top=between(y,target.y);
        const int right=between(x,coordinate(std::int64_t(target.x)+target.width));
        const int bottom=between(y,coordinate(std::int64_t(target.y)+target.height));
        if (right<left || bottom<top) throw std::invalid_argument("Reversed reveal");
        return {left,top,coordinate(std::int64_t(right)-left),coordinate(std::int64_t(bottom)-top)};
    }
    // Keep the new RGBA frame inside the animated opening. Borrow both images
    // for this call only. Pitches are in pixels. Same traversal and alias
    // rules as restoreOutsideRect, including a zero-size initial opening.
    void reveal(const std::uint32_t* background,int srcPitch,std::uint32_t* frame,int dstPitch,
                int width,int height,int x,int y,IndexedRect target) const {
        if (!background || !frame || width<=0 || height<=0 || srcPitch<width || dstPitch<width)
            throw std::invalid_argument("Invalid animated image");
        const auto r=expand(x,y,target);
        restoreOutsideRect(background,srcPitch,frame,dstPitch,width,height,r.x,r.y,r.x+r.width,r.y+r.height);
    }
private:
    static int coordinate(std::int64_t v) {
        if (v<INT_MIN || v>INT_MAX) throw std::overflow_error("Animation coordinate overflow");
        return int(v);
    }
    int offset_,duration_;
};
}
