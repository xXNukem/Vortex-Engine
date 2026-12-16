#include <vortex/audio/block_stream.h>

#include "test_check.h"

#include <algorithm>
#include <array>
#include <cstddef>

int main() {
    using vortex_test::check;
    vortex::audio::BlockStream<2, 2> stream;
    std::array<float, 6> output{};
    unsigned call = 0;
    const auto fill = [&](float* data, std::size_t size) {
        if (++call == 3) return false;
        std::fill_n(data, size, call == 1 ? -.3f : .7f);
        return true;
    };
    stream.render(output.data(), 1, 1, 4, fill);
    stream.render(output.data() + 1, 5, .5f, 4, fill);
    check(output == std::array<float, 6>{-.5f, -.25f, .25f, .25f, -.25f, -.25f}, "block retention");
    stream.clear(false);
    stream.render(output.data(), 2, 1, 0, [](float*, std::size_t) { return false; });
    check(!output[0] && !output[1], "clear");
    const auto play = [&](std::size_t split) {
        unsigned phase = 0, ticks = 0;
        const auto run = [&](float* data, std::size_t count) {
            vortex::audio::renderTimed(data, count, phase, 5, [&] { return ticks == 0 ? 2 : ticks == 1 ? 3 : 0; },
                [&](float* samples, std::size_t n) { std::fill_n(samples, n, float(ticks)); }, [&] { ++ticks; });
        };
        run(output.data(), split);
        run(output.data() + split, output.size() - split);
        check(output == std::array<float, 6>{0, 0, 0, 1, 1, 2} && ticks == 2 && phase == 2, "phase");
    };
    for (std::size_t i = 0; i <= output.size(); ++i) play(i);
    unsigned phase = 0;
    vortex_test::reject([&] {
        vortex::audio::renderTimed(output.data(), 1, phase, 0, [] { return 1u; },
                                   [](float*, std::size_t) {}, [] {});
    });
}
