#pragma once
#include "vortex/core/geometry/slide.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <vector>

// Synchronous operations. Supply exclusive access to mutable state during a call.
// Independent examples and edge cases: tests/vortex/simulation_mechanisms.cpp.
namespace vortex {
// A byte travel counter in a packed word, with signed-byte endpoint tests
// after addition/subtraction. Other flag bits survive each update.
struct ByteOpeningCycle {
    std::uint8_t limit;
    std::uint16_t openingBit;
    std::uint16_t advance(std::uint16_t state,std::uint8_t delta) const {
        auto travel=std::uint8_t(state);
        if (state&openingBit) {
            travel=std::uint8_t(travel+delta);
            if (travel>=limit && travel<128) {
                travel=limit;
                state^=openingBit;
            }
        } else {
            travel=std::uint8_t(travel-delta);
            if (travel>=128) travel=0;
        }
        return (state&0xff00)|travel;
    }
    void advance(std::vector<std::uint16_t>& states,std::uint8_t delta) const {
        for (auto& state:states) state=advance(state,delta);
    }
};

// The b endpoint remains fixed; full span is 1, fully retracted is 0.
inline Segment retractedSegment(Segment closed,double span) {
    return {segmentPoint(closed.b,closed.a,span),closed.b};
}
// Pair exactly two faces of one opening, in source order. Ambiguous groups
// and unmatched orientations have no geometry.
template<class Faces,class Id,class Matches,class Publish>
void pairOpeningFaces(const Faces& faces,Id id,Matches matches,Publish publish) {
    for (std::size_t i=0;i<faces.size();++i) {
        std::size_t count=0,partner=i;
        for (std::size_t j=0;j<faces.size();++j) {
            if (id(faces[i])!=id(faces[j])) continue;
            ++count;
            if (j>i && matches(faces[i],faces[j])) partner=j;
        }
        if (count==2 && partner!=i) publish(faces[i],faces[partner]);
    }
}
// Enumerate oriented visible faces in source order. Each face is sampled
// from the same group coverage as its full-width passage barrier.
template<class Group,class Visit>
void visitOpeningLeaves(const Group& group,double fraction,Visit visit) {
    if (fraction<=0) return;
    for (const auto& face:group.faces)
        visit(face,retractedSegment({face.a,face.b},fraction),fraction);
}
// Apply opening requests caused by actual movement attempts in actor and
// connection order. An absent approach discards the attempt. The caller
// decodes each native request and may retain locks or refresh opening state.
// Later decisions observe all preceding edits to borrowed state.
template<class Attempts,class Approach,class Apply>
void requestApproachedOpenings(const Attempts& attempts,Approach approach,Apply apply) {
    for (const auto& attempt:attempts) {
        const auto candidate=approach(attempt);
        if (!candidate) continue;
        for (std::size_t edge=0;edge<candidate->connections;++edge)
            apply(attempt,*candidate,edge);
    }
}
struct OpeningCoverage { bool blocked; double visibleFraction; };

// An independently configurable retraction endpoint and passage threshold
// for the byte cycle. A word is always borrowed. Requests preserve all flags,
// while holding a passage sets the selected travel and retains only the given
// high bits. Setting openingOnly disables passage on the return stroke.
// The signed endpoint test requires travel limits in [1,127]. See the
// sector traversal and two-sided rendering test in opening_system.cpp.
class OpeningPhases {
public:
    constexpr OpeningPhases(ByteOpeningCycle cycle,std::uint8_t retractedAt,
                            std::uint8_t passableAt,std::uint8_t holdAt,
                            std::uint16_t keepFlags=0xff00,bool openingOnly=false)
        : cycle_(cycle),retract_(retractedAt),pass_(passableAt),hold_(holdAt),
          keep_(keepFlags),openingOnly_(openingOnly) {
        if (!cycle.limit || cycle.limit>127 || !cycle.openingBit || (cycle.openingBit&255) ||
            (cycle.openingBit&(cycle.openingBit-1)) || !retract_ || retract_>cycle.limit ||
            !pass_ || pass_>hold_ || hold_>cycle.limit || (keep_&255))
            throw std::invalid_argument("Invalid opening phases");
    }
    constexpr ByteOpeningCycle cycle() const { return cycle_; }
    constexpr bool active(std::uint16_t word) const { return (word&(cycle_.openingBit|255))!=0; }
    constexpr bool passable(std::uint16_t word) const {
        return (!openingOnly_ || (word&cycle_.openingBit)) && std::uint8_t(word)>=pass_;
    }
    constexpr bool visible(std::uint16_t word) const { return std::uint8_t(word)<retract_; }
    // Divide the two integer spans separately to retain the sampling phase
    // on either side of a moving edge.
    constexpr double travelFraction(std::uint16_t word) const {
        return visible(word) ? double(std::uint8_t(word))/retract_ : 1.;
    }
    constexpr OpeningCoverage coverage(std::uint16_t word) const {
        return {!passable(word),visible(word) ? double(retract_-std::uint8_t(word))/retract_ : 0.};
    }
    constexpr bool request(std::uint16_t& word,bool permitted,bool renewAtPeak=true) const {
        if (!permitted || (!renewAtPeak && std::uint8_t(word)>=cycle_.limit)) return false;
        word|=cycle_.openingBit;
        return true;
    }
    constexpr void hold(std::uint16_t& word) const {
        word=(word&keep_)|cycle_.openingBit|hold_;
    }
private:
    ByteOpeningCycle cycle_;
    std::uint8_t retract_,pass_,hold_;
    std::uint16_t keep_;
    bool openingOnly_;
};

// Shared read-only binding for contact geometry, rendering and surface marks.
// Borrow the vector object, reading the current word on each sample. Replacing
// its elements or reallocating its storage is safe between calls. Serialize
// updates. Missing groups supply neither a barrier nor a visible surface.
// Pass this view directly to a ray world's coverage selector. See
// tests/vortex/opening_system.cpp and examples/room/sector_scene.h.
class OpeningStateView {
public:
    OpeningStateView(OpeningPhases phases,const std::vector<std::uint16_t>& words)
        : phases_(phases),words_(words) {}
    OpeningStateView(OpeningPhases,const std::vector<std::uint16_t>&&)=delete;

    struct Sample { OpeningCoverage coverage; double displacement; };
    std::optional<Sample> sample(std::size_t id) const {
        if (id>=words_.size()) return {};
        const auto word=words_[id];
        return Sample{phases_.coverage(word),phases_.travelFraction(word)};
    }
    template<class Group>
    double operator()(const Group& group) const {
        const auto pose=sample(group.stateIndex);
        return pose ? pose->coverage.visibleFraction : 0.;
    }
private:
    OpeningPhases phases_;
    const std::vector<std::uint16_t>& words_;
};

class OpeningGeometry {
public:
    // Rebuild two distinct contact layers from one snapshot. Groups provide
    // nonempty oriented faces; policy selects blocking and visible coverage.
    // The returned layers remain valid until the next publication.
    template<class Groups,class Coverage>
    void publish(const std::vector<Segment>& fixed,const Groups& groups,Coverage coverage) {
        barriers_=fixed;
        leaves_.clear();
        for (const auto& group:groups) {
            const std::optional<OpeningCoverage> state=coverage(group);
            if (!state || group.faces.empty()) continue;
            const auto& front=group.faces.front();
            if (state->blocked) barriers_.push_back({front.a,front.b});
            visitOpeningLeaves(group,state->visibleFraction,[&](const auto&,Segment edge,double) {
                leaves_.push_back(edge);
            });
        }
    }
    template<class Groups,class Coverage>
    void update(ByteOpeningCycle cycle,std::vector<std::uint16_t>& states,std::optional<std::uint8_t> delta,
                const std::vector<Segment>& fixed,const Groups& groups,Coverage coverage) {
        if (delta) cycle.advance(states,*delta);
        publish(fixed,groups,coverage);
    }
    // Advance the borrowed state table once, then publish both layers using
    // each group's stateIndex. Absent IDs contribute no geometry. An empty
    // delta republishes without ticking, e.g. after a level replacement.
    template<class Groups>
    void update(OpeningPhases phases,std::vector<std::uint16_t>& states,std::optional<std::uint8_t> delta,
                const std::vector<Segment>& fixed,const Groups& groups) {
        const OpeningStateView view{phases,states};
        update(phases.cycle(),states,delta,fixed,groups,[&](const auto& group)->std::optional<OpeningCoverage> {
            const auto pose=view.sample(group.stateIndex);
            if (!pose) return {};
            return pose->coverage;
        });
    }
    const auto& barriers() const { return barriers_; }
    const auto& leaves() const { return leaves_; }
private:
    std::vector<Segment> barriers_,leaves_;
};
}
