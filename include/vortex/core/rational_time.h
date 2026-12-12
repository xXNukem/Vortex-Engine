#pragma once
#include <algorithm>
#include <cstdint>
#include <type_traits>
#include <limits>
#include <stdexcept>

namespace vortex {
// Host monotonic timestamp in caller units. Losing or gaining focus anchors
// the clock at that event. A backwards timestamp starts a new interval.
class ActiveClock {
public:
    ActiveClock(bool active,std::uint64_t now) : active_(active),previous_(now) {}
    void focus(bool active,std::uint64_t now) {
        if (active!=active_) { active_=active;previous_=now;first_=true; }
    }
    bool active() const { return active_; }
    // Sample one presentation deadline in monotonic native ticks. Select this
    // mode instead of elapsed-time sample(). The first active frame is due
    // immediately, including after resume. Delayed calls emit a single frame.
    bool ready(std::uint64_t now,std::uint64_t period) {
        if (!period) throw std::invalid_argument("Zero presentation period");
        if (!active_ || now<previous_ || (!first_ && now-previous_<period)) return false;
        previous_=now;
        first_=false;
        return true;
    }
    std::uint64_t sample(std::uint64_t now) {
        const auto elapsed=active_ && now>=previous_ ? now-previous_ : 0;
        previous_=now;
        return elapsed;
    }
private:
    bool active_,first_=true;
    std::uint64_t previous_;
};

// Sample a caller-owned unsigned tick counter at a nonzero interval. On a
// trigger discard overshoot. The caller chooses when and how ticks accumulate,
// including the width of wrapping hardware counters. See subsystem_contracts.
template<class UInt>
bool consumeSampleInterval(UInt& ticks,std::uint64_t interval) {
    static_assert(std::is_unsigned_v<UInt>);
    if (!interval) throw std::invalid_argument("Zero sample interval");
    if (ticks<interval) return false;
    ticks=0;
    return true;
}

// Gate sampled animations at a caller-defined interval in ticks. Each sample
// can trigger once. On a trigger discard overshoot and restart from this sample.
class SampleInterval {
public:
    bool advance(std::uint64_t elapsed, std::uint64_t interval) {
        auto accumulated=age_+std::min(elapsed,UINT64_MAX-age_);
        const bool triggered=consumeSampleInterval(accumulated,interval);
        age_=accumulated;
        return triggered;
    }
private:
    std::uint64_t age_{};
};

// Accumulate one fractional sample without losing its remainder. Both phase
// and increment must be smaller than period, so at most one event is due.
inline bool advanceFraction(unsigned& phase,unsigned increment,unsigned period) {
    if (phase>=period || increment>=period) throw std::invalid_argument("Invalid fractional sample");
    if (phase>=period-increment) { phase-=period-increment; return true; }
    phase+=increment;
    return false;
}

// Keep remainder (initially zero) with the same rate between calls.
// An unrepresentable result leaves the caller's phase unchanged.
inline std::uint64_t elapsedTicks(std::uint64_t ns, std::uint32_t frequency,
                                  std::uint32_t divisor, std::uint64_t& remainder) {
    constexpr std::uint64_t billion = 1000000000;
    const auto period = billion * divisor;
    if (remainder >= period) throw std::invalid_argument("Invalid clock phase or divisor");
    const auto seconds = ns / billion;
    const auto cycles = (seconds % divisor) * frequency;
    const auto fraction = (cycles % divisor)*billion + (ns % billion)*frequency + remainder;
    const auto extra = cycles/divisor + fraction/period;
    const auto whole = seconds/divisor;
    if (frequency && whole > (std::numeric_limits<std::uint64_t>::max()-extra)/frequency)
        throw std::overflow_error("Tick count exceeds uint64");
    remainder = fraction % period;
    return whole*frequency + extra;
}
}
