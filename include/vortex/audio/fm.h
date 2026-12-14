#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>

namespace vortex::audio {
// Available when Vortex::Audio defines VORTEX_HAS_FM. The caller serializes all
// operations. No allocation during write/render. See tests/vortex/fm.cpp.
struct FmConfig {
    // Optional clock in Hz, numerator / divisor, at most one tick per frame.
    unsigned numerator{};
    unsigned divisor{1};
    unsigned writeSpacingUs{}; // Minimum bus interval in microseconds, rounded on the sample timeline.
    unsigned pcmRate{};        // 0 disables the optional mono input, otherwise 1..sampleRate.
    float fmGain{1.f};
    float pcmGain{1.f};
};

class FmSynth {
public:
    static constexpr unsigned sampleRate = 49716; // YM3812, 3.579545 MHz / 72
    static constexpr std::size_t capacity = 256;
    using Tick = void (*)(void*) noexcept;
    using Pcm = float (*)(void*) noexcept;

    // Throws invalid_argument for invalid rates or non-finite gains.
    explicit FmSynth(FmConfig config = {});
    ~FmSynth();
    // Reconstruct on the control thread. Drops pending writes and converter
    // history and restarts the clock. Allocation failure preserves the old state.
    void reset();
    // Enqueue one register/value pair in order. False if full, without mutation.
    // The first write on an idle bus applies before the next generated sample.
    bool write(std::uint8_t reg, std::uint8_t value) noexcept;
    // Fill frames mono floats at sampleRate. Borrow all arguments only during
    // this call. tick may enqueue writes, but must not reset or render. pcm
    // supplies one normalized sample on demand at pcmRate (one source frame
    // of interpolation latency). Missing callbacks mean no events or silence.
    void render(float* output, std::size_t frames, void* context = nullptr,
                Tick tick = nullptr, Pcm pcm = nullptr) noexcept;

private:
    struct State;
    std::unique_ptr<State> state_;
};
}
