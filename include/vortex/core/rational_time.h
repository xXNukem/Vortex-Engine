#pragma once
#include <algorithm>
#include <cstdint>
#include <type_traits>
#include <limits>
#include <stdexcept>

namespace vortex {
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
