#pragma once

#include "vortex/core/math/heading.h"
#include "vortex/render/first_person/sprites/indexed_billboards.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <vector>

namespace vortex::sprites {

// Ordered frames grouped by facing direction. A missing facing selects a
// single image per phase. Nonzero offsetPeriod wraps the directional offset
// before adding base. All angles use integer heading units or sector indices
// as in headingSector. No borrowed data. See tests/vortex/actor_system.cpp.
struct DirectionalView {
    std::int64_t heading;
    unsigned turnUnits,directions,offsetPeriod{};
    std::size_t image(std::size_t base,unsigned phase,std::optional<unsigned> facing={}) const {
        std::uint64_t offset=phase;
        if (facing) {
            offset=offset*directions+headingSector(heading,turnUnits,directions,*facing);
            if (offsetPeriod) offset%=offsetPeriod;
        }
        if (offset>std::numeric_limits<std::size_t>::max()-base)
            throw std::overflow_error("Actor image overflow");
        return base+std::size_t(offset);
    }
};

struct IndexedActorPose {
    std::int32_t x,y; // 16.16 world coordinates.
    std::size_t base;
    unsigned phase;
    std::optional<unsigned> facing{};
};

// Replace placements from one immutable pose per input index, in tie order.
// Image existence is checked by prepareIndexedBillboards on visibility. On
// failure discard the partial output. Never advance simulation during draw.
template<class Read>
void prepareIndexedActors(std::size_t count,DirectionalView view,Read read,
                          std::vector<IndexedPlacement>& output) {
    output.clear();
    output.reserve(count);
    for (std::size_t i=0;i<count;++i) {
        const auto pose=read(i);
        output.push_back({pose.x,pose.y,view.image(pose.base,pose.phase,pose.facing)});
    }
}

// Append actors in source order. read(index) returns optional<Instance> in
// world units, empty for an absent actor. If supplied, referenceImage gives
// the image whose pixel height corresponds to each instance's nominal height.
// Optional records receives the source index per appended instance. Serialize
// access, borrow the bank and poses through return. Invalid images/indices
// throw. The existing output prefix is preserved on failure.
template<class Read,class Index=std::size_t>
void appendActorSprites(const Bank& bank,std::size_t count,Read read,std::vector<Instance>& output,
                        std::optional<std::size_t> referenceImage={},std::vector<Index>* records=nullptr) {
    static_assert(std::is_unsigned_v<Index>);
    const auto first=output.size(),recordFirst=records ? records->size() : 0;
    try {
        for (std::size_t i=0;i<count;++i) {
            auto actor=read(i);
            if (!actor) continue;
            const auto& image=bank.images.at(actor->image);
            if (referenceImage) {
                const auto height=bank.images.at(*referenceImage).texture.height;
                if (height<=0 || image.texture.height<=0) throw std::invalid_argument("Invalid actor height");
                actor->height=actor->height*image.texture.height/height;
            }
            if (records) {
                if (i>std::numeric_limits<Index>::max()) throw std::overflow_error("Actor record overflow");
                records->push_back(Index(i));
            }
            output.push_back(*actor);
        }
    } catch (...) {
        output.resize(first);
        if (records) records->resize(recordFirst);
        throw;
    }
}
}
