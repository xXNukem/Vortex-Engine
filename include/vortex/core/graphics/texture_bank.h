#pragma once
#include "vortex/core/graphics/texture.h"
#include <atomic>
#include <cstring>

namespace vortex {
struct TexturePatch {
    std::size_t destination;
    const Texture* source;
    int x,y;
};
// Copying or assigning a catalog starts a new lifetime, even at a reused
// address. Individual pixel edits preserve the catalog's generation.
class CatalogGeneration {
public:
    CatalogGeneration() = default;
    CatalogGeneration(const CatalogGeneration&) : CatalogGeneration() {}
    CatalogGeneration& operator=(const CatalogGeneration&) {
        value_=++sequence_;
        return *this;
    }
    std::uint64_t value() const { return value_; }
private:
    inline static std::atomic<std::uint64_t> sequence_{};
    std::uint64_t value_=++sequence_;
};

struct TextureRevision {
    std::uint64_t catalog;
    std::size_t slot;
    std::uint64_t content;
    bool operator==(const TextureRevision& other) const {
        return catalog==other.catalog && slot==other.slot && content==other.content;
    }
};

// Immutable between edits. Texture dimensions and membership stay fixed during
// patching. A new catalog is required after replacing the bank or its layout.
struct TextureBank {
    std::vector<Texture> textures;
    std::uint64_t revision{};
    std::vector<std::uint64_t> textureRevisions;
    std::uint64_t textureRevision(std::size_t i) const {
        return i<textureRevisions.size() ? textureRevisions[i] : 0;
    }
    CatalogGeneration generation;
    TextureRevision stamp(std::size_t slot) const {
        return {generation.value(),slot,textureRevision(slot)};
    }
    // Validate the entire batch before writing. Patches are applied in order
    // and may target the same region. Source textures belong to a separate bank.
    bool applyPatches(const TexturePatch* patches,std::size_t count) {
        if (!patches && count) return false;
        for (std::size_t i=0;i<count;++i) {
            const auto& p=patches[i];
            if (p.destination>=textures.size() || !p.source || !validTexture(*p.source)) return false;
            const auto& dst=textures[p.destination];
            if (!validTexture(dst) || p.x<0 || p.y<0 || p.x>dst.width-p.source->width ||
                p.y>dst.height-p.source->height) return false;
            for (const auto& t:textures) if (&t==p.source) return false;
        }
        textureRevisions.resize(textures.size());
        std::uint64_t change=0;
        for (std::size_t i=0;i<count;++i) {
            const auto& p=patches[i];
            auto& dst=textures[p.destination];
            for (int y=0;y<p.source->height;++y) {
                auto* out=dst.pixels.data()+std::size_t(y+p.y)*dst.width+p.x;
                const auto* in=p.source->pixels.data()+std::size_t(y)*p.source->width;
                const auto bytes=std::size_t(p.source->width)*sizeof(Rgb);
                if (std::memcmp(in,out,bytes)==0) continue;
                if (!change) change=++sequence;
                std::memcpy(out,in,bytes);
                textureRevisions[p.destination]=change;
            }
        }
        if (change) revision=change;
        return true;
    }
private:
    inline static std::atomic<std::uint64_t> sequence{};
};
}
