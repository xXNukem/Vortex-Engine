#pragma once

#include "vortex/core/graphics/indexed_blit.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace vortex {
struct IndexedPatch {
    std::size_t source, destination;
    IndexedRect from, to;
};

// Ordered edits over immutable sparse slots. Each tile owns a contiguous
// byte array named indices. Host edits have value equality. translate returns
// a pair of windows in storage coordinates. All sources read the base, even
// for self-copies. A new base requires clear(). Serialize updates with reads.
// publish(candidate, singleChangedSlot) borrows its arguments through return.
// An absent slot requests full replacement. Throw to reject and retry.
// See vortex_indexed_patches.
template<class Tile, class Edit>
class IndexedPatches {
public:
    using Slots = std::vector<std::optional<Tile>>;

    // The container reference is stable. Its contents can change on update.
    const Slots& edited() const { return slots_; }

    void clear() {
        slots_.clear();
        edits_.clear();
    }

    // True selects edited(), false selects the base. Identical mappings
    // require no allocation or publication.
    template<class Translate, class Publish>
    bool update(const Slots& base, int width, int height, const std::vector<Edit>& edits,
                Translate translate, Publish publish) {
        if (edits_ == edits) return !edits.empty();
        const auto& prior = edits_.empty() ? base : slots_;
        if (prior.size() != base.size() || width <= 0 || height <= 0)
            throw std::invalid_argument("Invalid base texture catalog");
        const auto size = std::uint64_t(width) * height;
        auto mapping = edits;
        Slots candidate;
        if (!edits.empty()) candidate = base;
        for (const auto& edit : edits) {
            const IndexedPatch p = translate(edit);
            const auto& src = base.at(p.source);
            auto& dst = candidate.at(p.destination);
            if (!src || !dst || src->indices.size() != size || dst->indices.size() != size ||
                !blitIndexed(src->indices.data(), width, height, width, p.from,
                             dst->indices.data(), width, height, width, p.to))
                throw std::invalid_argument("Invalid indexed patch");
        }
        const auto& next = edits.empty() ? base : candidate;
        std::optional<std::size_t> changed;
        bool multiple = false;
        for (std::size_t i = 0; i < next.size(); ++i) {
            if (!next[i] || next[i]->indices == prior[i].value().indices) continue;
            if (changed) {
                multiple = true;
                changed.reset();
                break;
            }
            changed = i;
        }
        if (multiple || changed) publish(next, changed);
        slots_.swap(candidate);
        edits_.swap(mapping);
        return !edits_.empty();
    }

private:
    Slots slots_;
    std::vector<Edit> edits_;
};
} // namespace vortex
