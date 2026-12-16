#include <vortex/audio/sn76489.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iostream>
#include <iterator>

namespace {
bool check(unsigned mode) {
    vortex::audio::Sn76489Noise noise;
    if (!noise.write(static_cast<std::uint8_t>(0xe0 + mode)) || !noise.write(0xf0)) return false;
    std::array<float, 80 * 16> samples{};
    auto split = noise;
    noise.render(samples.data(), samples.size());
    const unsigned period = 4u << (mode & 3);
    constexpr unsigned white[]{14, 27, 30, 40, 46, 53, 56, 59, 62, 66, 78, 79};
    for (unsigned i = 0; i < period * 80; ++i) {
        const auto step = i / period;
        const bool high = mode < 4 ? step % 16 == 14 : std::count(std::begin(white), std::end(white), step);
        if (samples[i] != (high ? 1.f : -1.f)) return false;
    }
    std::array<float, 80 * 16> chunks{};
    split.render(chunks.data(), 71);
    for (auto invalid : {0, 0x7f, 0x9f, 0xe3, 0xe7, 0xe8})
        if (split.write(static_cast<std::uint8_t>(invalid))) return false;
    split.render(chunks.data() + 71, chunks.size() - 71);
    if (chunks != samples) return false;

    for (unsigned level = 0; level < 16; ++level) {
        if (!noise.write(static_cast<std::uint8_t>(0xf0 + level))) return false;
        noise.render(samples.data(), samples.size());
        const auto expected = level == 15 ? 0. : std::pow(10., -double(level) / 10.);
        for (auto sample : samples)
            if (std::abs(std::abs(sample) - expected) > 1e-6) return false;
    }
    noise.reset();
    noise.render(samples.data(), samples.size());
    return std::all_of(samples.begin(), samples.end(), [](float v) { return !v; });
}
} // namespace

int main() {
    static_assert(vortex::audio::Sn76489Noise::sampleRate(3579545) == 27965);
    for (unsigned mode : {0u, 1u, 2u, 4u, 5u, 6u}) {
        if (!check(mode)) {
            std::cerr << "Noise mismatch for mode " << mode << '\n';
            return 1;
        }
    }
}
