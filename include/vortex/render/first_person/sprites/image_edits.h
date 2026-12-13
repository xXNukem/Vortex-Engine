#pragma once
#include "vortex/core/graphics/frame_operations.h"
#include "vortex/render/first_person/sprites/sprite_types.h"
#include <cstring>

namespace vortex::sprites {
inline bool validMaskedImage(const Image& image) {
    return validTexture(image.texture) && image.indices.size()==image.texture.pixels.size();
}

// Copy the complete source image, including transparent texels. Coordinates
// are in the destination image. Invalid input leaves the bank untouched.
inline bool copyImageRegion(Bank& bank,std::size_t destination,std::size_t source,int x,int y) {
    if (source>=bank.images.size() || destination>=bank.images.size()) return false;
    const auto& src=bank.images[source];
    auto& dst=bank.images[destination];
    if (!validMaskedImage(src) || !validMaskedImage(dst) || x<0 || y<0 ||
        x>dst.texture.width-src.texture.width || y>dst.texture.height-src.texture.height) return false;
    if (source==destination) return true;
    const auto width=std::size_t(src.texture.width);
    bool changed=false;
    for (int row=0;row<src.texture.height;++row) {
        const auto from=std::size_t(row)*width, to=std::size_t(y+row)*dst.texture.width+x;
        const auto* indices=src.indices.data()+from;
        const auto* colors=src.texture.pixels.data()+from;
        if (std::equal(indices,indices+width,dst.indices.data()+to) &&
            std::memcmp(colors,dst.texture.pixels.data()+to,width*sizeof(Rgb))==0) continue;
        if (!changed) bank.editImage(destination);
        std::copy_n(indices,width,dst.indices.data()+to);
        std::copy_n(colors,width,dst.texture.pixels.data()+to);
        changed=true;
    }
    return true;
}

// Cycle the first texel to the end of one vertical run in both storage planes.
inline bool rotateImageColumn(Bank& bank,std::size_t index,int x,int y,int length) {
    if (index>=bank.images.size()) return false;
    auto& image=bank.images[index];
    if (!validMaskedImage(image) || x<0 || x>=image.texture.width || y<0 ||
        length<0 || length>image.texture.height || y>image.texture.height-length) return false;
    if (length<2) return true;
    const auto first=std::size_t(y)*image.texture.width+x;
    bank.editImage(index);
    rotateTexelLine(length,image.texture.width,image.indices.data()+first,image.texture.pixels.data()+first);
    return true;
}

struct ColumnRun { int x,y,length; };
// Rotate the selected phase of staggered material columns. Phase zero starts
// at the first column. Decode maps a logical column to a native pixel run.
// Invalid runs terminate the batch after any preceding edits.
template<class Decode>
bool rotateImageColumns(Bank& bank,std::size_t image,unsigned count,unsigned phase,unsigned period,Decode decode) {
    if (!period || phase>=period) return false;
    for (std::uint64_t i=phase;i<count;i+=period) {
        const auto run=decode(unsigned(i));
        if (!rotateImageColumn(bank,image,run.x,run.y,run.length)) return false;
    }
    return true;
}
}
