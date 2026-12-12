#pragma once
#include "vortex/core/graphics/indexed_blit.h"
#include <array>
#include <limits>
#include <vector>
#include <stdexcept>

namespace vortex {
// Retained keyed patches in registration order. set redraws the owned source
// only after bounds, key or signature change. hide invalidates old coverage.
// repaint restores dirty areas of a tightly packed RGBA frame, draws optional
// borrowed base pieces, then replays intersecting indexed patches. Palette
// changes require invalidate(). All operations belong to one rendering context.
class IndexedLayers {
public:
    explicit IndexedLayers(std::size_t slots) : patches_(slots) {}
    void invalidate(IndexedRect box) {
        if (box.width>0 && box.height>0) dirty_.push_back(box);
    }
    template<class Signature,class Draw>
    void set(std::size_t slot,IndexedRect box,int key,const Signature& signature,Draw draw) {
        auto& patch=patches_.at(slot);
        if (box.width<0 || box.height<0 || key < -1 || key>255 ||
            (box.height && std::size_t(box.width)>patch.pixels.max_size()/box.height))
            throw std::invalid_argument("Invalid indexed layer");
        const auto old=patch.box;
        const bool same=old.x==box.x && old.y==box.y && old.width==box.width && old.height==box.height;
        if (same && key==patch.key &&
            std::equal(signature.begin(),signature.end(),patch.signature.begin(),patch.signature.end())) return;
        Patch next{box,key,{signature.begin(),signature.end()},{}};
        next.pixels.assign(std::size_t(box.width)*box.height,static_cast<std::uint8_t>(key));
        draw(next.pixels);
        if (next.pixels.size()!=std::size_t(box.width)*box.height)
            throw std::invalid_argument("Incomplete indexed patch");
        if (!same) invalidate(old);
        invalidate(box);
        patch=std::move(next);
    }
    void hide(std::size_t slot) {
        auto& patch=patches_.at(slot);
        invalidate(patch.box);
        patch.box={};
        patch.signature.clear();
    }
    template<class Pieces,class Bounds,class Draw>
    bool repaint(int width,int height,const std::array<std::uint32_t,256>& palette,
                 const std::vector<std::uint32_t>& base,std::vector<std::uint32_t>& output,
                 const Pieces& pieces,Bounds bounds,Draw draw) {
        if (dirty_.empty()) return false;
        if (width<=0 || height<=0 || std::size_t(width)>base.size()/height || output.size()<base.size())
            throw std::invalid_argument("Incomplete layer framebuffer");
        for (auto dirty:dirty_) {
            const auto area=intersection(dirty,{0,0,width,height});
            if (!area.width || !area.height) continue;
            for (int y=0;y<area.height;++y) {
                const auto offset=std::size_t(area.y+y)*width+area.x;
                std::copy_n(base.data()+offset,area.width,output.data()+offset);
            }
            for (const auto& piece:pieces) {
                const auto part=intersection(area,bounds(piece));
                if (part.width && part.height) draw(piece,part);
            }
            for (const auto& patch:patches_) {
                const auto part=intersection(area,patch.box);
                if (!part.width || !part.height) continue;
                IndexedRect src{part.x-patch.box.x,part.y-patch.box.y,part.width,part.height};
                if (!composeIndexed({patch.pixels.data(),patch.box.width,patch.box.height,palette.data(),
                                     nullptr,patch.key},patch.box.width,src,output.data(),width,height,width,part))
                    throw std::logic_error("Invalid indexed layer composition");
            }
        }
        dirty_.clear();
        return true;
    }
    bool repaint(int width,int height,const std::array<std::uint32_t,256>& palette,
                 const std::vector<std::uint32_t>& base,std::vector<std::uint32_t>& output) {
        return repaint(width,height,palette,base,output,std::array<IndexedRect,0>{},
                       [](auto box){return box;},[](auto,auto){});
    }
private:
    static IndexedRect intersection(IndexedRect a,IndexedRect b) {
        const int x=std::max(a.x,b.x),y=std::max(a.y,b.y);
        const auto right=std::min(std::int64_t(a.x)+a.width,std::int64_t(b.x)+b.width);
        const auto bottom=std::min(std::int64_t(a.y)+a.height,std::int64_t(b.y)+b.height);
        return {x,y,int(std::max<std::int64_t>(0,right-x)),int(std::max<std::int64_t>(0,bottom-y))};
    }
    struct Patch {
        IndexedRect box{};
        int key{};
        std::vector<int> signature;
        std::vector<std::uint8_t> pixels;
    };
    std::vector<Patch> patches_;
    std::vector<IndexedRect> dirty_;
};
}
