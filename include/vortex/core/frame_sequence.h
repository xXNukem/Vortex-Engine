#pragma once
#include "vortex/core/rational_time.h"
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <vector>
#include <type_traits>

// Synchronous operations. Supply exclusive access to mutable state during a call.
// Independent examples and edge cases: tests/vortex/simulation_mechanisms.cpp.
namespace vortex {
enum class Playback { once, loop, alternate, reflect };
struct FrameSample { unsigned frame; bool complete; };

// Sample an elapsed frame ordinal. Alternating cycles display both endpoints
// twice. A one-shot reports completion after the last frame's full interval.
struct FrameSequence {
    unsigned length;
    Playback playback=Playback::once;
    bool reverse=false;
    FrameSample sample(std::uint64_t ordinal) const {
        if (!length) throw std::invalid_argument("Empty frame sequence");
        if (playback==Playback::reflect && length>1) {
            const auto period=2ull*(length-1);
            const auto phase=ordinal%period;
            const auto frame=unsigned(std::min(phase,period-phase));
            return {reverse ? length-1-frame : frame,false};
        }
        const bool ended=playback==Playback::once && ordinal>=length;
        unsigned frame=ended ? length-1 : unsigned(ordinal%length);
        const bool returning=playback==Playback::alternate && (ordinal/length)%2;
        if (reverse!=returning) frame=length-1-frame;
        return {frame,ended};
    }
};

// A one-shot sequence backed by a caller-owned time in seconds. Use the
// same clip for frame selection during any number of draws. Advance reports
// completion once, after the last interval, and clamps to the duration. Set
// the clock to zero to restart. See tests/vortex/timeline.cpp for boundaries.
struct TimedFrames {
    unsigned length,ticksPerFrame,ticksPerSecond;
    double duration() const {
        if (!length || !ticksPerFrame || !ticksPerSecond)
            throw std::invalid_argument("Invalid clip rate");
        return double(length)*ticksPerFrame/ticksPerSecond;
    }
    FrameSample sample(double seconds) const {
        if (!(seconds>=0)) throw std::invalid_argument("Invalid playback time");
        if (seconds>=duration()) return {length-1,true};
        return {unsigned(std::min(seconds*ticksPerSecond/ticksPerFrame,double(length-1))),false};
    }
    bool advance(double& seconds,double elapsed) const {
        if (!(seconds>=0 && elapsed>=0)) throw std::invalid_argument("Invalid playback time");
        const auto end=duration();
        if (seconds>=end) return false;
        seconds=std::min(seconds+elapsed,end);
        return seconds==end;
    }
};

// A frame cursor driven by a rational sub-frame tick. Consecutive stages
// may rewind the frame while retaining fractional time. With a nonzero
// length, sample emits the endpoint once per cycle and rewinds for the next.
class FractionalFrames {
public:
    unsigned frame() const { return frame_; }
    void rewind() { frame_=0; }
    std::optional<FrameSample> sample(unsigned increment,unsigned period,unsigned length=0) {
        if (!advanceFraction(phase_,increment,period)) return {};
        const auto frame=++frame_;
        const bool endpoint=length && frame==length;
        if (endpoint) rewind();
        return FrameSample{frame,endpoint};
    }
private:
    unsigned phase_{},frame_{};
};

// Step a stored frame index. A direction change starts from the currently
// visible frame. The caller owns the cursor (including packed file fields).
inline unsigned stepLoop(unsigned frame,unsigned length,bool reverse=false) {
    if (!length || frame>=length) throw std::invalid_argument("Invalid looping frame");
    if (reverse) return frame ? frame-1 : length-1;
    return frame+1==length ? 0 : frame+1;
}

// Move one display frame towards the inclusive endpoint. Return false after
// the endpoint has occupied its full interval. Supports forward and reverse.
inline bool advanceToFrame(unsigned& frame,unsigned endpoint,unsigned increment) {
    if (!increment) throw std::invalid_argument("Zero frame increment");
    if (frame==endpoint) return false;
    if (frame<endpoint) frame+=std::min(increment,endpoint-frame);
    else frame-=std::min(increment,frame-endpoint);
    return true;
}
inline bool advanceToFrame(unsigned& frame,unsigned endpoint) {
    return advanceToFrame(frame,endpoint,1);
}

// A sampled instance borrows its native unsigned ordinal. An absent length
// leaves the counter free-running for a later game event. A bounded sequence
// restarts at zero on an empty range or a stale ordinal after a state change.
template<class UInt>
struct SampledFrame {
    UInt& ordinal;
    bool enabled;
    std::optional<unsigned> length;

    void advance() const {
        static_assert(std::is_unsigned_v<UInt>);
        if (!enabled) return;
        if (!length) ++ordinal;
        else ordinal=ordinal<*length ? stepLoop(ordinal,*length) : 0;
    }
};

template<class Instances,class Select>
void advanceSampledFrames(Instances& instances,Select select) {
    for (auto& instance:instances) select(instance).advance();
}

// Advance a native unsigned ordinal, preserving its storage width. Signal
// the terminal boundary after the increment, including a zero-length run.
template<class UInt> bool stepUntil(UInt& cursor,std::size_t end) {
    static_assert(std::is_unsigned_v<UInt>);
    return ++cursor>=end;
}

// One-shot presentation clock in fractional frames. Reset on a new sequence.
// Tolerance is expressed in frames. Completion is delivered once per run.
class FramePlayback {
public:
    void reset() { *this={}; }
    FrameSample advance(unsigned length,double frames,double tolerance=0) {
        if (!length || !(frames>=0) || !(tolerance>=0))
            throw std::invalid_argument("Invalid frame clock");
        if (complete_) return {length-1,false};
        elapsed_=std::min(double(length),elapsed_+frames);
        const auto sample=FrameSequence{length}.sample(static_cast<unsigned>(
            std::min(double(length),elapsed_+tolerance)));
        const bool finished=sample.complete && !complete_;
        complete_=sample.complete;
        return {sample.frame,finished};
    }
private:
    double elapsed_{};
    bool complete_{};
};

// Fractional time carried between updates. take() retains the sub-frame
// remainder; run() discards it if the sequence ends during catch-up. Tolerance
// is measured in frames. Inputs and callbacks belong to the simulation thread.
class FixedFrameClock {
public:
    std::uint64_t take(double elapsed,double period,double tolerance=0) {
        if (!std::isfinite(elapsed) || elapsed<0 || !std::isfinite(period) || period<=0 ||
            !std::isfinite(tolerance) || tolerance<0 || tolerance>=1)
            throw std::invalid_argument("Invalid fixed frame interval");
        const double total=remainder_+elapsed;
        const double steps=std::floor(total/period+tolerance);
        if (steps>=std::ldexp(1.0,64)) throw std::overflow_error("Frame count overflow");
        remainder_=std::max(0.0,total-steps*period);
        return static_cast<std::uint64_t>(steps);
    }
    // Bound a host counter while preserving sub-frame time, even when the
    // complete interval exceeds that counter's representable range.
    unsigned takeBounded(double frames,unsigned limit) {
        if (!(frames>=0) || !std::isfinite(frames)) throw std::invalid_argument("Invalid frame interval");
        const auto total=remainder_+frames;
        const double whole=std::floor(total);
        remainder_=total-whole;
        return static_cast<unsigned>(std::min(whole,double(limit)));
    }
    // A bounded batch with tolerance expressed in input ticks, applied
    // before division. Preserve sub-tick debt on an early boundary. Once
    // capped, discard overshoot. Positive infinity (e.g. overflow converting
    // a finite duration to ticks) consumes the cap. Keep period and tolerance
    // fixed per clock.
    unsigned takeBounded(double elapsed,unsigned limit,double period,double tolerance) {
        if (!(elapsed>=0 && period>0 && tolerance>=0 && tolerance<period) ||
            !std::isfinite(period) || !std::isfinite(tolerance))
            throw std::invalid_argument("Invalid bounded period");
        const auto total=remainder_+elapsed;
        const double count=std::floor((total+tolerance)/period);
        if (count>=limit) { remainder_=0;return limit; }
        const unsigned steps=unsigned(std::max(count,0.0));
        remainder_=total-steps*period;
        return steps;
    }
    // A sampled interval coalesces all elapsed time into one pulse.
    // Period may change between calls. A triggered pulse returns the full
    // duration and restarts the interval, without retaining its overshoot.
    double takePulse(double elapsed,double period) {
        if (!(elapsed>=0 && period>0) || !std::isfinite(elapsed) || !std::isfinite(period))
            throw std::invalid_argument("Invalid sampled interval");
        const auto total=remainder_+elapsed;
        if (!std::isfinite(total)) throw std::overflow_error("Sampled interval overflow");
        if (total<period) { remainder_=total; return 0; }
        remainder_=0;
        return total;
    }
    bool pulse(double frames) { return takePulse(frames,1)!=0; }
    template<class Step>
    void run(double elapsed,double period,double tolerance,Step step) {
        auto count=take(elapsed,period,tolerance);
        while (count--) {
            if (!step()) { remainder_=0; break; }
        }
    }
private:
    double remainder_{};
};

// Split continuous motion at discrete simulation events. The borrowed phase
// is elapsed time within the current period. Stop discards unspent elapsed
// time and preserves phase. Both callbacks see the same simulation instant.
template<class Active,class Move,class Tick>
void advanceTimedMotion(double& phase,double elapsed,double period,double tolerance,Active active,Move move,Tick tick) {
    if (!std::isfinite(elapsed) || elapsed<0 || !std::isfinite(period) || period<=0 ||
        !(phase>=0 && phase<period) || !(tolerance>=0 && tolerance<period))
        throw std::invalid_argument("Invalid timed motion interval");
    while (elapsed>tolerance && active()) {
        const double interval=std::min(elapsed,period-phase);
        if (elapsed-interval==elapsed) throw std::overflow_error("Timed motion makes no progress");
        move(interval);
        elapsed-=interval;
        phase+=interval;
        if (phase>=period-tolerance) {
            phase=0;
            tick();
        }
    }
}

// Repeating sampled phase without replaying intermediate frames. Retains
// fractional time and reduces large elapsed intervals before adding them.
class LoopClock {
public:
    LoopClock(unsigned length,double period,double tolerance)
        : length_(length),period_(period),tolerance_(tolerance) {
        if (!length || !std::isfinite(length*period) || period<=0 ||
            !std::isfinite(tolerance) || tolerance<0 || tolerance>=1)
            throw std::invalid_argument("Invalid looping clock");
    }
    void reset() { phase_=0; }
    bool advance(double seconds) { return advanceScaled(seconds,1); }
    // Period and phase can use ticks at a positive finite rate. Reduce the
    // input in seconds before conversion to retain the host's rounding order.
    // Ignore nonpositive/nonfinite elapsed time. Invalid rates throw.
    bool advanceScaled(double seconds,double ticksPerSecond) {
        if (!(ticksPerSecond>0) || !std::isfinite(ticksPerSecond))
            throw std::invalid_argument("Invalid clock rate");
        if (!std::isfinite(seconds) || seconds<=0) return false;
        const auto before=frame();
        const double cycle=length_*period_;
        const double secondsPerCycle=cycle/ticksPerSecond;
        if (!(secondsPerCycle>0) || !std::isfinite(secondsPerCycle))
            throw std::overflow_error("Unrepresentable clock cycle");
        const double next=phase_+std::fmod(seconds,secondsPerCycle)*ticksPerSecond;
        if (!std::isfinite(next)) throw std::overflow_error("Loop phase overflow");
        phase_=std::fmod(next,cycle);
        return frame()!=before;
    }
    // A one-sided trigger inside the current cycle. Tolerance applies only
    // to the requested frame, never to the wrap. See tests/vortex/timeline.cpp.
    bool reached(unsigned index,double toleranceTicks=0) const {
        if (index>=length_ || !(toleranceTicks>=0 && toleranceTicks<period_))
            throw std::invalid_argument("Invalid loop threshold");
        return phase_+toleranceTicks>=index*period_;
    }
    unsigned frame() const {
        return FrameSequence{length_,Playback::loop}.sample(
            std::uint64_t(std::floor(phase_/period_+tolerance_))).frame;
    }
private:
    unsigned length_;
    double period_,tolerance_,phase_{};
};

// Parallel phase machines with shared sampling. A selection change remaps
// every phase before the next timed transition. Tables are borrowed per call.
template<std::size_t N>
class SampledPhaseBank {
public:
    explicit SampledPhaseBank(unsigned initial) { phases_.fill(initial); }
    template<class Select,class Next>
    void advance(bool changed,Select select,std::uint64_t elapsed,unsigned period,const Next& next) {
        if (changed)
            for (std::size_t i=0;i<N;++i) phases_[i]=select(i).at(phases_[i]);
        if (interval_.advance(elapsed,period))
            for (auto& phase:phases_) phase=next.at(phase);
    }
    unsigned operator[](std::size_t i) const { return phases_.at(i); }
    constexpr std::size_t size() const { return N; }
private:
    std::array<unsigned,N> phases_;
    SampleInterval interval_;
};
// Sampled tracks with modular unsigned countdowns. A subtraction with the high
// bit set fires once and discards overshoot. Policies choose the next delay and
// ordinal, in that order. Publish synchronously in track order.
template<class Value,class Counter=std::uint16_t>
struct FrameTrack {
    unsigned phase{};
    Counter period{},remaining{};
    bool varyPeriod{},varyFrame{};
    std::vector<Value> frames;
};

template<class Tracks,class Counter,class Choose,class Publish>
void advanceFrameTracks(Tracks& tracks,Counter elapsed,Choose choose,Publish publish) {
    for (std::size_t i=0;i<tracks.size();++i) {
        auto& track=tracks[i];
        using Tick=decltype(track.remaining);
        static_assert(std::numeric_limits<Tick>::is_integer && !std::numeric_limits<Tick>::is_signed);
        track.remaining-=elapsed;
        if (track.remaining<=std::numeric_limits<Tick>::max()/2) continue;
        track.remaining=track.varyPeriod ? choose(track.period) : track.period;
        const unsigned length=static_cast<unsigned>(track.frames.size());
        if (!length) throw std::invalid_argument("Empty timed track");
        track.phase=track.varyFrame ? choose(length-1) :
            FrameSequence{length,Playback::loop}.sample(std::uint64_t(track.phase)+1).frame;
        publish(i,track.frames.at(track.phase));
    }
}
}
