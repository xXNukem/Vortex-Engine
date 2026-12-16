#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>

namespace vortex::audio {
// Optional YM2612 register synthesis using the Audio library's ymfm provider.
// Serialize calls. No bus, timers, event clock or status reads are simulated.
// Tests: tests/vortex/opn2.cpp, also usable as an installed C++17 client.
class Opn2 {
public:
    Opn2();
    ~Opn2();
    // Fresh register and oscillator state. Preserves prior state on allocation failure.
    void reset();
    // Source frames per second for a chip clock in Hz, truncated down.
    unsigned sampleRate(unsigned clockHz) const noexcept;
    // Immediate register pair on bank 0 or 1. Reject other banks without mutation.
    bool write(unsigned bank, std::uint8_t reg, std::uint8_t value) noexcept;
    // Borrow frames writable samples. Average stereo to normalized mono, preserving
    // the modeled analog offset. Neither writing nor rendering allocates.
    void render(float* samples, std::size_t frames) noexcept;

private:
    struct State;
    std::unique_ptr<State> state_;
};
}
