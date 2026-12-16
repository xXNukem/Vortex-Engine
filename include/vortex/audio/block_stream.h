#pragma once

#include "vortex/core/rational_time.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <stdexcept>

namespace vortex::audio {
// Adapt fixed blocks of mono PCM to arbitrary callback lengths. The next
// slot retains its previous samples if refill returns false without writing.
// A nonzero quantizer floors new samples to 1/steps before gain is applied.
// Caller serializes access and supplies writable frames and a synchronous
// refill(float*, size_t). No allocation. See vortex_block_stream.
template<std::size_t Frames, std::size_t Slots>
class BlockStream {
    static_assert(Frames && Slots);
public:
    void clear(bool rewind = true) {
        blocks_ = {};
        cursor_ = Frames;
        if (rewind) slot_ = 0;
    }

    template<class Refill>
    void render(float* output, std::size_t count, float gain, unsigned steps, Refill refill) {
        while (count) {
            if (cursor_ == Frames) {
                slot_ = (slot_ + 1) % Slots;
                auto& block = blocks_[slot_];
                if (refill(block.data(), Frames) && steps) {
                    const float scale = static_cast<float>(steps);
                    for (auto& sample : block) sample = std::floor(sample * scale) / scale;
                }
                cursor_ = 0;
            }
            const auto size = std::min(count, Frames - cursor_);
            const auto* first = blocks_[slot_].data() + cursor_;
            if (gain == 1.f) output = std::copy_n(first, size, output);
            else output = std::transform(first, first + size, output, [gain](float x) { return x * gain; });
            count -= size;
            cursor_ += size;
        }
    }

private:
    std::array<std::array<float, Frames>, Slots> blocks_{};
    std::size_t cursor_ = Frames, slot_{};
};

// Run a mono producer up to each fractional tick, then notify the host.
// Supply phase and rate() in [0,period). Zero rate freezes events while
// synthesis continues. Keep phase between calls. All callbacks are borrowed,
// synchronous and serialized. Invalid clock inputs throw before that batch.
// See vortex_block_stream for phase changes and split callbacks.
template<class Rate, class Produce, class Tick>
void renderTimed(float* output, std::size_t count, unsigned& phase, unsigned period,
                 Rate rate, Produce produce, Tick tick) {
    while (count) {
        const unsigned increment = rate();
        if (increment >= period || phase >= period) throw std::invalid_argument("Invalid sample clock");
        if (!increment) {
            produce(output, count);
            return;
        }
        const auto until = 1 + (period - phase - 1) / increment;
        const auto n = std::min<std::size_t>(until, count);
        produce(output, n);
        output += n;
        count -= n;
        phase += static_cast<unsigned>(n - 1) * increment;
        if (advanceFraction(phase, increment, period)) tick();
    }
}
} // namespace vortex::audio
