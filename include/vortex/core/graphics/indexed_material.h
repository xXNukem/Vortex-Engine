#pragma once
#include <cstddef>
#include <cstdint>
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
    std::uint32_t rgba(std::uint8_t source) const {
        const auto mapped=translation?translation[source]:source;
        const auto color=palette[mapped];
        return (keyAfterTranslation?mapped:source)==key ? color & ~255u : color;
    }
    std::uint8_t repeatedIndex(int x,int y) const {
        const auto wrap=[](int v,int size) { const int r=v%size; return r<0?r+size:r; };
        return indices[std::size_t(wrap(y,height))*width+wrap(x,width)];
    }
    std::uint32_t repeated(int x,int y) const {
        return rgba(repeatedIndex(x,y));
    }
    // Write the complete material to a caller-owned atlas region (stride in pixels).
    void write(std::uint32_t* dst,std::size_t stride) const {
        for(int y=0;y<height;++y)
            for(int x=0;x<width;++x) dst[y*stride+x]=rgba(indices[std::size_t(y)*width+x]);
    }
};
}
