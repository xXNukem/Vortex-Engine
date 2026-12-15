#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <stdexcept>
#include <type_traits>

namespace vortex {
// Gate elapsed intervals supplied by the host. An interval is continuous
// only if both endpoints are enabled. suspend() cuts the open interval,
// even when focus is regained within the same input batch.
class ActiveIntervals {
public:
    ActiveIntervals()=default;
    explicit ActiveIntervals(bool active) : active_(active) {}
    void suspend() { active_=false; }
    bool active() const { return active_; }
    bool beginFrame(bool enabled) {
        const bool continuous=active_ && enabled;
        active_=enabled;
        return continuous;
    }
private:
    bool active_{};
};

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
    // Backward time reanchors a fresh period without emitting a frame.
    bool ready(std::uint64_t now,std::uint64_t period) {
        if (!period) throw std::invalid_argument("Zero presentation period");
        if (!active_) return false;
        if (now<previous_) {
            previous_=now;
            first_=false;
            return false;
        }
        if (!first_ && now-previous_<period) return false;
        previous_=now;
        first_=false;
        return true;
    }
    struct Periods { std::uint64_t elapsed,steps; };
    // Alternatively count all boundaries of the absolute host clock. A
    // backwards timestamp reanchors without replaying. Optionally publish
    // a first step on initial activation/resume. Count saturates at UINT64_MAX.
    Periods periods(std::uint64_t now,std::uint64_t period,bool initial=false) {
        if (!period) throw std::invalid_argument("Zero clock period");
        const auto elapsed=sample(now);
        if (!active_) return {};
        auto steps=now/period-(now-elapsed)/period;
        if (first_ && initial && steps<UINT64_MAX) ++steps;
        first_=false;
        return {elapsed,steps};
    }
    std::uint64_t sample(std::uint64_t now) {
        const auto elapsed=active_ && now>=previous_ ? now-previous_ : 0;
        previous_=now;
        return elapsed;
    }
protected:
    std::uint64_t lastSample() const { return previous_; }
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

// Optional rational clock for event-timed simulation. Use absolute host
// nanoseconds with run(), or sample independent durations with ticks().
// Each duration converts at Frequency/Divisor Hz and wraps to the chosen
// unsigned counter width. The fractional phase survives both operations.
// See timeline.cpp and the installed room's paced sequence.
template<class UInt,std::uint32_t Frequency,std::uint32_t Divisor>
class StepClock {
    static_assert(std::is_unsigned_v<UInt> && !std::is_same_v<UInt,bool> && Frequency && Divisor);
public:
    UInt ticks(std::chrono::nanoseconds elapsed) {
        if (elapsed.count()<0) throw std::invalid_argument("Negative step duration");
        return UInt(elapsedTicks(std::uint64_t(elapsed.count()),Frequency,Divisor,fraction_));
    }
    void reset(std::uint64_t now=0) { fraction_=0;rebase(now); }
    // Discard pending whole ticks without disturbing the clock oscillator.
    void rebase(std::uint64_t now) { previous_=now;pending_=0; }
    std::uint64_t pending() const { return pending_; }
    // Fraction of one oscillator tick [0,1), excluding pending whole ticks.
    // Read on the clock owner thread after run(). Does not consume time.
    // See tests/vortex/timeline.cpp.
    double tickFraction() const { return double(fraction_)/(1000000000.0*Divisor); }

    // Consume forward time only. Convert at most sliceNs before checking
    // policy again. Select returns the next step size in ticks, or zero to
    // wait for an external event. Update consumes one step and returns
    // whether to continue. Callbacks are synchronous and must not re-enter.
    // On either stop return false, retaining the unused ticks and host
    // interval for the next forward sample. A short final step stays queued.
    // Exceptions propagate. A step is charged before invoking update.
    template<class Select,class Update>
    bool run(std::uint64_t now,std::uint64_t sliceNs,Select select,Update update) {
        if (!sliceNs) throw std::invalid_argument("Zero time slice");
        while (now>previous_) {
            const auto delta=std::min(now-previous_,sliceNs);
            auto phase=fraction_;
            const UInt count=UInt(elapsedTicks(delta,Frequency,Divisor,phase));
            if (count>UINT64_MAX-pending_) throw std::overflow_error("Pending tick overflow");
            fraction_=phase;
            previous_+=delta;
            pending_+=count;
            while (pending_) {
                const auto step=select();
                static_assert(std::is_integral_v<decltype(step)>);
                if constexpr (std::is_signed_v<decltype(step)>)
                    if (step<0) throw std::invalid_argument("Negative simulation step");
                if (!step) return false;
                if (pending_<std::uint64_t(step)) break;
                pending_-=std::uint64_t(step);
                if (!update(step)) return false;
            }
        }
        return true;
    }
private:
    std::uint64_t previous_{},pending_{},fraction_{};
};

// Single-threaded countdown in caller ticks. At the exact endpoint a
// strict timer stays armed until the first subsequent positive interval.
// advance() emits expiry once. overrun() continues counting ticks beyond
// zero (saturating), for trailing effects and delayed restarts. Restarting
// drops overshoot. An atZero timer started at zero is already expired.
enum class Expiry { atZero,belowZero };
class Countdown {
public:
    explicit Countdown(std::uint64_t duration=0,Expiry edge=Expiry::atZero) : edge_(edge) { restart(duration); }
    void restart(std::uint64_t duration) {
        remaining_=duration;
        overrun_=0;
        expired_=!remaining_ && edge_==Expiry::atZero;
    }
    std::uint64_t remaining() const { return remaining_; }
    std::uint64_t overrun() const { return overrun_; }
    bool expired() const { return expired_; }
    bool advance(std::uint64_t ticks) {
        const auto consumed=std::min(ticks,remaining_);
        remaining_-=consumed;
        overrun_+=std::min(ticks-consumed,UINT64_MAX-overrun_);
        if (expired_ || remaining_ || (!overrun_ && edge_==Expiry::belowZero)) return false;
        expired_=true;
        return true;
    }
private:
    Expiry edge_;
    bool expired_{};
    std::uint64_t remaining_{},overrun_{};
};

// Decrement consecutive unsigned digits, high to low, by ticks of the
// least significant digit. E.g. {60,100} for minutes, seconds, hundredths.
// Each radix belongs to the digit immediately after its higher neighbour.
// Borrow only as needed, preserving authored digits above their radix until
// their first borrow. Clamp the whole range to zero on underflow. Invalid
// offsets or radices throw before writing. No storage is retained.
template<class UInt,std::size_t N>
void countdownDigits(std::array<UInt,N>& digits,std::size_t first,
                     std::initializer_list<std::uint64_t> radices,std::uint64_t elapsed) {
    static_assert(std::is_unsigned_v<UInt> && !std::is_same_v<UInt,bool>);
    if (first>=N || radices.size()>=N-first) throw std::out_of_range("Countdown digit range");
    for (auto radix:radices)
        if (!radix || radix-1>std::numeric_limits<UInt>::max()) throw std::invalid_argument("Digit radix");
    auto i=first+radices.size();
    for (auto it=radices.end();i>first;--i) {
        const auto radix=*--it;
        if (elapsed<=digits[i]) {digits[i]=UInt(digits[i]-elapsed);return;}
        const auto rest=elapsed-digits[i]-1;
        digits[i]=UInt(radix-1-rest%radix);
        elapsed=1+rest/radix;
    }
    if (elapsed>digits[first]) std::fill_n(digits.data()+first,radices.size()+1,UInt{});
    else digits[first]=UInt(digits[first]-elapsed);
}

// Unsigned hardware-style counter at Frequency/Divisor ticks per second.
// Inhibition gates additions but preserves oscillator phase. Each transition
// accounts for elapsed nanoseconds under the old gate. reset writes Initial
// without changing time or phase. Repeated and backwards timestamps accrue
// nothing and retain the high-water timestamp. Serialize all access.
// See opening_system.cpp for wrap, pause, reset and resumption.
template<class UInt,std::uint32_t Frequency,std::uint32_t Divisor,UInt Initial=0>
class GatedCounter {
    static_assert(std::is_unsigned_v<UInt> && !std::is_same_v<UInt,bool> && Frequency && Divisor);
public:
    using Clock=std::chrono::steady_clock;
    using Time=std::chrono::time_point<Clock,std::chrono::nanoseconds>;
    explicit GatedCounter(Time now=Clock::now()) : previous_(now) {}
    void advance(Time now=Clock::now()) {
        if (now<=previous_) return;
        const auto ns=std::uint64_t(now.time_since_epoch().count())-
                      std::uint64_t(previous_.time_since_epoch().count());
        const auto ticks=elapsedTicks(ns,Frequency,Divisor,fraction_);
        previous_=now;
        if (intervals_.active()) value_=UInt(value_+ticks);
    }
    void inhibit(bool inhibited,Time now=Clock::now()) {
        advance(now);
        intervals_.beginFrame(!inhibited);
    }
    bool active() const { return intervals_.active(); }
    UInt value() const { return value_; }
    void reset() { value_=Initial; }
    // Drop inactive and first-resumed intervals without losing the sub-tick
    // phase. A true result denotes a continuously active interval.
    bool beginFrame(bool active,Time now=Clock::now()) {
        advance(now);
        const bool continuous=intervals_.beginFrame(active);
        if (!continuous) reset();
        return continuous;
    }
private:
    Time previous_;
    std::uint64_t fraction_{};
    UInt value_=Initial;
    ActiveIntervals intervals_{true};
};
}
