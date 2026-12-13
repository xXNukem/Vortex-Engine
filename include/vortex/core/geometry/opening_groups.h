#pragma once
#include "vortex/core/geometry/sliding_opening.h"
#include "vortex/core/geometry/slide.h"
#include "vortex/core/rational_time.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <limits>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

// Synchronous operations. Supply exclusive access to mutable state during a call.
// Independent examples and edge cases: tests/vortex/simulation_mechanisms.cpp.
namespace vortex {
// A stationary frame in cell units. The displacement of the moving halves
// is specified in the consumer's sample units, e.g. 32 texels for a 64-wide
// split texture. The frame remains available for contacts at every phase.
enum class OpeningAxis { alongX,alongY,diagonal,reverseDiagonal };
struct OpeningCell {
    int x,y;
    Point fullOffset{};
    OpeningAxis axis{OpeningAxis::alongY};
    Point center() const { return {x+.5,y+.5}; }
    Segment frame() const {
        const double a=x,b=y;
        switch (axis) {
        case OpeningAxis::alongX: return {{a,b+.5},{a+1,b+.5}};
        case OpeningAxis::alongY: return {{a+.5,b},{a+.5,b+1}};
        case OpeningAxis::diagonal: return {{a,b},{a+1,b+1}};
        case OpeningAxis::reverseDiagonal: return {{a+1,b},{a,b+1}};
        }
        throw std::invalid_argument("Invalid opening axis");
    }
    bool near(int px,int py,unsigned radius) const {
        return std::abs(std::int64_t(x)-px)<=radius && std::abs(std::int64_t(y)-py)<=radius;
    }
};

// Walk a caller-owned chain in link order. visit(id,previous) supplies the
// optional successor, with no predecessor for the first visit. A bad ID or
// repeated link is reported before invoking the callback on that ID. Already
// issued callbacks are not rolled back. Exceptions propagate to the caller.
enum class OpeningChainStatus { complete,outOfBounds,cycle };
template<class Visit>
OpeningChainStatus visitOpeningChain(std::size_t count,std::size_t head,Visit visit) {
    std::vector<bool> seen(count);
    std::optional<std::size_t> previous;
    for (std::optional<std::size_t> id=head;id;) {
        if (*id>=count) return OpeningChainStatus::outOfBounds;
        if (seen[*id]) return OpeningChainStatus::cycle;
        seen[*id]=true;
        const auto next=visit(*id,previous);
        previous=id;
        id=next;
    }
    return OpeningChainStatus::complete;
}

// One motion drives linked leaves, optionally including passive attachments
// shared by multiple groups. Ids are caller-defined indices in [0,leafCount).
struct OpeningLink {
    bool driven;
    std::optional<std::size_t> next;
    std::optional<OpeningCell> cell{};
};
struct OpeningPose {
    unsigned travel;
    bool passable,closing;
    Point offset;
    static OpeningPose sample(const SlidingOpening& motion,Point fullOffset) {
        return {motion.travel(),motion.open(),motion.closing(),motion.displacement(fullOffset)};
    }
};
struct OpeningGroup {
    SlidingOpening motion;
    std::vector<std::size_t> leaves;

    OpeningPose pose(Point fullOffset={}) const {
        return OpeningPose::sample(motion,fullOffset);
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

// Each sampled interval consumes one step and discards overshoot. tickMask
// selects the width of the wrapping native counter (e.g. 0xff for 8 bits).
struct OpeningTiming {
    unsigned step=1,interval=1;
    std::uint64_t tickMask=UINT64_MAX;
};
enum class OpeningOrder { open,onlyClosed,close,holdOpen };
struct OpeningChange {
    std::size_t leaf;
    bool driven,wasOpen;
    OpeningPose pose;
};

// Owns links, optional cell geometry, one motion per chain and a sampled
// clock. Configure either a contiguous group or native links via addChain.
// Issue orders and update on one thread. Observers receive values in link
// order, including passive attachments. They may inspect the new state but
// must not mutate this system. A throwing observer stops delivery and does
// not roll back published motion. See tests/vortex/opening_system.cpp.
class OpeningGroups {
public:
    explicit OpeningGroups(std::size_t leafCount=0,OpeningTiming timing={})
        : bindings_(leafCount),timing_(timing) {
        if (!timing.step || !timing.interval || timing.interval>timing.tickMask ||
            (timing.tickMask & (timing.tickMask+1)))
            throw std::invalid_argument("Invalid opening timing");
    }
    OpeningGroups(OpeningTiming timing,SlidingOpening motion,std::initializer_list<OpeningCell> cells)
        : OpeningGroups(cells.size(),timing) {
        addChain(0,motion,[&](std::size_t i,auto) {
            return OpeningLink{true,i+1<cells.size() ? std::optional<std::size_t>{i+1} : std::nullopt,
                               cells.begin()[i]};
        });
    }
    // Validate all links before publishing. Only passive IDs can be shared,
    // and a mapped shared attachment uses the same cell in each chain.
    template<class Decode>
    void addChain(std::size_t head,SlidingOpening motion,Decode decode) {
        OpeningGroup group{motion,{}};
        std::vector<OpeningLink> links;
        const auto result=visitOpeningChain(bindings_.size(),head,[&](auto leaf,auto previous) {
            const OpeningLink link=decode(leaf,previous);
            const auto& binding=bindings_[leaf];
            if (binding.group || (link.driven && binding.passive))
                throw std::invalid_argument("Duplicate opening binding");
            if (link.cell && binding.cell) {
                const auto& a=*link.cell;
                const auto& b=*binding.cell;
                if (a.x!=b.x || a.y!=b.y || a.axis!=b.axis ||
                    a.fullOffset.x!=b.fullOffset.x || a.fullOffset.y!=b.fullOffset.y)
                    throw std::invalid_argument("Conflicting opening attachment");
            }
            links.push_back(link);
            group.leaves.push_back(leaf);
            return link.next;
        });
        if (result!=OpeningChainStatus::complete) throw std::invalid_argument("Invalid opening chain");
        groups_.push_back(std::move(group));
        for (std::size_t i=0;i<links.size();++i) {
            auto& binding=bindings_[groups_.back().leaves[i]];
            if (links[i].driven) binding.group=groups_.size()-1;
            else binding.passive=true;
            if (links[i].cell) binding.cell=links[i].cell;
        }
    }
    // Find a driven leaf by native ID order. A query may read its cell or
    // other spatial binding without copying the game's coordinate table.
    template<class Match> std::optional<std::size_t> findLeaf(Match match) const {
        for (std::size_t i=0;i<bindings_.size();++i)
            if (bound(i) && match(i)) return i;
        return {};
    }
    bool allows(std::optional<std::size_t> leaf) const {
        return !leaf || at(*leaf).motion.open();
    }
    bool bound(std::size_t leaf) const { return leaf<bindings_.size() && bindings_[leaf].group.has_value(); }
    const OpeningGroup& at(std::size_t leaf) const { return groups_.at(bindings_.at(leaf).group.value()); }
    OpeningGroup& at(std::size_t leaf) { return groups_.at(bindings_.at(leaf).group.value()); }

    // Missing or passive IDs have no independent pose. Unmapped native
    // links still publish travel with zero offset. cell() requires a mapping.
    std::optional<OpeningPose> pose(std::size_t leaf) const {
        if (!bound(leaf)) return {};
        return samplePose(leaf,at(leaf).motion);
    }
    const OpeningCell& cell(std::size_t leaf) const { return bindings_.at(leaf).cell.value(); }
    std::optional<std::size_t> atCell(int x,int y) const {
        return findLeaf([&](auto i) {
            const auto& c=bindings_[i].cell;
            return c && c->x==x && c->y==y;
        });
    }
    // Native ID breaks ties. A cell with no driven leaf permits passage.
    bool allowsCell(int x,int y) const { return allows(atCell(x,y)); }
    // Whole-group proximity includes mapped passive links.
    bool near(std::size_t leaf,int x,int y,unsigned radius) const {
        return at(leaf).near([&](auto i) {
            const auto& c=bindings_[i].cell;
            return c && c->near(x,y,radius);
        });
    }

    // A denied, unbound or ineligible order has no effect. open takes its
    // first step from rest immediately and reverses in place during travel.
    // onlyClosed rejects a moving/open group. close changes direction for
    // the next pulse. holdOpen reaches the open endpoint immediately.
    template<class Publish>
    bool request(std::size_t leaf,bool permitted,OpeningOrder order,Publish publish) {
        if (!permitted || !bound(leaf)) return false;
        auto& group=at(leaf);
        const bool wasOpen=group.motion.open();
        const auto notify=[&](auto id){ publish(change(id,group.motion,wasOpen)); };
        switch (order) {
        case OpeningOrder::onlyClosed:
            if (group.motion.travel()) return false;
            [[fallthrough]];
        case OpeningOrder::open:
            group.request(timing_.step,notify);
            break;
        case OpeningOrder::close:
            group.motion.aim(false);
            for (auto id:group.leaves) notify(id);
            break;
        case OpeningOrder::holdOpen:
            group.hold(std::numeric_limits<unsigned>::max(),notify);
            break;
        }
        return true;
    }
    bool request(std::size_t leaf,bool permitted,OpeningOrder order=OpeningOrder::open) {
        return request(leaf,permitted,order,[](OpeningChange){});
    }

    // Separate accrual and sampling allow a game to choose the sampling
    // point. update combines them. A true hold(x,y) on any mapped cell keeps
    // the fully open group in place. Return true when the interval elapsed.
    void accrue(std::uint64_t ticks) { ticks_=(ticks_+ticks)&timing_.tickMask; }
    template<class Hold,class Publish> bool sample(Hold hold,Publish publish) {
        return sample(ticks_,timing_.interval,timing_.step,[&](auto i) {
            const auto& c=bindings_[i].cell;
            return c && hold(c->x,c->y);
        },[&](auto id,const auto& motion,bool wasOpen){ publish(change(id,motion,wasOpen)); });
    }
    template<class Hold,class Publish> bool update(std::uint64_t ticks,Hold hold,Publish publish) {
        accrue(ticks);
        return sample(hold,publish);
    }
    template<class Hold> bool update(std::uint64_t ticks,Hold hold) {
        return update(ticks,hold,[](OpeningChange){});
    }
    bool update(std::uint64_t ticks) { return update(ticks,[](int,int){return false;}); }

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
    OpeningPose samplePose(std::size_t id,const SlidingOpening& motion) const {
        const auto& c=bindings_[id].cell;
        return OpeningPose::sample(motion,c ? c->fullOffset : Point{});
    }
    OpeningChange change(std::size_t id,const SlidingOpening& motion,bool wasOpen) const {
        return {id,bound(id),wasOpen,samplePose(id,motion)};
    }
    struct Binding {
        std::optional<std::size_t> group;
        std::optional<OpeningCell> cell;
        bool passive{};
    };
    std::vector<Binding> bindings_;
    std::vector<OpeningGroup> groups_;
    OpeningTiming timing_;
    std::uint64_t ticks_{};
};
}
