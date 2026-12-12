#pragma once
#include "vortex/core/geometry/sliding_opening.h"
#include "vortex/core/rational_time.h"
#include <optional>
#include <utility>
#include <vector>

// Synchronous operations. Supply exclusive access to mutable state during a call.
// Independent examples and edge cases: tests/vortex/simulation_mechanisms.cpp.
namespace vortex {
// One motion drives linked leaves, optionally including passive attachments
// shared by multiple groups. Ids are caller-defined indices in [0,leafCount).
struct OpeningLink { bool driven; std::optional<std::size_t> next; };
struct OpeningPose { unsigned travel; bool passable,closing; Point offset; };
struct OpeningGroup {
    SlidingOpening motion;
    std::vector<std::size_t> leaves;

    OpeningPose pose(Point fullOffset={}) const {
        return {motion.travel(),motion.open(),motion.closing(),motion.displacement(fullOffset)};
    }
    template<class Near> bool near(Near test) const {
        return std::any_of(leaves.begin(),leaves.end(),test);
    }
    void request(unsigned step) { request(step,[](auto){}); }

    template<class Publish>
    void request(unsigned step,Publish publish) {
        motion.aim(true);
        if (!motion.travel()) motion.advance(step);
        for (auto leaf:leaves) publish(leaf);
    }
    template<class Publish>
    void hold(unsigned step,Publish publish) {
        motion.aim(true);
        motion.advance(step);
        for (auto leaf:leaves) publish(leaf);
    }
};
class OpeningGroups {
public:
    explicit OpeningGroups(std::size_t leafCount=0) : bindings_(leafCount) {}
    template<class Decode>
    void addChain(std::size_t head,SlidingOpening motion,Decode decode) {
        OpeningGroup group{motion,{}};
        std::vector<bool> visited(bindings_.size());
        std::vector<std::size_t> driven;
        std::optional<std::size_t> previous;
        for (std::optional<std::size_t> current=head;current;) {
            const auto leaf=*current;
            if (leaf>=visited.size() || visited[leaf]) throw std::invalid_argument("Invalid opening chain");
            visited[leaf]=true;
            const OpeningLink link=decode(leaf,previous);
            if (link.driven) {
                if (bindings_[leaf]) throw std::invalid_argument("Duplicate opening binding");
                driven.push_back(leaf);
            }
            group.leaves.push_back(leaf);
            previous=current;
            current=link.next;
        }
        groups_.push_back(std::move(group));
        for (auto leaf:driven) bindings_[leaf]=groups_.size()-1;
    }
    // Find a driven leaf by native ID order. A query may read its cell or
    // other spatial binding without copying the game's coordinate table.
    template<class Match> std::optional<std::size_t> findLeaf(Match match) const {
        for (std::size_t i=0;i<bindings_.size();++i)
            if (bindings_[i] && match(i)) return i;
        return {};
    }
    bool allows(std::optional<std::size_t> leaf) const {
        return !leaf || at(*leaf).motion.open();
    }
    bool bound(std::size_t leaf) const { return leaf<bindings_.size() && bindings_[leaf].has_value(); }
    const OpeningGroup& at(std::size_t leaf) const { return groups_.at(bindings_.at(leaf).value()); }
    OpeningGroup& at(std::size_t leaf) { return groups_.at(bindings_.at(leaf).value()); }

    // One sampled pulse. A held fully open group retains its phase. Publish
    // each moving leaf in link order with its prior and resulting endpoint.
    template<class Hold,class Publish> void advance(unsigned step,Hold hold,Publish publish) {
        for (auto& group:groups_) {
            auto& motion=group.motion;
            if (!motion.travel()) continue;
            const bool wasOpen=motion.open();
            if (wasOpen) {
                if (group.near(hold)) continue;
                motion.aim(false);
            }
            motion.advance(step);
            for (auto leaf:group.leaves) publish(leaf,motion,wasOpen);
        }
    }
    // Sample a borrowed native-width clock. Coalesce overshoot into a single
    // pulse, keeping accrual and the simulation's sampling point independent.
    template<class Counter,class Hold,class Publish>
    bool sample(Counter& ticks,unsigned interval,unsigned step,Hold hold,Publish publish) {
        if (!consumeSampleInterval(ticks,interval)) return false;
        advance(step,hold,publish);
        return true;
    }
    template<class Hold> void advance(unsigned step,Hold hold) {
        advance(step,hold,[](auto,const auto&,bool){});
    }
private:
    std::vector<std::optional<std::size_t>> bindings_;
    std::vector<OpeningGroup> groups_;
};
}
