#pragma once

#include <cstddef>
#include <cstdint>

namespace vortex::audio {
// Fixed-rate noise channel of the integrated 16-bit SN76489 variant.
// Serialize all access to this value. No device, heap storage or event clock.
// Reference cases and installed client in tests/vortex/sn76489.cpp.
class Sn76489Noise {
public:
    // PCM source frames/s for a positive input clock in Hz, rounded down.
    // 128 clocks per frame retain every fixed-rate noise transition.
    static constexpr unsigned sampleRate(unsigned clockHz) noexcept { return clockHz / 128; }

    // Reset the divider, shift register and controls to muted periodic noise.
    void reset() noexcept { *this = Sn76489Noise{}; }

    // Accept immediate latch bytes E0..E2, E4..E6 (periodic or white noise)
    // and F0..FF (-2 dB per step, FF mutes). Noise control reseeds the
    // register. Reject other bytes, including tone-clocked noise, unchanged.
    bool write(std::uint8_t value) noexcept;

    // Overwrite frames borrowed mono floats with centered output in [-1,1].
    // Pass valid writable storage for all frames. No allocation or clipping.
    void render(float* samples, std::size_t frames) noexcept;

private:
    std::uint16_t bits_ = 0x8000;
    unsigned halfPeriod_ = 2;
    unsigned remaining_{};
    bool rising_ = true;
    bool white_{};
    float gain_{};
};
} // namespace vortex::audio
