#include <vortex/audio/opn2.h>

#include <algorithm>
#include <array>
#include <cstdint>

namespace {
void tone(vortex::audio::Opn2& synth, unsigned bank) {
    for (unsigned op = 0; op < 16; op += 4) {
        synth.write(bank, std::uint8_t(0x30 + op), 1);
        synth.write(bank, std::uint8_t(0x40 + op), 16);
        synth.write(bank, std::uint8_t(0x50 + op), 31);
    }
    synth.write(bank, 0xb0, 7);
    synth.write(bank, 0xb4, 0xc0);
    synth.write(bank, 0xa4, 0x22);
    synth.write(bank, 0xa0, 0x80);
    synth.write(0, 0x28, bank ? 0xf4 : 0xf0);
}
}

int main() {
    vortex::audio::Opn2 synth;
    if (synth.sampleRate(7200000) != 50000 || synth.write(2, 0, 0)) return 1;
    std::array<float, 4096> quiet{}, first{}, second{};
    synth.render(quiet.data(), quiet.size());
    if (std::adjacent_find(quiet.begin(), quiet.end(), [](float a, float b) { return a != b; })
        != quiet.end()) return 2;
    synth.reset();
    tone(synth, 0);
    synth.render(first.data(), first.size());
    const auto range = std::minmax_element(first.begin(), first.end());
    if (*range.second - *range.first < 0.02f) return 3;
    synth.reset();
    tone(synth, 1);
    synth.render(second.data(), 71);
    synth.render(second.data() + 71, second.size() - 71);
    return first == second ? 0 : 4;
}
