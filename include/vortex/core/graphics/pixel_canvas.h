#pragma once
#include "indexed_runs.h"
#include "integer_line.h"

#include <climits>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace vortex {
struct PixelPoint { int x,y; };

// A borrowed rectangular view of a pixel vector. Box coordinates are absolute
// logical pixels, right and bottom exclusive. Pitch and offset count elements.
// Do not resize or concurrently edit the backing vector. Invalid extents throw
// before drawing. See tests/vortex/map_view.cpp for rounding, clipping and ties.
template<class Pixel>
class PixelCanvas {
public:
    const IndexedRect box;
    std::vector<Pixel>& pixels;
    PixelCanvas(IndexedRect area,std::vector<Pixel>& buffer,int pitch=0,std::size_t offset=0)
        : box(area),pixels(buffer),pitch_(pitch?pitch:area.width),offset_(offset) {
        if (box.width<=0 || box.height<=0 || pitch_<box.width || offset_>pixels.size() ||
            std::int64_t(box.x)+box.width-1>INT_MAX || std::int64_t(box.y)+box.height-1>INT_MAX ||
            std::uint64_t(box.height-1)*pitch_+box.width>pixels.size()-offset_)
            throw std::invalid_argument("Invalid pixel canvas");
    }
    PixelCanvas window(IndexedRect sub) const {
        if (sub.x<box.x || sub.y<box.y || std::int64_t(sub.x)+sub.width>std::int64_t(box.x)+box.width ||
            std::int64_t(sub.y)+sub.height>std::int64_t(box.y)+box.height || sub.width<=0 || sub.height<=0)
            throw std::invalid_argument("Invalid canvas clip");
        return {sub,pixels,pitch_,index(sub.x,sub.y)};
    }
    void dot(int x,int y,Pixel color) const {
        if (unsigned(x)-unsigned(box.x)<unsigned(box.width) &&
            unsigned(y)-unsigned(box.y)<unsigned(box.height)) pixels[index(x,y)]=color;
    }
    void fill(int x,int y,int width,int height,Pixel color,bool alternate=false) const {
        const auto dx=std::int64_t(x)-box.x,dy=std::int64_t(y)-box.y;
        if (width<0 || height<0) throw std::invalid_argument("Invalid fill extent");
        if (dx>=box.width || dy>=box.height || dx+width<=0 || dy+height<=0) return;
        fillRect(pixels.data()+offset_,box.width,box.height,pitch_,{int(dx),int(dy),width,height},color,alternate);
    }
    void border(IndexedRect rect,Pixel color) const {
        const auto right=std::int64_t(rect.x)+rect.width-1,bottom=std::int64_t(rect.y)+rect.height-1;
        if (rect.width<=0 || rect.height<=0 || right>INT_MAX || bottom>INT_MAX)
            throw std::invalid_argument("Invalid border extent");
        fill(rect.x,rect.y,rect.width,1,color);
        fill(rect.x,int(bottom),rect.width,1,color);
        fill(rect.x,rect.y,1,rect.height,color);
        fill(int(right),rect.y,1,rect.height,color);
    }

    // Same order and tie policy as visitIntegerLine.
    void line(int x,int y,int u,int v,Pixel color,VerticalEndpoint end=VerticalEndpoint::Include) const {
        paint({x,y},{u,v},color,false,end,0);
    }
    // Preserve endpoint order and defer minor steps at exact half ties. A
    // nonzero dash paints that many pixels, then skips the same number.
    void stroke(PixelPoint a,PixelPoint b,Pixel color,unsigned dash=0) const {
        paint(a,b,color,true,VerticalEndpoint::Include,dash);
    }
private:
    int pitch_;
    std::size_t offset_;
    std::size_t index(int x,int y) const { return offset_+std::size_t(y-box.y)*pitch_+(x-box.x); }
    void paint(PixelPoint a,PixelPoint b,Pixel color,bool directed,VerticalEndpoint end,unsigned dash) const {
        line_detail::visit(a.x,a.y,b.x,b.y,directed,end,box.x,box.y,box.x+(box.width-1),box.y+(box.height-1),
            [&](int x,int y,unsigned i){ if (!dash || (i/dash)%2==0) pixels[index(x,y)]=color; });
    }
};

// A tightly packed indexed HUD patch, addressed in the same absolute space.
// Images are borrowed during one call. Missing/invalid raw images are errors.
// Disjoint runs are clipped before translation into patch coordinates.
class IndexedCanvas : public PixelCanvas<std::uint8_t> {
public:
    IndexedCanvas(IndexedRect area,std::vector<std::uint8_t>& output) : PixelCanvas(area,output) {
        if (output.size()!=std::size_t(area.width)*area.height)
            throw std::invalid_argument("Invalid indexed patch size");
    }
    void image(const std::uint8_t* src,int w,int h,int x,int y,int key) const {
        const auto dx=std::int64_t(x)-box.x,dy=std::int64_t(y)-box.y;
        if (!src || w<=0 || h<=0 || key< -1 || key>255) throw std::invalid_argument("Invalid indexed image");
        if (dx>=box.width || dy>=box.height || dx+w<=0 || dy+h<=0) return;
        if (!blitIndexed(src,w,h,w,{0,0,w,h},pixels.data(),box.width,box.height,box.width,
                         {int(dx),int(dy),w,h},key))
            throw std::invalid_argument("Invalid patch blit");
    }
    void piece(const IndexedRunImage& image,int x,int y) const {
        const auto dx=std::int64_t(x)-box.x,dy=std::int64_t(y)-box.y;
        const auto bounds=IndexedPiece{&image}.bounds();
        if (dx>=box.width || dy>=box.height || dx+bounds.width<=0 || dy+bounds.height<=0) return;
        IndexedPiece{&image,int(dx),int(dy)}.blit({0,0,box.width,box.height},pixels,box.width);
    }
};
}
