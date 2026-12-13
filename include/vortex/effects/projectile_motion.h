#pragma once
#include <vortex/core/geometry/incremental_line.h>
#include <vortex/core/geometry/point.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

// Synchronous operations. Supply exclusive access to mutable state during a call.
// Independent examples and edge cases: tests/vortex/simulation_mechanisms.cpp.
namespace vortex::effects {
// Optional acquisition from ordered, projected candidates. The game supplies
// the sample order and eligibility for each operation. Later eligible samples
// have priority. All distances in this window are logical screen columns.
enum class LockMode { fixed, track, snap, multiple };
struct TargetWindow { int width,center,cellWidth,phase,step; };
struct TargetColumn { int column; bool align=true,track=true,multiple=true; };

// Copies candidate records. Pointers inside them remain host-owned. Keep the
// targets alive until the next acquisition or until the lock set is discarded.
// Access from a single simulation thread. See tests/vortex/flight_system.cpp.
template<class Candidate,unsigned Slots>
class TargetLocks {
    static_assert(Slots>0);
public:
    explicit TargetLocks(int initialColumn=0) : column(initialColumn) {}
    int column;
    std::optional<Candidate> candidate;
    std::array<std::optional<Candidate>,Slots> locks{};

    // Aligned candidates are shifted by phase, wrapped at width, then binned.
    // Fixed selects the last alignment at the old column before recentering.
    // Track closes by one step per pulse, snapping when within one step,
    // aligned, or retaining a previous selection. Snap takes the focus at
    // once. Multiple cycles through slots and keeps the most recent records.
    template<class Range,class Select>
    void acquire(TargetWindow window,LockMode mode,bool retain,bool pulse,
                 const Range& samples,Select select) {
        if (window.center<0 || window.center>=window.width || window.cellWidth<=0 ||
            window.step<=0 || window.phase<0)
            throw std::invalid_argument("Invalid target window");
        const bool held=retain && locks[0].has_value();
        if (column<0 || column>=window.width) column=window.center;
        candidate.reset();
        locks={};
        latest_=0;
        unsigned slot=0;
        std::optional<Candidate> aligned;
        int goal=window.center;
        for (const auto& sample:samples) {
            const TargetColumn entry=select(sample);
            if (entry.column<0 || entry.column>=window.width) continue;
            if (mode==LockMode::multiple) {
                if (!entry.multiple) continue;
                latest_=slot;
                locks[slot]=sample;
                slot=(slot+1)%Slots;
                continue;
            }
            const auto shifted=(std::int64_t(entry.column)+window.phase)%window.width;
            if (entry.align && shifted/window.cellWidth==column/window.cellWidth) aligned=sample;
            if (entry.track) { candidate=sample; goal=entry.column; }
        }
        if (mode==LockMode::multiple) { column=window.center; return; }
        if (mode==LockMode::fixed) { column=window.center; locks[0]=aligned; return; }
        if (mode==LockMode::snap || (candidate && (aligned || held)) || std::abs(goal-column)<=window.step) {
            column=goal;
            locks[0]=candidate;
        } else if (pulse) column+=goal>column ? window.step : -window.step;
    }

    // Display order is newest first. Launch order uses occupied slot indices.
    unsigned recentSlot(unsigned index) const { return (latest_+Slots-index%Slots)%Slots; }
    unsigned count() const {
        return static_cast<unsigned>(std::count_if(locks.begin(),locks.end(),
            [](const auto& slot){return slot.has_value();}));
    }
    const Candidate& locked(unsigned index) const {
        for (const auto& slot:locks) {
            if (!slot) continue;
            if (!index) return *slot;
            --index;
        }
        throw std::out_of_range("Unoccupied target index");
    }
private:
    unsigned latest_{};
};

// Directed integral flight in unsigned world coordinates. Contact receives
// signed proposals before an axis commits. Life and impact duration are substeps.
struct DirectedFlight {
    std::uint32_t x{},y{};
    unsigned life{};
    IncrementalLine line;
    bool impact{};
    unsigned impactAge{},impactDuration{};
};
enum class FlightContact { pass, stop, expire };

// Records extend DirectedFlight. Guide once in storage order, then visit newest
// first per substep. Callbacks may change policy/state but must not resize shots.
template<class Record,class Guide,class Contact>
void advanceFlights(std::vector<Record>& shots,unsigned steps,int stride,Guide guide,Contact contact) {
    for (auto& shot:shots)
        if (!shot.impact) guide(shot);
    for (unsigned step=0;step<steps;++step) {
        for (auto it=shots.rbegin();it!=shots.rend();++it) {
            auto& shot=*it;
            if (!shot.life || !--shot.life) continue;
            if (shot.impact) {
                if (++shot.impactAge==shot.impactDuration) shot.life=0;
                continue;
            }
            shot.line.advance([&](bool vertical,int sign) {
                const auto delta=std::int64_t(sign)*stride;
                const auto x=std::int64_t(shot.x)+(vertical ? 0 : delta);
                const auto y=std::int64_t(shot.y)+(vertical ? delta : 0);
                switch (contact(shot,x,y)) {
                case FlightContact::pass:
                    // The contact policy sees the signed proposal. Only an accepted
                    // step wraps into the unsigned world coordinates of DirectedFlight.
                    shot.x = static_cast<decltype(shot.x)>(x);
                    shot.y = static_cast<decltype(shot.y)>(y);
                    return true;
                case FlightContact::stop:
                    shot.impact = true;
                    break;
                case FlightContact::expire:
                    shot.life = 0;
                    break;
                }
                return false;
            });
        }
    }
    shots.erase(std::remove_if(shots.begin(),shots.end(),[](const auto& shot){return !shot.life;}),shots.end());
}

struct RayFlight { double x{},y{},traveled{}; };
struct RayDisplacement { Point direction; double distance; };

// Stable fixed slots. Each step visits occupied slots in index order; returning
// false retires the record after its presentation/contact policy has run.
template<class Record,std::size_t N>
class ProjectileSlots {
public:
    std::size_t size() const { return count_; }
    std::optional<std::size_t> firstFree() const {
        for (std::size_t i=0;i<N;++i) if (!slots_[i]) return i;
        return {};
    }
    Record& admit(std::size_t index,Record value) {
        auto& slot=slots_.at(index);
        if (slot) throw std::logic_error("Occupied projectile slot");
        auto& result=slot.emplace(std::move(value));
        ++count_;
        return result;
    }
    // A ray step borrows all policies until return. Propose a displacement
    // (empty for stationary effects). Query the nearest permitted travel and
    // game contact payload. Publish after committing position; false retires
    // the slot. Neither query nor publish may admit records during traversal.
    template<class Propose,class Query,class Publish>
    void advanceRays(Propose propose,Query query,Publish publish) {
        advance([&](std::size_t index,Record& shot) {
            using Hit=std::invoke_result_t<Query,Record&,Point,Point,double>;
            Hit hit{};
            if (const auto step=propose(shot)) {
                hit=query(shot,Point{shot.x,shot.y},step->direction,step->distance);
                const double travel=hit ? hit->distance : step->distance;
                shot.x+=step->direction.x*travel;
                shot.y+=step->direction.y*travel;
                shot.traveled+=travel;
            }
            return publish(index,shot,hit);
        });
    }
private:
    template<class Step> void advance(Step step) {
        for (std::size_t i=0;i<N;++i)
            if (slots_[i] && !step(i,*slots_[i])) {
                slots_[i].reset();
                --count_;
            }
    }
    std::array<std::optional<Record>,N> slots_{};
    std::size_t count_{};
};
}
