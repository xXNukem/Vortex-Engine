#pragma once
#include "vortex/core/graphics/frame_operations.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace vortex {
// Borrowed row-major image, 256 packed RGBA colors and optional 256-byte LUT.
// A negative key disables transparency. The caller keeps all tables immutable
// during sampling. Dimensions are positive and indices covers width*height.
struct IndexedMaterial {
    const std::uint8_t* indices;
    int width,height;
    const std::uint32_t* palette;
    const std::uint8_t* translation{};
    int key=-1;
    bool keyAfterTranslation=false;
    // Optional byte per texel, in the same order as indices. Nonzero
    // restores the authored source index in a lit indexed grid pass.
    const std::uint8_t* emission{};
    std::uint32_t rgba(std::uint8_t source) const {
        const auto mapped=translation?translation[source]:source;
        const auto color=palette[mapped];
        return (keyAfterTranslation?mapped:source)==key ? color & ~255u : color;
    }
    std::size_t repeatedOffset(int x, int y) const {
        const auto wrap=[](int v,int size) {
            if (unsigned(v)<unsigned(size)) return v;
            const int r=v%size;
            return r<0 ? r+size : r;
        };
        return std::size_t(wrap(y, height)) * width + wrap(x, width);
    }
    std::uint8_t repeatedIndex(int x, int y) const { return indices[repeatedOffset(x, y)]; }
    std::uint32_t repeated(int x,int y) const {
        return rgba(repeatedIndex(x,y));
    }
    // Write the complete material to a caller-owned atlas region (stride in pixels).
    void write(std::uint32_t* dst,std::size_t stride) const {
        for(int y=0;y<height;++y)
            for(int x=0;x<width;++x) dst[y*stride+x]=rgba(indices[std::size_t(y)*width+x]);
    }
    // Publish a scrolling page. The selected source row becomes the first
    // output row, wrapping once at height. Padded output is allowed. As with
    // write(), source, destination and tables must not overlap.
    void writeScrolled(std::uint32_t* dst,std::size_t stride,int firstRow) const {
        if (!dst || !indices || !palette || width<=0 || height<=0 || firstRow<0 ||
            firstRow>=height || stride<std::size_t(width) ||
            stride>std::numeric_limits<std::size_t>::max()/sizeof(*dst)/std::size_t(height))
            throw std::invalid_argument("Invalid scrolling indexed material");
        auto page=*this;
        page.indices+=std::size_t(firstRow)*width;
        page.height-=firstRow;
        page.write(dst,stride);
        if (firstRow) {
            dst+=std::size_t(page.height)*stride;
            page.indices=indices;
            page.height=firstRow;
            page.write(dst,stride);
        }
    }
    // Map the palette once, then render the indexed material with its usual
    // translation and source-key semantics. Transform returns a byte for each
    // (RGB channel, unmodified byte). Destination row stride is in pixels.
    template<class Transform>
    void writeChannels(std::uint32_t* dst,std::size_t stride,Transform transform,bool opaque=true) const {
        std::array<std::uint32_t,256> mapped;
        const auto tables=makeChannelTables(transform);
        applyChannelTables(palette,mapped.data(),mapped.size(),tables,opaque);
        auto material=*this;
        material.palette=mapped.data();
        material.write(dst,stride);
    }

};
}
