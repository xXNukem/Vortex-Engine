#pragma once
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace vortex {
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
