#pragma once

#include "vortex/core/graphics/color.h"

#include <algorithm>
#include <cstddef>
#include <vector>
#include <array>
#include <stdexcept>

namespace vortex {
struct Texture {
    int width = 0, height = 0;
    std::vector<Rgb> pixels; // Row-major RGB.
};

// Dimensions and strides describe a borrowed index plane; the host validates
// its storage. Each output pixel uses floor(x*sourceWidth/destWidth) and
// floor(y*sourceHeight/destHeight), independently of the RGB palette.
inline Texture expandIndexedTexture(const std::uint8_t* source,int sourceWidth,int sourceHeight,
    std::size_t xStride,std::size_t yStride,int width,int height,const std::array<Rgb,256>& palette,
    std::vector<std::uint8_t>* destinationIndices=nullptr) {
    if (!source || width<=0 || height<=0 || sourceWidth<=0 || sourceHeight<=0)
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

// Preserve inlining at per-column material selection and row sampling.
inline bool validTexture(const Texture& texture)
{
    return texture.width > 0 && texture.height > 0 &&
           texture.pixels.size() == std::size_t(texture.width) * texture.height;
}
// Copy a row-major RGB image into a destination at (x,y). Reject invalid
// textures and out-of-bounds rectangles before writing. Caller owns both
// images and must have exclusive access to the destination during the copy.
inline bool copyTextureRegion(Texture& target, int x, int y, const Texture& source)
{
    if (!validTexture(target) || !validTexture(source) || x < 0 || y < 0 ||
        x > target.width - source.width || y > target.height - source.height) return false;
    if (&source == &target) return true;
    for (int row = 0; row < source.height; ++row)
        std::copy_n(source.pixels.data() + std::size_t(row) * source.width, source.width,
                    target.pixels.data() + std::size_t(y + row) * target.width + x);
    return true;
}
} // namespace vortex
