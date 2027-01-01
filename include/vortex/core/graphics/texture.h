#pragma once

#include "vortex/core/graphics/color.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace vortex {
struct Texture {
    int width = 0, height = 0;
    std::vector<Rgb> pixels; // Row-major RGB.
};

// Append a row-major texture as opaque 0xRRGGBBAA columns for vertical
// spans. Returns its base in pixels. The caller exclusively owns the atlas
// and may append empty placeholders. Invalid shapes or 32-bit address
// overflow throw before modification. See tests/vortex/stepped_column.cpp.
inline std::uint32_t appendTextureColumns(std::vector<std::uint32_t>& atlas, const Texture& texture) {
    const auto count = texture.pixels.size();
    if (texture.width < 0 || texture.height < 0 || std::uint64_t(texture.width) * texture.height != count)
        throw std::invalid_argument("Invalid texture dimensions");
    if (count > UINT32_MAX || atlas.size() > UINT32_MAX - count)
        throw std::length_error("Column atlas exceeds span offsets");
    const auto base = std::uint32_t(atlas.size());
    if (!count) return base;
    atlas.resize(base + count);
    auto* out = atlas.data() + base;
    for (int x = 0; x < texture.width; ++x)
        for (int y = 0; y < texture.height; ++y) {
            const auto c = texture.pixels[std::size_t(y) * texture.width + x];
            *out++ = packOpaqueRgb(c.r, c.g, c.b);
        }
    return base;
}

// Dimensions and strides describe a borrowed index plane; the host validates
// its storage. Each output pixel uses floor(x*sourceWidth/destWidth) and
// floor(y*sourceHeight/destHeight), independently of the RGB palette.
inline Texture expandIndexedTexture(const std::uint8_t* source,int sourceWidth,int sourceHeight,
    std::size_t xStride,std::size_t yStride,int width,int height,const std::array<Rgb,256>& palette,
    std::vector<std::uint8_t>* destinationIndices=nullptr) {
    if (!source || width<=0 || height<=0 || sourceWidth<=0 || sourceHeight<=0 ||
        std::uint64_t(width)*height>SIZE_MAX)
        throw std::invalid_argument("Invalid indexed texture dimensions");
    Texture texture{width,height,{}};
    texture.pixels.resize(std::size_t(width)*height);
    if (destinationIndices) destinationIndices->resize(texture.pixels.size());
    for (int y=0;y<height;++y) {
        const auto* row=source+(std::uint64_t(y)*sourceHeight/height)*yStride;
        for (int x=0;x<width;++x) {
            const auto index=row[(std::uint64_t(x)*sourceWidth/width)*xStride];
            const auto offset=std::size_t(y)*width+x;
            texture.pixels[offset]=palette[index];
            if (destinationIndices) (*destinationIndices)[offset]=index;
        }
    }
    return texture;
}

// A borrowed byte plane with checked addressing. Strides are in bytes,
// measured from the first source texel. Zero yStride means width. Row-major,
// column-major and interleaved records can share the same expansion path.
// Keep indices immutable through expand(). See tests/vortex/scene_resources.cpp.
struct IndexedTextureSource {
    const std::uint8_t* indices;
    std::size_t count;
    int width,height;
    std::size_t xStride=1,yStride{};

    std::size_t rowStride() const { return yStride ? yStride : std::size_t(width); }
    bool valid() const {
        if (!indices || !count || width<=0 || height<=0 || !xStride) return false;
        const auto x=std::size_t(width-1),y=std::size_t(height-1);
        if (x && xStride>(count-1)/x) return false;
        return !y || rowStride()<=(count-1-x*xStride)/y;
    }

    // Zero output dimensions retain the corresponding source dimension.
    // Optional mask receives the selected indices, without applying a key.
    // Its storage must not overlap the source.
    Texture expand(const std::array<Rgb,256>& palette,int outputWidth=0,int outputHeight=0,
                   std::vector<std::uint8_t>* mask=nullptr) const {
        if (!valid()) throw std::invalid_argument("Invalid indexed texture storage");
        return expandIndexedTexture(indices,width,height,xStride,rowStride(),
            outputWidth ? outputWidth : width,outputHeight ? outputHeight : height,palette,mask);
    }
};

// Preserve inlining at per-column material selection and row sampling.
inline bool validTexture(const Texture& texture)
{
    return texture.width > 0 && texture.height > 0 &&
           texture.pixels.size() == std::uint64_t(texture.width) * texture.height;
}

// Mean byte channels of a nonempty half-open texel rectangle. No retained
// storage. An invalid image or rectangle returns black. See ray_lighting.cpp.
inline std::array<double,3> meanRgb(const Texture& texture, int x, int y, int width, int height) {
    if (!validTexture(texture) || x < 0 || y < 0 || width <= 0 || height <= 0 ||
        width > texture.width - x || height > texture.height - y) return {};
    std::array<double,3> sum{};
    for (int row = y; row < y + height; ++row) {
        const auto* start = texture.pixels.data() + std::size_t(row) * texture.width + x;
        for (int col = 0; col < width; ++col) {
            sum[0] += start[col].r;
            sum[1] += start[col].g;
            sum[2] += start[col].b;
        }
    }
    for (auto& channel : sum) channel /= double(width) * height;
    return sum;
}
namespace detail {
inline bool textureRegionFits(const Texture& target, int x, int y, const Texture& source) {
    return validTexture(target) && validTexture(source) && x >= 0 && y >= 0 &&
           x <= target.width - source.width && y <= target.height - source.height;
}
}

// Copy a row-major RGB image into a destination at (x,y). Reject invalid
// textures and out-of-bounds rectangles before writing. Caller owns both
// images and must have exclusive access to the destination during the copy.
inline bool copyTextureRegion(Texture& target, int x, int y, const Texture& source)
{
    if (!detail::textureRegionFits(target, x, y, source)) return false;
    if (&source == &target) return true;
    for (int row = 0; row < source.height; ++row)
        std::copy_n(source.pixels.data() + std::size_t(row) * source.width, source.width,
                    target.pixels.data() + std::size_t(y + row) * target.width + x);
    return true;
}
} // namespace vortex

namespace vortex {
// Convert tightly packed straight-alpha RGBA8 to RGB + binary visibility.
// Threshold and treatment of RGB below fully transparent texels are policy.
struct MaskInfo {bool holes=false,fractional=false,empty=true;};
inline MaskInfo splitMask(Texture& out,std::vector<std::uint8_t>& indices,
                          const std::vector<std::uint8_t>& bytes,int width,int height,
                          std::uint8_t threshold,bool black) {
    if (width<1 || height<1 || std::uint64_t(width)*height*4!=bytes.size())
        throw std::invalid_argument("Invalid RGBA dimensions");
    out.width=width;
    out.height=height;
    out.pixels.resize(bytes.size()/4);
    indices.resize(bytes.size()/4);
    MaskInfo info;
    for (std::size_t i=0;i<indices.size();++i) {
        const auto* p=bytes.data()+4*i;
        const auto alpha=p[3];
        indices[i]=alpha>=threshold;
        info.holes|=!indices[i];
        info.empty&=!indices[i];
        info.fractional|=alpha!=0 && alpha!=255;
        out.pixels[i]=black && !alpha?Rgb{}:Rgb{p[0],p[1],p[2]};
    }
    return info;
}
// Write one tightly packed RGBA8 row. The caller supplies width valid
// pixels and room for 4*width bytes, plus a binary mask of the same width.
inline void composeMask(std::uint8_t* row,const Rgb* pixels,const std::uint8_t* mask,int width) {
    for (int x=0;x<width;++x) {
        *row++=pixels[x].r;
        *row++=pixels[x].g;
        *row++=pixels[x].b;
        *row++=mask[x]?255:0;
    }
}
}
