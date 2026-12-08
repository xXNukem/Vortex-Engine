#pragma once
#include "indexed_material.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace vortex {
struct IndexedRect { int x,y,width,height; };

// Fixed16 truncates the step before traversal. Ratio truncates each mapped coordinate.
enum class IndexedSampling { Fixed16, Ratio };
struct IndexedTransform {
    bool flipX=false, flipY=false;
    const std::uint8_t* translation=nullptr; // Optional borrowed 256-entry table, applied after keying.
    // Zero uses inverse sampling. In (0,1], source columns are visited left to
    // right at dst.x + trunc(float(column)*columnScale), clipped to dst.width.
    // Later non-key samples win collisions. Rows retain the selected inverse sampler.
    float columnScale=0;
};

namespace detail {
template<class Pixel, class Write>
bool visitIndexed(const std::uint8_t* source,int width,int height,int pitch,IndexedRect src,
                  Pixel* destination,int dstWidth,int dstHeight,int dstPitch,IndexedRect dst,
                  IndexedSampling sampling,IndexedTransform transform,Write write) {
    if(!(transform.columnScale>=0 && transform.columnScale<=1) || !source || !destination || pitch<width || dstPitch<dstWidth ||
       width<0 || height<0 || dstWidth<0 || dstHeight<0 ||
       src.x<0 || src.y<0 || src.width<=0 || src.height<=0 ||
       src.x>width-src.width || src.y>height-src.height ||
       dst.width<=0 || dst.height<=0) return false;
    const auto stepX=(std::int64_t(src.width)<<16)/dst.width;
    const auto stepY=(std::int64_t(src.height)<<16)/dst.height;
    const int left=std::max(0,dst.x),top=std::max(0,dst.y);
    const auto right=std::min<std::int64_t>(dstWidth,std::int64_t(dst.x)+dst.width);
    const auto bottom=std::min<std::int64_t>(dstHeight,std::int64_t(dst.y)+dst.height);
    if(left>=right || top>=bottom) return true;
    const auto sample=[sampling](std::int64_t pos,std::int64_t step,int original,int scaled) {
        return sampling==IndexedSampling::Fixed16 ? (pos*step)>>16 : pos*original/scaled;
    };
    for(int y=top;y<bottom;++y) {
        const auto sy=sample(std::int64_t(y)-dst.y,stepY,src.height,dst.height);
        const auto* row=source+std::size_t(src.y+(transform.flipY?src.height-1-sy:sy))*pitch+src.x;
        auto* out=destination+std::size_t(y)*dstPitch+left;
        if(transform.columnScale>0) {
            for(int col=0;col<src.width;++col) {
                const auto x=std::int64_t(dst.x)+std::int64_t(float(col)*transform.columnScale);
                if(x>=right) break;
                if(x>=left) write(out[x-left],row[transform.flipX?src.width-1-col:col]);
            }
            continue;
        }
        if(src.width==dst.width && !transform.flipX) {
            const auto* input=row+(std::int64_t(left)-dst.x);
            for(int x=left;x<right;++x) write(*out++,*input++);
            continue;
        }
        for(int x=left;x<right;++x,++out) {
            const auto sx=sample(std::int64_t(x)-dst.x,stepX,src.width,dst.width);
            write(*out,row[transform.flipX?src.width-1-sx:sx]);
        }
    }
    return true;
}
}

// Disjoint borrowed byte images. Pitches are bytes. Destination clipping preserves
// the unclipped fixed-point phase. A key of -1 copies every index.
inline bool blitIndexed(const std::uint8_t* source,int width,int height,int pitch,IndexedRect src,
                        std::uint8_t* destination,int dstWidth,int dstHeight,int dstPitch,
                        IndexedRect dst,int key,IndexedTransform transform) {
    if(key < -1 || key>255) return false;
    return detail::visitIndexed(source,width,height,pitch,src,destination,dstWidth,dstHeight,dstPitch,
        dst,IndexedSampling::Fixed16,transform,
        [=](std::uint8_t& out,std::uint8_t index) {
            if(index!=key) out=transform.translation?transform.translation[index]:index;
        });
}
inline bool blitIndexed(const std::uint8_t* source,int width,int height,int pitch,IndexedRect src,
                        std::uint8_t* destination,int dstWidth,int dstHeight,int dstPitch,
                        IndexedRect dst,int key=-1) {
    return blitIndexed(source,width,height,pitch,src,destination,dstWidth,dstHeight,dstPitch,dst,key,{});
}

// Borrowed indexed source and disjoint packed RGBA destination. Pitches are in
// elements. Keyed samples preserve destination; all others copy palette alpha.
inline bool composeIndexed(const IndexedMaterial& material,int pitch,IndexedRect src,
                           std::uint32_t* destination,int width,int height,int dstPitch,IndexedRect dst,
                           IndexedSampling sampling, bool flipX,bool flipY,float columnScale) {
    if(!material.palette) return false;
    return detail::visitIndexed(material.indices,material.width,material.height,pitch,src,
        destination,width,height,dstPitch,dst,sampling,{flipX,flipY,nullptr,columnScale},
        [&](std::uint32_t& out,std::uint8_t index) {
            const auto mapped=material.translation?material.translation[index]:index;
            if((material.keyAfterTranslation?mapped:index)!=material.key) out=material.palette[mapped];
        });
}
inline bool composeIndexed(const IndexedMaterial& material,int pitch,IndexedRect src,
                           std::uint32_t* destination,int width,int height,int dstPitch,IndexedRect dst,
                           IndexedSampling sampling=IndexedSampling::Ratio,bool flipX=false,bool flipY=false) {
    return composeIndexed(material,pitch,src,destination,width,height,dstPitch,dst,sampling,flipX,flipY,0);
}

}
