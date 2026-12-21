#pragma once

#include "vortex/core/graphics/texture.h"

#include "vortex/render/first_person/sprites/tabulated_sprite.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <stdexcept>
#include <vector>

namespace vortex::sprites {
struct Image {
    Texture texture;
    int anchorX = 0, anchorY = 0;
    std::vector<std::uint8_t> indices; // Index 0 alone is transparent, regardless of RGB.
    // Optional stable opacity plane for animated materials. Same extent as
    // indices. Empty uses the displayed silhouette. Edit via Bank::editImage.
    std::vector<std::uint8_t> shadowMask{};
};

inline bool validMaskedImage(const Image& image) {
    return validTexture(image.texture) && image.indices.size() == image.texture.pixels.size();
}

namespace projection_detail {
// An anchor may lie outside its image. Widen before reflecting either axis.
inline double displayedAnchor(int extent, int anchor, bool flipped) {
    return flipped ? double(extent) - anchor : anchor;
}
}

// Borrow a complete index plane. Anchor coordinates refer to the
// final image. Zero output dimensions select the corresponding source size.
struct IndexedImageSource {
    IndexedTextureSource pixels;
    int anchorX{},anchorY{},outputWidth{},outputHeight{};
};

// Copies and replacements receive distinct residency tokens. Call version.invalidate()
// after changing raw storage or layout outside the editing API. Serialize with render.
// See scene_resources.cpp, opening_system.cpp and scene_residency.cpp.
struct BankVersion {
    BankVersion() = default;
    BankVersion(const BankVersion&) : BankVersion() {}
    BankVersion& operator=(const BankVersion&) { invalidate(); return *this; }
    void invalidate() {
        all_=value=++sequence;
        edits_.clear();
    }
    std::uint64_t value = ++sequence;
    const std::uint64_t identity = value;
private:
    friend struct Bank;
    void edit(std::size_t index) {
        if (index>=edits_.size()) edits_.resize(index+1,all_);
        edits_[index]=value=++sequence;
    }
    std::uint64_t all_=value;
    std::vector<std::uint64_t> edits_;
    inline static std::atomic<std::uint64_t> sequence{0};
};

struct Bank {
    std::vector<Image> images;
    BankVersion version{};
    // Acquire exclusive write access before editing. A caller never needs to
    // remember a separate invalidation, even if its edit throws.
    Image& editImage(std::size_t index) {
        auto& image = images.at(index);
        version.edit(index);
        return image;
    }
    // Changes only for this slot, a catalog replacement or a global
    // invalidation. The same monotonic sequence backs version.value.
    std::uint64_t imageRevision(std::size_t index) const {
        if (index>=images.size()) throw std::out_of_range("Sprite image slot");
        return index<version.edits_.size() ? version.edits_[index] : version.all_;
    }

    // Decode records in order, copying each borrowed plane before the next
    // callback. With a palette, prepare RGB and the zero-key mask at the same
    // nearest-neighbour coordinates. Without one, accept native row-major
    // indexed data only. Return the first slot and publish one revision for
    // a nonempty batch. Invalid input throws before modifying the bank.
    // Do not edit the bank from decode(record,ordinal) or during a draw.
    template<class Records,class Decode>
    std::size_t appendIndexed(const Records& records,Decode decode,
                              const std::array<Rgb,256>* palette=nullptr) {
        std::vector<Image> pending;
        pending.reserve(std::size(records));
        for (const auto& record:records) {
            const IndexedImageSource src=decode(record,pending.size());
            const auto& pixels=src.pixels;
            auto& image=pending.emplace_back();
            image.anchorX=src.anchorX;
            image.anchorY=src.anchorY;
            if (palette)
                image.texture=pixels.expand(*palette,src.outputWidth,src.outputHeight,&image.indices);
            else {
                if (!pixels.valid() || pixels.xStride!=1 || pixels.rowStride()!=std::size_t(pixels.width) ||
                    (src.outputWidth && src.outputWidth!=pixels.width) ||
                    (src.outputHeight && src.outputHeight!=pixels.height))
                    throw std::invalid_argument("Invalid native indexed sprite source");
                image.texture.width=pixels.width;
                image.texture.height=pixels.height;
                image.indices.assign(pixels.indices,pixels.indices+std::size_t(pixels.width)*pixels.height);
            }
        }
        const auto first=images.size();
        if (!pending.empty()) {
            images.insert(images.end(),std::make_move_iterator(pending.begin()),std::make_move_iterator(pending.end()));
            version.invalidate();
        }
        return first;
    }
};

struct Instance {
    double x, y, z, height;
    std::size_t image;
    bool flipX = false, flipY = false;
    bool wallImpact = false; // Surface effect; ordinary sprites retain normal depth testing.
    // Surface overlay for the NoNaN path with a wall-only column depth limit.
    bool overlaySpriteAtEqualDepth = false;
    // Optional on-screen size cap in logical pixels at Projection::referenceHeight.
    // Zero retains the native size for all existing game sprites.
    std::uint8_t maxProjectedPixels = 0;
    // Positive world width for independent axes. Zero preserves the image
    // aspect ratio. The optional projected size cap scales both axes together.
    // Negative or non-finite values reject projection. See sprite_sampling.cpp.
    double width = 0;
    // Optional explicit sampling, retaining world depth and lighting.
    SpriteGrid grid{};
    bool selfLit = false; // Ignore ray lighting for this instance.
    std::uint8_t emissionPeak{}; // Nonzero preserves texels reaching this peak channel.
    double shadowYaw{}; // Radians in world space, independent of billboard rotation.
};

}

namespace vortex::sprites {
// Straight RGBA8 to RGB plus binary index plane. Input is borrowed.
// The threshold is inclusive. Dimensions in pixels, tightly packed rows.
inline Image fromRgba(const std::vector<std::uint8_t>& bytes,int width,int height,std::uint8_t threshold=128) {
    Image image;
    splitMask(image.texture,image.indices,bytes,width,height,threshold,false);
    return image;
}
}
