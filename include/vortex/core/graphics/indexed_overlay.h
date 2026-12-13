#pragma once

#include "indexed_blit.h"
#include "vortex/core/frame_sequence.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>

namespace vortex {

// Origin in destination pixels. Delay in frame intervals, first in bank indices.
struct OverlayCue { int x,y; unsigned delay{},first{}; };
struct OverlayOffset { int x{},y{}; };

// Immediate RGBA composition. The caller owns a buffer of height rows, pitch
// in pixels, and disjoint, tightly packed indexed sources. All coordinates
// refer to the full surface and the optional clip is half-open inside it.
// Each call reads current material data synchronously. A null indices pointer
// skips a missing image. Invalid input throws, preserving earlier draw calls.
class IndexedOverlay {
public:
    IndexedOverlay(std::uint32_t* output,int width,int height,int pitch,
                   std::optional<IndexedRect> clip={})
        : output_(output),pitch_(pitch),clip_(clip.value_or(IndexedRect{0,0,width,height})) {
        if (!output || width<0 || height<0 || pitch<width ||
            clip_.x<0 || clip_.y<0 || clip_.width<0 || clip_.height<0 ||
            clip_.x>width-clip_.width || clip_.y>height-clip_.height)
            throw std::invalid_argument("Invalid overlay surface");
    }

    // Subtract the image-space pivot before clipping, including negative pivots.
    void draw(IndexedMaterial image,int x,int y,int pivotX=0,int pivotY=0) const {
        place(image,std::int64_t(x)-pivotX,std::int64_t(y)-pivotY,{0,0,image.width,image.height});
    }

    // Draw the leftmost floor(width * clamp(value/maximum,0,1)) columns.
    void prefix(IndexedMaterial image,int x,int y,int value,int maximum) const {
        if (maximum<=0) throw std::invalid_argument("Invalid overlay range");
        const int count=int(std::int64_t(image.width)*std::clamp(value,0,maximum)/maximum);
        if (count) place(image,x,y,{0,0,count,image.height});
    }

    // One source-row prefix on each side of the clip. The right reflection
    // paints last. Reversing the widths never reverses the image rows.
    template<std::size_t N>
    void mirrorRows(IndexedMaterial image,int y,const std::array<int,N>& widths,bool reverse=false) const {
        if (!image.indices) return;
        if (image.height<=0 || std::size_t(image.height)!=N ||
            std::any_of(widths.begin(),widths.end(),[&](int w){return w<0 || w>image.width;}))
            throw std::invalid_argument("Invalid overlay row mask");
        for (int row=0;row<image.height;++row) {
            const int count=widths[reverse?image.height-1-row:row];
            if (!count) continue;
            const IndexedRect source{0,row,count,1};
            place(image,clip_.x,std::int64_t(y)+row,source);
            place(image,clip_.x+clip_.width-count,std::int64_t(y)+row,source,true);
        }
    }

    // Draw active cues in input order. Elapsed and period use the same tick
    // unit. Each frame has a pixel offset and the next consecutive image.
    // resolve(index) returns a borrowed IndexedMaterial for this call only.
    // One-shot frames expire after a full interval. Sampling never advances a
    // clock, so a replay, seek or restart only changes the supplied elapsed.
    template<std::size_t N,class Cues,class Resolve>
    void animate(std::uint64_t elapsed,unsigned period,const std::array<OverlayOffset,N>& offsets,
                 const Cues& cues,Resolve resolve,Playback playback=Playback::once) const {
        static_assert(N>0 && N<=std::numeric_limits<unsigned>::max());
        if (!period) throw std::invalid_argument("Missing overlay period");
        const FrameSequence sequence{unsigned(N),playback};
        const auto step=elapsed/period;
        for (const OverlayCue& cue:cues) {
            if (step<cue.delay) continue;
            const auto pose=sequence.sample(step-cue.delay);
            if (pose.complete) continue;
            if (cue.first>std::numeric_limits<unsigned>::max()-pose.frame)
                throw std::overflow_error("Overlay image index out of range");
            const auto shift=offsets[pose.frame];
            const auto image=resolve(cue.first+pose.frame);
            place(image,std::int64_t(cue.x)+shift.x,std::int64_t(cue.y)+shift.y,
                  {0,0,image.width,image.height});
        }
    }

private:
    void place(IndexedMaterial image,std::int64_t x,std::int64_t y,IndexedRect source,bool reflect=false) const {
        if (!image.indices) return;
        if (!image.palette || image.width<=0 || image.height<=0)
            throw std::invalid_argument("Invalid overlay image");
        x-=clip_.x;
        y-=clip_.y;
        if (!clip_.width || !clip_.height || x>=clip_.width || y>=clip_.height ||
            x+source.width<=0 || y+source.height<=0) return;
        if (!composeIndexed(image,image.width,source,output_+std::size_t(clip_.y)*pitch_+clip_.x,
                            clip_.width,clip_.height,pitch_,{int(x),int(y),source.width,source.height},
                            IndexedSampling::Ratio,reflect))
            throw std::invalid_argument("Invalid overlay source");
    }
    std::uint32_t* output_;
    int pitch_;
    IndexedRect clip_;
};
}
