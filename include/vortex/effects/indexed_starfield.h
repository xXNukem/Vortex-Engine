#pragma once
#include <vortex/core/graphics/indexed_blit.h>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

namespace vortex::effects {
// Integer pinhole projection onto an indexed image. Positive depth faces the
// observer. A simulation sample stores its visible points in particle order
// before advancing depth. Repeated compositions preserve particle state.
struct Star { int x,y,depth; };
struct StarView { IndexedRect clip; int centerX,centerY,focal; };
class IndexedStarfield {
public:
    template<class Generate> void reset(std::size_t count,Generate generate) {
        stars_.resize(count);
        for (std::size_t i=0;i<count;++i) stars_[i]=generate(i);
        visible_.clear();
    }
    template<class Ink,class Depth>
    void advance(StarView view,Ink ink,Depth depth) {
        visible_.clear();
        for (auto& star:stars_) {
            if (star.depth<=0) throw std::invalid_argument("Nonpositive star depth");
            const auto x=view.centerX+std::int64_t(view.focal)*star.x/star.depth;
            const auto y=view.centerY+std::int64_t(view.focal)*star.y/star.depth;
            const bool inside=x>=view.clip.x && x<std::int64_t(view.clip.x)+view.clip.width &&
                              y>=view.clip.y && y<std::int64_t(view.clip.y)+view.clip.height;
            if (inside) visible_.push_back({x,y,std::uint8_t(ink(star.depth))});
            star.depth=depth(star.depth,inside);
        }
    }
    void draw(std::uint8_t* pixels,int width,int height,int pitch,std::uint8_t background) const {
        if (!pixels || width<=0 || height<=0 || pitch<width ||
            std::size_t(height)>std::numeric_limits<std::size_t>::max()/pitch)
            throw std::invalid_argument("Invalid starfield target");
        for (auto p:visible_) if (p.x>=0 && p.x<width && p.y>=0 && p.y<height) {
            auto& target=pixels[std::size_t(p.y)*pitch+p.x];
            if (target==background) target=p.ink;
        }
    }
private:
    struct Pixel { std::int64_t x,y;std::uint8_t ink; };
    std::vector<Star> stars_;
    std::vector<Pixel> visible_;
};
}
