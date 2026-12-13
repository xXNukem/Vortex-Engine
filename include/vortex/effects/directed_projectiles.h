#pragma once

#include <vortex/core/frame_sequence.h>
#include <vortex/effects/contact.h>
#include <vortex/effects/projectile_motion.h>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace vortex::effects {

// Integral world positions and substep lifetimes. An impact clip occupies
// count * period substeps and is also bounded by remaining life. A count of
// zero removes the projectile immediately on contact. When hideUntilPresented
// is selected, the first flight image waits for an explicit acknowledgement.
// This affects visibility only. An impact is always visible immediately.
struct DirectedLaunch {
    std::uint32_t x{},y{};
    unsigned life{};
    IncrementalLine line;
    unsigned impactBase{},impactCount{},period=1;
    bool hideUntilPresented{};
};

struct DirectedProjectile : DirectedFlight {
    unsigned impactBase{},impactCount{};
    bool firstFrame{};

    unsigned impactFrame() const {
        const auto period=impactCount ? impactDuration/impactCount : 0;
        return impactBase+(period ? impactAge/period : 0);
    }
};
struct FlightImages { unsigned first{},count=1,initial{}; };
struct FlightPoint { std::int64_t x,y; };

// Override only the relevant operations in a derived policy. Guide before
// substeps in launch order. Query a target only if terrain permits the axis.
// On contact, impact receives the uncommitted proposal and exactly one of
// surface or target. Return true to play the configured impact clip. The
// target payload may be any optional value shared by target and impact.
struct DirectedPolicy {
    void guide(DirectedProjectile&) const {}
    std::optional<std::size_t> target(const DirectedProjectile&,FlightPoint) const { return {}; }
    bool impact(const DirectedProjectile&,FlightPoint,const std::optional<Impact>&,
                const std::optional<std::size_t>&) const { return true; }
};

// Bounded, compacting pool. A Record may extend DirectedProjectile with
// application data. The pool owns all records. References to individual
// records expire on mutation. Use from a single simulation thread. Borrowed
// policies and callbacks must not re-enter or resize the pool. Independent
// examples and order checks in tests/vortex/flight_system.cpp.
template<unsigned Capacity,class Record=DirectedProjectile>
class DirectedProjectiles {
public:
    struct Launch { DirectedLaunch flight; Record record{}; };

    unsigned available() const { return Capacity-static_cast<unsigned>(records_.size()); }
    const std::vector<Record>& records() const { return records_; }

    // Spatial cache key. Copies share the same key until the next launch or
    // update. Acknowledging a presentation never invalidates geometry.
    std::uint64_t revision() const { return revision_; }

    // Replaces the motion fields of record, retaining the supplied payload.
    // Reject a full pool, zero life or invalid clip without changing state.
    bool launch(Launch request) {
        const auto& f=request.flight;
        constexpr auto max=std::numeric_limits<unsigned>::max();
        if (!available() || !f.life || !f.period || f.impactCount>max/f.period ||
            (f.impactCount && f.impactCount-1>max-f.impactBase)) return false;
        static_cast<DirectedProjectile&>(request.record)={
            {f.x,f.y,f.life,f.line,false,0,f.impactCount*f.period},
            f.impactBase,f.impactCount,f.hideUntilPresented};
        records_.reserve(Capacity);
        records_.push_back(std::move(request.record));
        revision_=++nextRevision_;
        return true;
    }

    // Generate in launch order up to the available capacity. Stop at the
    // first rejected request and return the number successfully admitted.
    template<class Select>
    unsigned launchBatch(unsigned count,Select select) {
        const auto limit=std::min(count,available());
        unsigned accepted=0;
        while (accepted<limit && launch(select(accepted))) ++accepted;
        return accepted;
    }

    // Life decrements before motion, newest first. Process the major axis
    // before the optional minor axis, keeping earlier accepted coordinates.
    // Empty terrain admits all coordinates. An out-of-domain proposal that
    // was not handled by a contact expires instead of wrapping.
    template<class Policy=DirectedPolicy>
    void advance(unsigned steps,int stride,CollisionQuery terrain={},const Policy& policy={}) {
        if (stride<=0) throw std::invalid_argument("Invalid directed projectile stride");
        if (records_.empty()) return;
        revision_=++nextRevision_;
        advanceFlights(records_,steps,stride,[&](Record& shot){policy.guide(shot);},
            [&](Record& shot,std::int64_t x,std::int64_t y) {
                const FlightPoint proposal{x,y};
                std::optional<Impact> surface;
                if (terrain.trace)
                    surface=terrain.trace(terrain.context,{double(shot.x),double(shot.y)},{double(x),double(y)});
                using Target=decltype(policy.target(shot,proposal));
                const auto target=surface ? Target{} : policy.target(shot,proposal);
                if (surface || target) {
                    if (!policy.impact(shot,proposal,surface,target) || !shot.impactCount)
                        return FlightContact::expire;
                    shot.firstFrame=false;
                    return FlightContact::stop;
                }
                constexpr auto max=std::numeric_limits<std::uint32_t>::max();
                return x<0 || y<0 || x>max || y>max ? FlightContact::expire : FlightContact::pass;
            });
    }

    void presented() { for (auto& shot:records_) shot.firstFrame=false; }

    // Publish visible images newest first. Flight animation uses the supplied
    // absolute frame number. Impact animation uses simulation substeps.
    // Zero-length flight clips are omitted. Reading does not acknowledge.
    template<class Visible,class Images,class Publish>
    void publish(std::uint64_t frame,Visible visible,Images images,Publish emit) const {
        for (auto it=records_.rbegin();it!=records_.rend();++it) {
            const auto& shot=*it;
            if (shot.firstFrame || !visible(shot)) continue;
            if (shot.impact) emit(shot,shot.impactFrame());
            else {
                const FlightImages clip=images(shot);
                if (!clip.count) continue;
                const FrameSequence cycle{clip.count,Playback::loop};
                emit(shot,clip.first+cycle.sample(frame+clip.initial).frame);
            }
        }
    }

private:
    inline static std::atomic<std::uint64_t> nextRevision_{};
    std::uint64_t revision_{};
    std::vector<Record> records_;
};
}
