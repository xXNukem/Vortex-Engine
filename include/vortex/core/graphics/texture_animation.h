#pragma once

#include "vortex/core/frame_sequence.h"
#include "vortex/core/graphics/texture_bank.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace vortex {
// A complete source image copied to (x,y) in destination texels. Slots
// are zero-based. Later placements overwrite previous ones in array order.
struct TexturePlacement {
    std::size_t material,image;
    int x,y;
};

// Resolve and validate an entire frame before changing pixels or revisions.
template<std::size_t N>
bool composeTextures(TextureBank& destination,const TextureBank& images,
                     const std::array<TexturePlacement,N>& placements) {
    std::array<TexturePatch,N> patches;
    for (std::size_t i=0;i<N;++i) {
        const auto& p=placements[i];
        if (p.image>=images.textures.size()) return false;
        patches[i]={p.material,&images.textures[p.image],p.x,p.y};
    }
    return destination.applyPatches(patches.data(),patches.size());
}

// One looping material animation. Each frame specifies absolute placements,
// so delayed updates can jump directly to the final ordinal. The initial
// sample, a changed frame or a new revision of either bank recomposes the
// destinations. update(0,...) publishes without advancing. Source and target
// must be distinct and immutable outside edits made via TextureBank. Borrow
// inputs only during the call, with exclusive access to destination. A rejected
// frame leaves time and banks unchanged. See scene_resources.cpp and scene_residency.cpp.
class TextureAnimation {
public:
    TextureAnimation(unsigned frames,double periodSeconds,double tolerance=0)
        : clock_(frames,periodSeconds,tolerance) {}
    bool advance(double seconds) { return clock_.advance(seconds); }
    unsigned frame() const { return clock_.frame(); }
    // Call after editing the placement rules at the current ordinal.
    void invalidate() { current_=false; }
    template<class Select>
    bool update(double seconds,TextureBank& destination,const TextureBank& images,Select select) {
        auto next=clock_;
        next.advance(seconds);
        const auto ordinal=next.frame();
        if (!current_ || ordinal!=published_ || generation_!=destination.generation.value() ||
            revision_!=destination.revision || source_!=images.generation.value() || input_!=images.revision) {
            if (!composeTextures(destination,images,select(ordinal))) return false;
            published_=ordinal;
            generation_=destination.generation.value();
            revision_=destination.revision;
            source_=images.generation.value();
            input_=images.revision;
            current_=true;
        }
        clock_=next;
        return true;
    }
private:
    LoopClock clock_;
    bool current_{};
    unsigned published_{};
    std::uint64_t generation_{},revision_{},source_{},input_{};
};
}
