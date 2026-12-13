#pragma once
#include "vortex/core/graphics/texture.h"
#include <atomic>
#include <cstring>
#include <map>
#include <optional>
#include <type_traits>
#include <utility>

namespace vortex {
// Synchronous reads. Publish only after all edits complete. Slot loading and
// replacement tests are in tests/vortex/scene_resources.cpp.
// Build an independent, sparse slot table. keyAt(slot,previous) returns
// an optional ordered resource key. A cached key must identify immutable
// content across both tables. Reuse the first populated previous slot and
// load each remaining key once in new slot order. An absent key or empty
// load result leaves a hole. Missing data can be retried on the next build.
// Borrow previous only through return. Exceptions leave it untouched.
template<class T,class KeyAt,class Load>
std::vector<std::optional<T>> prepareTextureSlots(std::size_t count,KeyAt keyAt,Load load,
                                                 const std::vector<std::optional<T>>* previous=nullptr) {
    using Key=typename std::decay_t<decltype(keyAt(std::size_t{},false))>::value_type;
    std::map<Key,const std::optional<T>*> cache;
    if (previous) for (std::size_t i=0;i<previous->size();++i) {
        const auto& slot=(*previous)[i];
        if (!slot) continue;
        if (const auto key=keyAt(i,true)) cache.try_emplace(*key,&slot);
    }
    std::vector<std::optional<T>> slots(count);
    for (std::size_t i=0;i<count;++i) {
        const auto key=keyAt(i,false);
        if (!key) continue;
        const auto entry=cache.try_emplace(*key,&slots[i]);
        if (entry.second) slots[i]=load(*key);
        else slots[i]=*entry.first->second;
    }
    return slots;
}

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
    // Decode the new catalog in slot order. Copy each borrowed source before
    // requesting the next. An absent source reserves a hole. Invalid storage
    // or a decoding error throws without replacing the live catalog. Success
    // publishes a new generation, invalidating all prior slot addresses.
    template<class Decode>
    void replaceIndexed(std::size_t count,const std::array<Rgb,256>& palette,Decode decode) {
        TextureBank next;
        next.textures.reserve(count);
        for (std::size_t i=0;i<count;++i) {
            const std::optional<IndexedTextureSource> src=decode(i);
            next.textures.push_back(src ? src->expand(palette) : Texture{});
        }
        *this=std::move(next);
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
