#include "vortex/audio/sn76489.h"

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace vortex::audio {
bool Sn76489Noise::write(std::uint8_t value) noexcept {
    if (value >= 0xf0) {
        const unsigned level = value & 15;
        gain_ = level == 15 ? 0.f : std::pow(10.f, -0.1f * static_cast<float>(level));
        return true;
    }
    const unsigned rate = value & 3;
    if ((value & 0xf8) != 0xe0 || rate == 3) return false;
    white_ = (value & 4) != 0;
    halfPeriod_ = 2u << rate;
    bits_ = 0x8000;
    return true;
}

void Sn76489Noise::render(float* samples, std::size_t frames) noexcept {
    for (std::size_t i = 0; i < frames; ++i) {
        if (!remaining_) {
            remaining_ = halfPeriod_;
            if (rising_) {
                const unsigned feedback = white_ ? (bits_ ^ (bits_ >> 3)) & 1u : bits_ & 1u;
                bits_ = static_cast<std::uint16_t>((bits_ >> 1) | (feedback << 15));
            }
            rising_ = !rising_;
        }
        --remaining_;
        samples[i] = bits_ & 1 ? gain_ : -gain_;
    }
}
} // namespace vortex::audio
