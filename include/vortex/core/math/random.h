#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

// Deterministic effect and animation sources. No global stream. The caller
// serializes writes to each seed and chooses the order of samples. See
// tests/vortex/indexed_runs.cpp and the installed room.
namespace vortex::math {
constexpr std::uint32_t hash32(std::uint32_t value) {
    value^=value>>16;
    value*=0x7feb352du;
    value^=value>>15;
    value*=0x846ca68bu;
    return value^(value>>16);
}

// Return and store the next 32-bit sample. Replace the absorbing all-zero
// state before sampling, as in the particle and surface effect generators.
constexpr std::uint32_t xorShift32(std::uint32_t& state) {
    if (!state) state=0x9e3779b9u;
    state^=state<<13;
    state^=state>>17;
    state^=state<<5;
    return state;
}
constexpr double random01(std::uint32_t& state) {
    return (xorShift32(state)>>8)*(1.0/16777216.0);
}
constexpr std::uint32_t lcg32(std::uint32_t& state) {
    return state=state*1664525u+1013904223u;
}

// Cyclic authored byte stream. Own the copied table and preserve the
// unmodified seed until the first read. Advance before sampling.
template<std::size_t N>
class ByteCycle {
    static_assert(N>0 && N<=UINT32_MAX);
public:
    constexpr ByteCycle(const std::array<std::uint8_t,N>& table,std::uint32_t seed)
        : table_(table),index_(seed) {}
    constexpr std::uint32_t position() const { return index_; }
    constexpr std::uint8_t next() {
        index_=std::uint32_t((std::uint64_t(index_)+1)%N);
        return table_[index_];
    }
private:
    std::array<std::uint8_t,N> table_;
    std::uint32_t index_;
};
}
