#pragma once
#include <vortex/core/geometry/incremental_line.h>
#include <vortex/core/geometry/point.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <type_traits>
#include <utility>
#include <stdexcept>
#include <vector>

// Synchronous operations. Supply exclusive access to mutable state during a call.
// Independent examples and edge cases: tests/vortex/simulation_mechanisms.cpp.
namespace vortex::effects {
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
                case FlightContact::pass: shot.x=x; shot.y=y; return true;
                case FlightContact::stop: shot.impact=true; break;
                case FlightContact::expire: shot.life=0; break;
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
