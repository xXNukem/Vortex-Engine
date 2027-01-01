#pragma once
#include "indexed_material.h"
#include <algorithm>
#include <array>
#include <climits>
#include <cstddef>
#include <cstdint>

namespace vortex {
struct IndexedRect { int x,y,width,height; };

// Intersection of half-open rectangles, clipping empty extents to zero.
inline IndexedRect intersectIndexed(IndexedRect a,IndexedRect b) {
    const int x=std::max(a.x,b.x),y=std::max(a.y,b.y);
    const auto right=std::min(std::int64_t(a.x)+a.width,std::int64_t(b.x)+b.width);
    const auto bottom=std::min(std::int64_t(a.y)+a.height,std::int64_t(b.y)+b.height);
    return {x,y,int(std::max<std::int64_t>(0,right-x)),int(std::max<std::int64_t>(0,bottom-y))};
}

// Fixed16 truncates the step before traversal. Ratio truncates each mapped coordinate.
enum class IndexedSampling { Fixed16, Ratio };
struct IndexedTransform {
    bool flipX=false, flipY=false;
    const std::uint8_t* translation=nullptr; // Optional borrowed 256-entry table, applied after keying.
    // Zero uses inverse sampling. In (0,1], source columns are visited left to
    // right at dst.x + trunc(float(column)*columnScale), clipped to dst.width.
    // Later non-key samples win collisions. Rows retain the selected inverse sampler.
    float columnScale=0;
    bool columnMajor=false; // Input pitch then separates columns, in bytes.
    // Let src.x start anywhere and wrap samples horizontally at the image
    // edges. Mirroring and scaling apply to the entire requested window.
    bool wrapX=false;
};

namespace detail {
inline const std::uint8_t* indexedLine(const std::uint8_t* source,std::size_t line,int pitch) {
    return source+line*pitch;
}
template<std::size_t N>
const std::uint8_t* indexedLine(const std::array<std::uint8_t,N>* source,std::size_t line,int) {
    return source[line].data();
}
template<class Source, class Pixel, class Write>
bool visitIndexed(const Source* source,int width,int height,int pitch,IndexedRect src,
                  Pixel* destination,int dstWidth,int dstHeight,int dstPitch,IndexedRect dst,
                  IndexedSampling sampling,IndexedTransform transform,Write write) {
    if (!source || width <= 0 || height <= 0 || pitch < (transform.columnMajor ? height : width))
        return false;
    if (!destination || dstWidth < 0 || dstHeight < 0 || dstPitch < dstWidth ||
        dst.width <= 0 || dst.height <= 0) return false;
    if (src.width <= 0 || src.height <= 0 || src.y < 0 || src.y > height - src.height ||
        (!transform.wrapX && (src.x < 0 || src.x > width - src.width))) return false;
    if (!(transform.columnScale >= 0 && transform.columnScale <= 1)) return false;

    const auto [left, top, columns, rows] = intersectIndexed(dst, {0, 0, dstWidth, dstHeight});
    if (!columns || !rows) return true;
    const int right = left + columns, bottom = top + rows;
    const auto stepX=(std::int64_t(src.width)<<16)/dst.width;
    const auto stepY=(std::int64_t(src.height)<<16)/dst.height;
    const auto sample=[sampling](std::int64_t pos,std::int64_t step,int original,int scaled) {
        return sampling==IndexedSampling::Fixed16 ? (pos*step)>>16 : pos*original/scaled;
    };
    for(int y=top;y<bottom;++y) {
        const auto sy=sample(std::int64_t(y)-dst.y,stepY,src.height,dst.height);
        const auto rowIndex=std::size_t(src.y+(transform.flipY?src.height-1-sy:sy));
        const auto* row=transform.columnMajor ? nullptr : indexedLine(source,rowIndex,pitch);
        const auto read=[&](std::int64_t column) {
            auto x=src.x+(transform.flipX?src.width-1-column:column);
            if(transform.wrapX) {
                x%=width;
                if(x<0) x+=width;
            }
            return row ? row[x] : indexedLine(source,std::size_t(x),pitch)[rowIndex];
        };
        auto* out=destination+std::size_t(y)*dstPitch+left;
        if(transform.columnScale>0) {
            for(int col=0;col<src.width;++col) {
                const auto x=std::int64_t(dst.x)+std::int64_t(float(col)*transform.columnScale);
                if(x>=right) break;
                if(x>=left) write(out[x-left],read(col));
            }
            continue;
        }
        if(src.width==dst.width && !transform.flipX && !transform.wrapX && row) {
            const auto* input=row+src.x+(std::int64_t(left)-dst.x);
            for(int x=left;x<right;++x) write(*out++,*input++);
            continue;
        }
        for(int x=left;x<right;++x,++out) {
            const auto sx=sample(std::int64_t(x)-dst.x,stepX,src.width,dst.width);
            write(*out,read(sx));
        }
    }
    return true;
}
template<class Source>
bool copyIndexed(const Source* source,int width,int height,int pitch,IndexedRect src,
                 std::uint8_t* destination,int dstWidth,int dstHeight,int dstPitch,
                 IndexedRect dst,int key,IndexedTransform transform) {
    if(key < -1 || key>255) return false;
    return visitIndexed(source,width,height,pitch,src,destination,dstWidth,dstHeight,dstPitch,
        dst,IndexedSampling::Fixed16,transform,
        [=](std::uint8_t& out,std::uint8_t index) {
            if(index!=key) out=transform.translation?transform.translation[index]:index;
        });
}
}

// Disjoint borrowed byte images. Pitches are bytes. Destination clipping preserves
// the unclipped fixed-point phase. A key of -1 copies every index. Invalid inputs
// return false before writing. A fully clipped window succeeds without writes.
inline bool blitIndexed(const std::uint8_t* source,int width,int height,int pitch,IndexedRect src,
                        std::uint8_t* destination,int dstWidth,int dstHeight,int dstPitch,
                        IndexedRect dst,int key,IndexedTransform transform) {
    return detail::copyIndexed(source,width,height,pitch,src,destination,dstWidth,dstHeight,dstPitch,
                               dst,key,transform);
}
inline bool blitIndexed(const std::uint8_t* source,int width,int height,int pitch,IndexedRect src,
                        std::uint8_t* destination,int dstWidth,int dstHeight,int dstPitch,
                        IndexedRect dst,int key=-1) {
    return blitIndexed(source,width,height,pitch,src,destination,dstWidth,dstHeight,dstPitch,dst,key,{});
}

// Each inner array holds a complete row (a column for columnMajor). Sample
// through the owning subarray so traversal never relies on their byte layout.
template<std::size_t Inner,std::size_t Outer>
bool blitIndexed(const std::array<std::array<std::uint8_t,Inner>,Outer>& source,IndexedRect src,
                 std::uint8_t* destination,int dstWidth,int dstHeight,int dstPitch,
                 IndexedRect dst,int key=-1,IndexedTransform transform={}) {
    static_assert(Inner<=INT_MAX && Outer<=INT_MAX);
    const int width=transform.columnMajor?int(Outer):int(Inner);
    const int height=transform.columnMajor?int(Inner):int(Outer);
    return detail::copyIndexed(source.data(),width,height,int(Inner),src,destination,dstWidth,dstHeight,
                               dstPitch,dst,key,transform);
}

// Clipped solid or alternating fill, phase anchored to the original rectangle.
// Output is borrowed, dimensions and pitch are in pixels.
template<class Pixel>
bool fillRect(Pixel* output,int width,int height,int pitch,IndexedRect area,
              Pixel color,bool alternate=false) {
    if (!output || width<0 || height<0 || pitch<width || area.width<0 || area.height<0) return false;
    const auto [left, top, columns, rows] = intersectIndexed(area, {0, 0, width, height});
    for (int y = top; y < top + rows; ++y) {
        std::int64_t x = left;
        if (alternate) x+=(x-area.x+std::int64_t(y)-area.y)&1;
        const auto row = std::int64_t(y) * pitch;
        for (; x < left + columns; x += alternate ? 2 : 1) output[row + x] = color;
    }
    return true;
}
inline bool fillIndexed(std::uint8_t* output,int width,int height,int pitch,IndexedRect area,
                        std::uint8_t color,bool alternate=false) {
    return fillRect(output,width,height,pitch,area,color,alternate);
}

// Generate an image in a specified visitation order, preserving the
// sequence of values from a stateful source. Destination rows are pitched
// in bytes. Padding is untouched. Invalid buffers consume no samples.
// The generator receives (column,row) synchronously and returns an index.
enum class PixelOrder { rows, columns };
template<class Generate>
bool generateIndexed(std::uint8_t* output,int width,int height,int pitch,
                     PixelOrder order,Generate generate) {
    if (!output || width<0 || height<0 || pitch<width ||
        (pitch && std::size_t(height)>SIZE_MAX/pitch)) return false;
    const auto put=[&](int x,int y) { output[std::size_t(y)*pitch+x]=std::uint8_t(generate(x,y)); };
    if (order==PixelOrder::columns) {
        for (int x=0;x<width;++x) for (int y=0;y<height;++y) put(x,y);
    } else {
        for (int y=0;y<height;++y) for (int x=0;x<width;++x) put(x,y);
    }
    return true;
}

// In-place recoloring inside a clipped rectangle. The 256-byte mapping is
// borrowed, immutable and disjoint from the destination. Pitch is in bytes.
inline bool mapIndexed(std::uint8_t* output,int width,int height,int pitch,IndexedRect area,
                       const std::uint8_t* mapping) {
    if (!mapping || !output || width<0 || height<0 || pitch<width ||
        area.width<0 || area.height<0) return false;
    const auto [left, top, columns, rows] = intersectIndexed(area, {0, 0, width, height});
    for (int y = top; y < top + rows; ++y) {
        auto* row=output+std::size_t(y)*pitch;
        for (int x = left; x < left + columns; ++x) row[x] = mapping[row[x]];
    }
    return true;
}

// Borrowed indexed source and disjoint packed RGBA destination. Pitches are in
// elements. Keyed samples preserve destination; all others copy palette alpha.
inline bool composeIndexed(const IndexedMaterial& material,int pitch,IndexedRect src,
                           std::uint32_t* destination,int width,int height,int dstPitch,IndexedRect dst,
                           IndexedSampling sampling,bool flipX,bool flipY,float columnScale,bool columnMajor) {
    if(!material.palette) return false;
    // Invert the Ratio sampler once per source column for magnified, keyed
    // sheets. The first destination texel sampling i is ceil(i * dst / src).
    // Only the vertical bounds may be clipped in this path.
    if (sampling == IndexedSampling::Ratio && !flipX && !flipY && !columnMajor &&
        columnScale == 0 && !material.translation && material.indices && destination &&
        src.x == 0 && src.y == 0 && src.width == material.width && src.height == material.height &&
        src.width > 0 && src.width <= 128 && src.height > 0 && pitch >= src.width &&
        dst.width >= 2 * src.width && dst.height >= src.height && dst.x >= 0 &&
        width >= dst.width && dst.x <= width - dst.width && height >= 0 && dstPitch >= width) {
        std::array<int, 129> edge;
        for (int i = 0; i <= src.width; ++i)
            edge[i] = int((std::int64_t(i) * dst.width + src.width - 1) / src.width);
        const int bottom = int(std::min<std::int64_t>(height, std::int64_t(dst.y) + dst.height));
        for (int y = std::max(0, dst.y); y < bottom; ++y) {
            const auto row = (std::int64_t(y) - dst.y) * src.height / dst.height;
            const auto* in = material.indices + row * pitch;
            auto* out = destination + std::size_t(y) * dstPitch + dst.x;
            for (int i = 0; i < src.width; ++i)
                if (in[i] != material.key)
                    std::fill(out + edge[i], out + edge[i + 1], material.palette[in[i]]);
        }
        return true;
    }
    return detail::visitIndexed(material.indices,material.width,material.height,pitch,src,
        destination,width,height,dstPitch,dst,sampling,{flipX,flipY,nullptr,columnScale,columnMajor},
        [&](std::uint32_t& out,std::uint8_t index) {
            const auto mapped=material.translation?material.translation[index]:index;
            if((material.keyAfterTranslation?mapped:index)!=material.key) out=material.palette[mapped];
        });
}
inline bool composeIndexed(const IndexedMaterial& material,int pitch,IndexedRect src,
                           std::uint32_t* destination,int width,int height,int dstPitch,IndexedRect dst,
                           IndexedSampling sampling,bool flipX,bool flipY,float columnScale) {
    return composeIndexed(material,pitch,src,destination,width,height,dstPitch,dst,sampling,
                          flipX,flipY,columnScale,false);
}
inline bool composeIndexed(const IndexedMaterial& material,int pitch,IndexedRect src,
                           std::uint32_t* destination,int width,int height,int dstPitch,IndexedRect dst,
                           IndexedSampling sampling=IndexedSampling::Ratio,bool flipX=false,bool flipY=false) {
    return composeIndexed(material,pitch,src,destination,width,height,dstPitch,dst,sampling,flipX,flipY,0);
}

}
