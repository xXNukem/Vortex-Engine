#pragma once

#include "vortex/core/frame_sequence.h"
#include "vortex/render/first_person/sprites/image_edits.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <type_traits>
#include <vector>

namespace vortex::sprites {
// A cycle can start late and rest on frame zero outside its active window.
// Times are in whole simulation steps. A zero period leaves the ordinal
// unwrapped and a zero duration continues to the end of the period.
struct ImageCycle {
    FrameSequence frames;
    unsigned interval=1,period{},start{},duration{};
    unsigned sample(std::uint64_t tick) const {
        if (!interval || !frames.length || (period && (start>=period || duration>period-start)))
            throw std::invalid_argument("Invalid image cycle");
        const auto local=period ? tick%period : tick;
        if (local<start || (duration && local-start>=duration)) return 0;
        return frames.sample((local-start)/interval).frame;
    }
};

struct ImagePatch {
    std::size_t destination,first;
    int x,y;
    ImageCycle cycle;
    unsigned stride=1,lastFrame=UINT32_MAX;
};
struct ColumnFlow {
    std::size_t destination;
    unsigned period,phase;
    std::vector<ColumnRun> columns;
};
struct ImageRange {
    std::size_t first;
    ImageCycle cycle;
    // Relative loops advance the current image once per interval, keeping
    // each instance's initial phase. Absolute ranges sample the global tick.
    bool relative{};
};

// Immutable animation data. Slots are zero-based, coordinates are in texels.
// Scroll the selected columns first, then apply patches in order (including
// transparent texels), then publish the first matching range per instance.
// Invalid edits stop before publication. Earlier edits retain their revision.
// Invalid cycles and unrepresentable ranges throw. See scene_resources.cpp.
struct SpriteProgram {
    std::vector<ColumnFlow> flows;
    std::vector<ImagePatch> patches;
    std::vector<ImageRange> ranges;

    bool compose(Bank& bank,std::uint64_t tick,bool scroll=true) const {
        if (scroll) for (const auto& flow:flows) {
            if (!flow.period || flow.phase>=flow.period || flow.columns.size()>UINT32_MAX) return false;
            const auto phase=unsigned((tick%flow.period+flow.phase)%flow.period);
            if (!rotateImageColumns(bank,flow.destination,unsigned(flow.columns.size()),phase,flow.period,
                                    [&](auto i){return flow.columns[i];})) return false;
        }
        for (const auto& patch:patches) {
            const auto frame=std::min(patch.cycle.sample(tick),patch.lastFrame);
            const auto offset=std::uint64_t(frame)*patch.stride;
            if (offset>SIZE_MAX-patch.first ||
                !copyImageRegion(bank,patch.destination,patch.first+std::size_t(offset),patch.x,patch.y))
                return false;
        }
        return true;
    }
    void publish(std::vector<Instance>& objects,std::uint64_t tick) const {
        for (auto& object:objects) for (const auto& range:ranges) {
            const auto& cycle=range.cycle;
            if (object.image<range.first || object.image-range.first>=cycle.frames.length) continue;
            if (cycle.frames.length-1>SIZE_MAX-range.first)
                throw std::overflow_error("Sprite range exceeds slot indices");
            if (range.relative) {
                if (!cycle.interval || cycle.period || cycle.start || cycle.duration ||
                    cycle.frames.playback!=Playback::loop)
                    throw std::invalid_argument("Invalid relative image loop");
                if (tick%cycle.interval==0)
                    object.image=range.first+stepLoop(unsigned(object.image-range.first),
                                                     cycle.frames.length,cycle.frames.reverse);
            } else object.image=range.first+cycle.sample(tick);
            break;
        }
    }
};

// Advance every intervening step, including the wrap to zero, so cumulative
// column edits and relative frames are independent of rendering frequency.
// A null bank disables only image edits. A malformed edit throws and consumes
// the failing step. Supply exclusive access to bank and objects during update.
template<class Counter>
class SpritePlayback {
    static_assert(std::is_unsigned_v<Counter> && !std::is_same_v<Counter,bool>);
public:
    SpritePlayback(double periodSeconds,double tolerance=0) : period_(periodSeconds),tolerance_(tolerance) {
        if (!(period_>0) || !std::isfinite(period_) || !(tolerance_>=0 && tolerance_<1))
            throw std::invalid_argument("Invalid sprite period");
    }
    Counter tick() const { return tick_; }
    void step(const SpriteProgram& program,std::vector<Instance>& objects,Bank* bank=nullptr) {
        ++tick_;
        if (bank && !program.compose(*bank,tick_)) throw std::runtime_error("Invalid sprite animation edit");
        program.publish(objects,tick_);
    }
    void update(double seconds,const SpriteProgram& program,std::vector<Instance>& objects,Bank* bank=nullptr) {
        if (!std::isfinite(seconds) || seconds<=0) return;
        clock_.run(seconds,period_,tolerance_,[&]{ step(program,objects,bank); return true; });
    }
private:
    double period_,tolerance_;
    FixedFrameClock clock_;
    Counter tick_{};
};

// Discrete elevation in world units. The supplied cycleSteps must span a
// whole number of wraps. Leave the initial authored height untouched until
// the first step, then publish in [0,range), even after complete cycles.
class WrappedHeights {
public:
    WrappedHeights(double periodSeconds,double delta,double range,unsigned cycleSteps,double tolerance=0)
        : period_(periodSeconds),delta_(delta),range_(range),cycle_(cycleSteps),tolerance_(tolerance) {
        if (!(range>0) || !std::isfinite(range) || !cycleSteps || !std::isfinite(delta*cycleSteps) ||
            std::fmod(delta*cycleSteps,range)!=0 || !(period_>0) || !std::isfinite(period_*cycle_) ||
            !(tolerance_>=0 && tolerance_<1)) throw std::invalid_argument("Invalid height cycle");
    }
    template<class Select>
    void update(double seconds,std::vector<Instance>& objects,Select select) {
        if (!std::isfinite(seconds) || seconds<=0) return;
        const double duration=cycle_*period_;
        auto steps=clock_.take(std::fmod(seconds,duration),period_,tolerance_);
        if (!steps && seconds>=duration) steps=cycle_;
        if (!steps) return;
        for (auto& object:objects) if (select(object.image)) {
            const double z=std::fmod(object.z+delta_*steps,range_);
            object.z=z<0 ? z+range_ : z;
        }
    }
private:
    double period_,delta_,range_;
    unsigned cycle_;
    double tolerance_;
    FixedFrameClock clock_;
};
}
