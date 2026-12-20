#pragma once
#include "vortex/core/animation.h"
#include "vortex/render/first_person/perspective.h"
#include <map>
#include <memory>

namespace vortex::perspective {
// Immutable resident tile lookup. Slots correspond to clip frame positions,
// so an image may occur more than once without duplicating atlas storage.
struct Track {
    std::shared_ptr<const animation::Clip> clip;
    std::vector<Tile> tiles;
    double phase{};
    bool cutout{};
    std::uint64_t light{};
    // Optional transient alias for multiple views of a single control
    // (for example masked and opaque variants of the same sequence).
    animation::Id control{};
};
using Tracks=std::map<animation::Id,Track>;
struct FrameInput {
    animation::Id key{};
    animation::Id index{};
    const std::map<std::uint64_t,double>* cycles{};
    bool force{};
};
inline animation::Sample resolve(const animation::Clip& clip, double seconds, double offset,
                                 std::uint64_t light, animation::Id key, FrameInput input) {
    if (key && input.key==key && !input.force) return clip.select(input.index);
    if (light && input.cycles) {
        const auto it=input.cycles->find(light);
        if (it!=input.cycles->end()) {
            // A linked emitter replaces elapsed time with a normalized clock.
            // Retain the traversal, selected start and per-instance phase.
            const auto cycle=it->second;
            if (!std::isfinite(cycle)) throw std::invalid_argument("Invalid light phase");
            return clip.sample(0,offset+cycle);
        }
    }
    return clip.sample(seconds,offset,input.key==key && input.force);
}

// Compile bindings on topology changes only. bind copies lightweight tile
// descriptors and shares immutable clips. publish must finish before trace,
// lighting or rendering. Mutating a batch externally requires another bind.
class AnimationBatch {
    struct Group {
        animation::Id key{};
        Track track;
        std::vector<std::size_t> fixed, moving;
        animation::Id last=UINT32_MAX;
    };
    std::map<animation::Id,Group> groups_;
public:
    template<class FixedKey,class MovingKey>
    void bind(const Tracks& tracks,const Batch& fixed,const Batch& moving,FixedKey a,MovingKey b) {
        // Reuse group and index capacities during door motion.
        if (tracks.empty()) { groups_.clear(); return; }
        for (auto it=groups_.begin();it!=groups_.end();) {
            if (!tracks.count(it->first)) it=groups_.erase(it);
            else {
                it->second.fixed.clear();
                it->second.moving.clear();
                ++it;
            }
        }
        const auto add=[&](auto key,std::size_t i,bool actor) {
            const auto it=tracks.find(key);
            if (it==tracks.end()) return;
            auto& g=groups_[key];
            if (g.fixed.empty() && g.moving.empty()) {
                const auto& t=it->second;
                if (!t.clip || t.tiles.size()!=t.clip->frames().size() || !std::isfinite(t.phase))
                    throw std::invalid_argument("Invalid resident sequence");
                g.key=key;
                g.track=t;
                g.last=UINT32_MAX;
            }
            (actor?g.moving:g.fixed).push_back(i);
        };
        for (std::size_t i=0;i<fixed.size();++i) add(a(fixed[i]),i,false);
        for (std::size_t i=0;i<moving.size();++i) add(b(moving[i]),i,true);
    }
    // Returns whether potential shadow coverage changed. Color-only changes
    // have a separate descriptor revision and never change atlas identity.
    bool publish(Batch& fixed,Batch& moving,Catalog& catalog,double seconds,FrameInput input={}) {
        bool changed=false, mask=false;
        for (auto& pair:groups_) {
            auto& g=pair.second;
            if (g.fixed.empty() && g.moving.empty()) continue;
            const auto& t=g.track;
            const auto sample=resolve(*t.clip,seconds,t.phase,t.light,t.control?t.control:g.key,input);
            if (sample.frame==g.last) continue;
            const auto tile=t.tiles.at(sample.frame);
            g.last=sample.frame;
            const auto assign=[&](Quad& q) {
                auto& old=q.tile;
                if (old.start==tile.start && old.width==tile.width && old.height==tile.height) return;
                old=tile;
                changed=true;
                mask|=t.cutout;
            };
            for (auto i:g.fixed) assign(fixed.at(i));
            for (auto i:g.moving) assign(moving.at(i));
        }
        if (changed) ++catalog.selectionRevision;
        return mask;
    }
};
}
