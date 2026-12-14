#include "vortex/audio/fm.h"

#include "vortex/audio/mixer.h"
#include "vortex/core/rational_time.h"

#include <ymfm_opl.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <stdexcept>

namespace vortex::audio {
struct FmSynth::State {
    struct Write {
        std::uint8_t reg;
        std::uint8_t value;
    };

    explicit State(FmConfig settings) : config(settings) {
        if (!config.divisor || config.divisor > std::numeric_limits<unsigned>::max() / sampleRate ||
            config.numerator > config.divisor * sampleRate || config.pcmRate > sampleRate ||
            !std::isfinite(config.fmGain) || !std::isfinite(config.pcmGain))
            throw std::invalid_argument("Invalid FM rate or gain");
        chip.reset();
    }

    const FmConfig config;
    ymfm::ymfm_interface host;
    ymfm::ym3812 chip{host};
    std::array<Write, capacity> queue{};
    std::size_t head{}, count{};
    std::int64_t delay{};
    unsigned phase{}, pcmPhase{};
    float previous{}, current{};
    bool fetch{true};

    float generate() noexcept {
        // One frame equals one million units. Carry sub-frame error across
        // consecutive writes, even when a burst spans several render calls.
        while (count && delay <= 0) {
            const auto command = queue[head];
            head = (head + 1) % capacity;
            --count;
            chip.write_address(command.reg);
            chip.write_data(command.value);
            delay += std::int64_t(config.writeSpacingUs) * sampleRate;
        }
        if (delay > 0) delay -= 1000000;
        if (!count && delay < 0) delay = 0;
        ymfm::ym3812::output_data sample;
        chip.generate(&sample);
        return (sample.data[0] / 32768.f) * config.fmGain;
    }

    float convert(void* context, Pcm pcm) noexcept {
        if (!config.pcmRate || !pcm) return 0.f;
        if (config.pcmRate == sampleRate) return pcm(context) * config.pcmGain;
        if (fetch) {
            previous = current;
            current = pcm(context);
        }
        const float value = previous + (current - previous) * (float(pcmPhase) / sampleRate);
        fetch = advanceFraction(pcmPhase, config.pcmRate, sampleRate);
        return value * config.pcmGain;
    }
};

FmSynth::FmSynth(FmConfig config) : state_(std::make_unique<State>(config)) {}
FmSynth::~FmSynth() = default;

void FmSynth::reset() {
    state_ = std::make_unique<State>(state_->config);
}

bool FmSynth::write(std::uint8_t reg, std::uint8_t value) noexcept {
    auto& state = *state_;
    if (state.count == capacity) return false;
    state.queue[(state.head + state.count) % capacity] = {reg, value};
    ++state.count;
    return true;
}

void FmSynth::render(float* output, std::size_t frames, void* context, Tick tick, Pcm pcm) noexcept {
    auto& state = *state_;
    const unsigned period = sampleRate * state.config.divisor;
    for (std::size_t i = 0; i < frames; ++i) {
        const float digital = state.convert(context, pcm);
        output[i] = state.generate();
        addSaturated(output + i, &digital, 1);
        if (state.config.numerator == period ||
            advanceFraction(state.phase, state.config.numerator, period)) {
            if (tick) tick(context);
        }
    }
}
}
