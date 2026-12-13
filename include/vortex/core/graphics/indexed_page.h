#pragma once

#include <vortex/core/graphics/indexed_palette.h>
#include <vortex/core/graphics/pixel_canvas.h>
#include <vortex/core/graphics/texture.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <vector>

namespace vortex {
// An indexed page with cumulative annotations and an animated stamp. Unlike
// independent patches, both writes become part of the underlying index plane.
// generation identifies a base image and its append-only command stream.
// Changing generation, dimensions or shortening the stream replays the page.
// A color-key change regenerates the palette and remaps even earlier commands.
// A stamp-key change paints once after new commands. All keys are copied.
//
// Source and command storage are borrowed only during update. Callbacks run
// synchronously and never resize the canvas. draw(canvas, command) and
// stamp(canvas) return their modified half-open bounds (empty for no writes).
// Negative sizes throw. Origins may be outside the page. reset invalidates
// the cache. An exception during drawing requires a fresh replay next call.
// See tests/vortex/indexed_page.cpp and the installed room.
template<class ColorKey,class StampKey>
class IndexedPage {
public:
    void reset() { state_.reset(); }
    const std::vector<std::uint32_t>& pixels() const {
        if (!state_) throw std::logic_error("No indexed page");
        return pixels_;
    }
    template<class List,class Palette,class Draw,class Stamp>
    bool update(IndexedTextureSource source,std::uint64_t generation,ColorKey colors,StampKey pose,
                const List& commands,Palette paletteFor,Draw draw,Stamp stamp) {
        if (!source.valid() || std::size_t(source.width)>pixels_.max_size()/source.height)
            throw std::invalid_argument("Invalid page source");
        const auto w=source.width,h=source.height;
        const bool replay=!state_ || generation!=state_->generation || w!=state_->width ||
                          h!=state_->height || commands.size()<state_->count;
        const bool recolor=replay || !(colors==state_->colors);
        const bool paint=replay || !(pose==state_->pose);
        auto first=replay ? 0u : state_->count;
        if (!recolor && !paint && first==commands.size()) return false;
        reset();
        const IndexedRect full{0,0,w,h};
        if (replay) {
            const auto size=std::size_t(w)*h;
            indices_.resize(size);
            pixels_.resize(size);
            for (int y=0;y<h;++y) {
                const auto* row=source.indices+std::size_t(y)*source.rowStride();
                auto* out=indices_.data()+std::size_t(y)*w;
                if (source.xStride==1) std::copy_n(row,w,out);
                else for (int x=0;x<w;++x) out[x]=row[std::size_t(x)*source.xStride];
            }
        }
        if (recolor) palette_=paletteFor();
        const IndexedMaterial image{indices_.data(),w,h,palette_.data()};
        IndexedCanvas canvas(full,indices_);
        const auto publish=[&](IndexedRect bounds) {
            if (bounds.width<0 || bounds.height<0) throw std::invalid_argument("Invalid page coverage");
            if (recolor) return;
            bounds=intersectIndexed(bounds,full);
            if (bounds.width && bounds.height &&
                !composeIndexed(image,w,bounds,pixels_.data(),w,h,w,bounds))
                throw std::invalid_argument("Invalid page composition");
        };
        for (;first<commands.size();++first) publish(draw(canvas,commands[first]));
        if (paint) publish(stamp(canvas));
        if (recolor) image.write(pixels_.data(),w);
        state_.emplace(State{generation,w,h,commands.size(),colors,pose});
        return true;
    }
private:
    struct State {
        std::uint64_t generation;
        int width,height;
        std::size_t count;
        ColorKey colors;
        StampKey pose;
    };
    std::optional<State> state_;
    std::vector<std::uint8_t> indices_;
    std::vector<std::uint32_t> pixels_;
    palette::Pixels palette_;
};
}
