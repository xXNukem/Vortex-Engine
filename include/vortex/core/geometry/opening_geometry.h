#pragma once
#include "vortex/core/geometry/slide.h"
#include <cstdint>
#include <optional>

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
    const auto& barriers() const { return barriers_; }
    const auto& leaves() const { return leaves_; }
private:
    std::vector<Segment> barriers_,leaves_;
};
}
