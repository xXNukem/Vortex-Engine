#pragma once
#include <algorithm>
#include <cmath>
#include <functional>
#include <array>
#include <tuple>
#include <vector>
#include <cstddef>
#include <cstdint>

namespace vortex {
// Largest centred viewport in output pixels. Keep the two aspect factors
// separate to preserve a caller's multiplication/division order. Empty on
// invalid input. See presentation_sdl and core_geometry.
struct FrameRect { float x{},y{},width{},height{}; };
inline FrameRect centeredFrame(int width,int height,float aspectWidth,float aspectHeight=1.f) {
    if (width<=0 || height<=0 || !(aspectWidth>0) || !(aspectHeight>0) ||
        !std::isfinite(aspectWidth) || !std::isfinite(aspectHeight)) return {};
    const float w=std::min(float(width),float(height)*aspectWidth/aspectHeight);
    const float h=w*aspectHeight/aspectWidth;
    if (!(w>0 && h>0 && std::isfinite(h))) return {};
    return {(width-w)*.5f,(height-h)*.5f,w,h};
}

// Rotate one texel toward the first position along a strided image line.
// Each disjoint plane starts at its first participating texel and has the
// same stride in elements (negative for reverse traversal). All count texels
// must be accessible. Empty and one-texel lines are unchanged.
template<class... Pixel>
void rotateTexelLine(std::size_t count, std::ptrdiff_t stride, Pixel*... planes) {
    if (count < 2) return;
    const auto first = std::make_tuple(*planes...);
    for (std::size_t i = 1; i < count; ++i) {
        ((*planes = planes[stride]), ...);
        ((planes += stride), ...);
    }
    std::tie(*planes...) = first;
}

// Map a logical edge or pixel centre onto a positive physical extent. Positions
// and scale must be finite. Edges round to the nearest boundary, samples select
// the containing texel and clamp to the image.
struct PixelAxis {
    double scale;
    int extent;
    int edge(double position) const {
        return int(std::lround(std::clamp(position*scale,0.,double(extent))));
    }
    int sample(double position) const {
        return int(std::clamp((position+.5)*scale,0.,double(extent-1)));
    }
};
// A palette addressed by the sum of quantized R,G,B. A reserved input can
// instead produce a marker for composition with a resident background.
inline bool applyChannelSumPalette(std::vector<std::uint32_t>& pixels,unsigned maximum,
    const std::vector<std::uint32_t>& colors,bool preserveZero=false,std::uint32_t marker=0) {
    if (maximum>255 || colors.size()!=1+3*maximum) return false;
    for (auto& pixel:pixels) {
        if (preserveZero && pixel==0) { pixel=marker; continue; }
        const auto channel=[&](unsigned shift) { return (((pixel>>shift)&255)*maximum+127)/255; };
        pixel=colors[channel(24)+channel(16)+channel(8)];
    }
    return true;
}
using ChannelTables = std::array<std::array<std::uint32_t,256>,3>;
// Build the same pointwise RGB transfer for indexed and packed frames.
template<class Transform> ChannelTables makeChannelTables(Transform transform) {
    ChannelTables table;
    for (unsigned channel=0;channel<3;++channel)
        for (unsigned byte=0;byte<256;++byte)
            table[channel][byte]=std::uint32_t(std::uint8_t(transform(channel,byte)))<<(24-8*channel);
    return table;
}
// Table entries occupy their respective R, G and B bit fields of RGBA8888.
// Buffers may coincide or be disjoint. Opaque output replaces alpha with 255.
inline void applyChannelTables(const std::uint32_t* src,std::uint32_t* dst,std::size_t count,
                               const ChannelTables& table,bool opaque=false) {
    for(std::size_t i=0;i<count;++i) {
        const auto color=src[i];
        dst[i]=table[0][color>>24] | table[1][(color>>16)&255] |
               table[2][(color>>8)&255] | (opaque?255u:(color&255));
    }
}
// Destination points at the region's top left. Inverse mapping in destination
// units samples pixel centres, clamping to the valid source image edges.
// Aliases are processed top-to-bottom, left-to-right, including on the 1:1 path.
inline void blitNearest(const std::uint32_t* src,int width,int height,int srcPitch,
                        std::uint32_t* dst,int dstPitch,int columns,int rows,
                        double offsetX,double offsetY,double stepX,double stepY) {
    if(width<=0 || height<=0 || columns<=0 || rows<=0) return;
    if(stepX==1 && stepY==1 && offsetX>=0 && offsetY>=0 &&
       offsetX<=width-columns && offsetY<=height-rows &&
       std::floor(offsetX)==offsetX && std::floor(offsetY)==offsetY) {
        const auto* input=src+std::size_t(offsetY)*srcPitch+int(offsetX);
        const std::less<const std::uint32_t*> before;
        for(int y=0;y<rows;++y) {
            const auto* row=input+std::size_t(y)*srcPitch;
            auto* out=dst+std::size_t(y)*dstPitch;
            if(out==row) continue;
            if(before(row,out+columns) && before(out,row+columns)) {
                // Preserve the forward traversal when a write changes a later sample.
                for(int x=0;x<columns;++x) out[x]=row[x];
            } else {
                std::copy_n(row,columns,out);
            }
        }
        return;
    }
    for(int y=0;y<rows;++y) {
        const int sy=PixelAxis{stepY,height}.sample(offsetY+y);
        for(int x=0;x<columns;++x) {
            const int sx=PixelAxis{stepX,width}.sample(offsetX+x);
            dst[std::size_t(y)*dstPitch+x]=src[std::size_t(sy)*srcPitch+sx];
        }
    }
}
// Restore packed RGBA outside the half-open retained rectangle. Pitches are
// in pixels and must cover width. Reversed/empty bounds restore the full image.
// Clip coordinates before addressing either buffer. Aliases follow the original
// top-to-bottom, left-to-right traversal (no implied snapshot).
inline void restoreOutsideRect(const std::uint32_t* background,int srcPitch,
                               std::uint32_t* frame,int dstPitch,int width,int height,
                               int left,int top,int right,int bottom) {
    if(width<=0 || height<=0) return;
    left=std::clamp(left,0,width);
    right=std::clamp(right,0,width);
    for(int y=0;y<height;++y) {
        const auto* src=background+std::size_t(y)*srcPitch;
        auto* dst=frame+std::size_t(y)*dstPitch;
        if(y<top || y>=bottom || left>=right) {
            blitNearest(src,width,1,srcPitch,dst,dstPitch,width,1,0,0,1,1);
        } else {
            blitNearest(src,width,1,srcPitch,dst,dstPitch,left,1,0,0,1,1);
            blitNearest(src,width,1,srcPitch,dst+right,dstPitch,width-right,1,right,0,1,1);
        }
    }
}

}
