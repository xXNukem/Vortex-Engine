#include "vortex/audio/opn2.h"

#include <ymfm_opn.h>

#include <cstddef>
#include <cstdint>
#include <memory>

namespace vortex::audio {
struct Opn2::State {
    ymfm::ymfm_interface host;
    ymfm::ym2612 chip{host};
    State() { chip.reset(); }
};

Opn2::Opn2() : state_(std::make_unique<State>()) {}
Opn2::~Opn2() = default;
void Opn2::reset() { state_ = std::make_unique<State>(); }

unsigned Opn2::sampleRate(unsigned clockHz) const noexcept {
    return state_->chip.sample_rate(clockHz);
}

bool Opn2::write(unsigned bank, std::uint8_t reg, std::uint8_t value) noexcept {
    if (bank > 1) return false;
    state_->chip.write(bank * 2, reg);
    state_->chip.write(bank * 2 + 1, value);
    return true;
}

void Opn2::render(float* samples, std::size_t frames) noexcept {
    for (std::size_t i = 0; i < frames; ++i) {
        ymfm::ym2612::output_data output;
        state_->chip.generate(&output);
        samples[i] = (output.data[0] + output.data[1]) / 65536.f;
    }
}
}
