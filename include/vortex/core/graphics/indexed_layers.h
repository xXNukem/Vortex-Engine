#pragma once
#include "indexed_runs.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <utility>
#include <vector>

namespace vortex {
// Retained keyed patches in registration order. set redraws the owned source
// only after bounds, key or signature change. hide invalidates old coverage.
// repaint restores dirty areas of a tightly packed RGBA frame, draws optional
// borrowed base pieces, then replays intersecting indexed patches. Palette
// changes require invalidate(). All operations belong to one rendering context.
class IndexedLayers {
public:
    explicit IndexedLayers(std::size_t slots) : patches_(slots) {}
    // Owned zero-transparent overlay for CPU or device composition. Palette
    // and dimension changes repaint the entire frame. The returned reference
    // lasts until the next publication. Use publish or caller-owned repaint
    // consistently for one retained set (they consume the same dirty list).
    const std::vector<std::uint32_t>& publish(int width,int height,
                                              const std::array<std::uint32_t,256>& palette) {
        if (width<=0 || height<=0 || std::size_t(width)>frame_.max_size()/height)
            throw std::invalid_argument("Invalid overlay dimensions");
        const auto count=std::size_t(width)*height;
        if (frameWidth_!=width || frame_.size()!=count || palette!=palette_) {
            invalidate({0,0,width,height});
            blank_.assign(count,0);
            frame_.resize(count);
            frameWidth_=width;
            palette_=palette;
        }
        repaint(width,height,palette,blank_,frame_);
        return frame_;
    }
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
    // Retain ordered images below the keyed patches. A change invalidates both
    // old and new coverage. An optional occluding image is replayed only inside
    // each piece's coverage box (e.g. behind a window frame). For an independent
    // foreground, supply it as the final image instead. Resources are borrowed
    // only after successful replacement. Invalid placements leave the old set
    // intact, including its resource lifetime and pending coverage.
    template<class Range>
    void setPieces(const Range& images,IndexedPiece foreground={}) {
        const bool changedCover=!(foreground==occluder_);
        if (changedCover) {
            if (foreground.piece && !foreground.piece->valid())
                throw std::invalid_argument("Invalid indexed occluder");
            foreground.bounds();
        }
        // Validate changes before retaining any candidate. An unchanged
        // frame does not allocate or rescan an image's individual runs.
        struct Update { std::size_t slot; Entry value; };
        std::vector<Update> changes;
        std::size_t count=0;
        for (const auto& image:images) {
            const auto slot=count++;
            if (slot<pieces_.size() && image==pieces_[slot].image) continue;
            if (image.piece && !image.piece->valid())
                throw std::invalid_argument("Invalid indexed run image");
            changes.push_back({slot,{image,image.bounds()}});
        }
        if (count==pieces_.size() && changes.empty() && !changedCover) return;
        // Potential allocations complete before the first borrowed pointer
        // changes. Invalidations on allocation failure are safe to replay.
        if (changedCover) for (const auto& entry:pieces_) invalidate(entry.box);
        for (const auto& change:changes) {
            if (!changedCover && change.slot<pieces_.size()) invalidate(pieces_[change.slot].box);
            invalidate(change.value.box);
        }
        if (!changedCover)
            for (auto i=count;i<pieces_.size();++i) invalidate(pieces_[i].box);
        pieces_.resize(count);
        for (const auto& change:changes) pieces_[change.slot]=change.value;
        occluder_=foreground;
    }
    void clear() {
        for (std::size_t i=0;i<patches_.size();++i) hide(i);
        setPieces(std::array<IndexedPiece,0>{});
    }

    template<class Pieces,class Bounds,class Draw>
    bool repaint(int width,int height,const std::array<std::uint32_t,256>& palette,
                 const std::vector<std::uint32_t>& base,std::vector<std::uint32_t>& output,
                 const Pieces& pieces,Bounds bounds,Draw draw) {
        if (dirty_.empty()) return false;
        if (width<=0 || height<=0 || std::size_t(width)>base.size()/height || output.size()<base.size())
            throw std::invalid_argument("Incomplete layer framebuffer");
        for (auto dirty:dirty_) {
            const auto area=intersectIndexed(dirty,{0,0,width,height});
            if (!area.width || !area.height) continue;
            for (int y=0;y<area.height;++y) {
                const auto offset=std::size_t(area.y+y)*width+area.x;
                std::copy_n(base.data()+offset,area.width,output.data()+offset);
            }
            for (const auto& entry:pieces_) {
                const auto part=intersectIndexed(area,entry.box);
                if (!part.width || !part.height) continue;
                entry.image.compose(part,palette,output,width);
                occluder_.compose(part,palette,output,width);
            }
            for (const auto& piece:pieces) {
                const auto part=intersectIndexed(area,bounds(piece));
                if (part.width && part.height) draw(piece,part);
            }
            for (const auto& patch:patches_) {
                const auto part=intersectIndexed(area,patch.box);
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
    struct Patch {
        IndexedRect box{};
        int key{};
        std::vector<int> signature;
        std::vector<std::uint8_t> pixels;
    };
    struct Entry { IndexedPiece image; IndexedRect box; };
    std::vector<Entry> pieces_;
    IndexedPiece occluder_{};
    std::vector<Patch> patches_;
    std::vector<IndexedRect> dirty_;
    int frameWidth_{};
    std::array<std::uint32_t,256> palette_{};
    std::vector<std::uint32_t> blank_,frame_;
};
}
