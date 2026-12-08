#pragma once

#include "vortex/core/graphics/texture.h"

#include <cstddef>
#include <atomic>

namespace vortex::sprites {
struct Image {
    Texture texture;
    int anchorX = 0, anchorY = 0;
    std::vector<std::uint8_t> indices; // Index 0 alone is transparent, regardless of RGB.
};

// Copies and replacements receive distinct residency tokens. Call version.invalidate()
// after modifying an already resident image in place; serialize with render.
struct BankVersion {
    BankVersion() = default;
    BankVersion(const BankVersion&) : BankVersion() {}
    BankVersion& operator=(const BankVersion&) { invalidate(); return *this; }
    void invalidate() { value = ++sequence; }
    std::uint64_t value = ++sequence;
    const std::uint64_t identity = value;
private:
    inline static std::atomic<std::uint64_t> sequence{0};
};

struct Bank {
    std::vector<Image> images;
    BankVersion version{};
    // Acquire exclusive write access before editing. A caller never needs to
    // remember a separate invalidation, even if its edit throws.
    Image& editImage(std::size_t index) {
        auto& image = images.at(index);
        version.invalidate();
        return image;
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
};

}
