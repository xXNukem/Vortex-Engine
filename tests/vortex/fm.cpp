#include "test_check.h"

#include <vortex/audio/fm.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace {
using vortex::audio::FmSynth;
using vortex_test::check;
using vortex_test::reject;

struct Source {
    FmSynth& synth;
    unsigned ticks{}, samples{};
    bool accepted{true};

    static void clock(void* context) noexcept {
        auto& self = *static_cast<Source*>(context);
        if (++self.ticks % 25 == 0)
            self.accepted &= self.synth.write(0xb0, self.ticks % 50 ? 0x11 : 0x31);
    }

    static float pcm(void* context) noexcept {
        auto& self = *static_cast<Source*>(context);
        return (self.samples++ % 2) ? -.25f : .25f;
    }
};

void note(FmSynth& synth) {
    for (unsigned offset : {0u, 3u}) {
        check(synth.write(0x20 + offset, 0x21) && synth.write(0x40 + offset, 0x08) &&
              synth.write(0x60 + offset, 0xf0) && synth.write(0x80 + offset, 0x05), "program");
    }
    check(synth.write(0xa0, 0x98) && synth.write(0xb0, 0x31), "attack");
}

void timing() {
    constexpr unsigned rate = FmSynth::sampleRate;
    FmSynth synth({60000,1001,40,11025});
    const auto run = [&](std::size_t chunk) {
        Source source{synth};
        note(synth);
        std::vector<float> signal(rate * 5 + 13);
        for (std::size_t start = 0; start < signal.size(); start += chunk) {
            synth.render(signal.data() + start, std::min(chunk, signal.size() - start),
                         &source, Source::clock, Source::pcm);
        }
        check(source.accepted && source.ticks == signal.size() * 60000ULL / (1001 * rate), "clock");
        check(source.samples == (signal.size() * 11025ULL + rate - 1) / rate, "source rate");
        check(std::all_of(signal.begin(), signal.end(), [](float v) { return std::abs(v) <= 1.f; }), "gain");
        return signal;
    };
    const auto whole = run(rate * 6);
    synth.reset();
    check(run(137) == whole, "reset or chunk dependence");

    FmSynth spaced({0,1,1000});
    note(spaced);
    std::array<float, 1024> sound{};
    spaced.render(sound.data(), sound.size());
    const auto onset = std::find_if(sound.begin(), sound.end(), [](float v) { return v != 0.f; });
    check(onset >= sound.begin() + 448 && onset < sound.begin() + 460, "bus timing or silent FM");
    spaced.reset();
    spaced.render(sound.data(), sound.size());
    check(std::all_of(sound.begin(), sound.end(), [](float v) { return v == 0.f; }), "reset left sound");
}
}

int main() {
    reject([] { FmSynth synth({1,0}); });
    reject([] { FmSynth synth({1,std::numeric_limits<unsigned>::max()}); });
    reject([] { FmSynth synth({FmSynth::sampleRate + 1}); });
    reject([] { FmSynth synth({0,1,0,FmSynth::sampleRate + 1}); });
    FmSynth synth({0,1,0,FmSynth::sampleRate / 2});
    for (std::size_t i = 0; i < FmSynth::capacity; ++i) check(synth.write(1,0), "capacity");
    check(!synth.write(1,0), "overflow");
    Source source{synth};
    std::array<float,5> samples{};
    synth.render(samples.data(), samples.size(), &source, nullptr, Source::pcm);
    check(synth.write(1,0), "drain");
    check(samples == std::array<float,5>{0,.125f,.25f,0,-.25f}, "linear conversion");
    timing();
}
