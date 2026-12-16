#include <vortex/core/graphics/indexed_patches.h>

#include "test_check.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>

int main() {
    using vortex_test::check;
    struct Tile { std::array<std::uint8_t, 4> indices; };
    using Edits = vortex::IndexedPatches<Tile, unsigned>;
    const Edits::Slots base{Tile{{1, 2, 3, 4}}, Tile{{5, 6, 7, 8}}, std::nullopt};
    Edits state;
    const auto patch = [](unsigned id) {
        return vortex::IndexedPatch{1u - (id % 2), id, {0, 0, 1, 2}, {0, 0, 1, 2}};
    };
    unsigned calls = 0;
    const auto publish = [&](const auto& slots, std::optional<std::size_t> changed) {
        ++calls;
        check(!slots[2] && (calls == 1 ? changed == 0 : !changed), "wrong upload range");
    };
    check(state.update(base, 2, 2, {0}, patch, publish) && state.edited()[0]->indices[2] == 7, "edit");
    check(state.update(base, 2, 2, {0}, patch, publish) && calls == 1, "cache");
    check(state.update(base, 2, 2, {0, 0}, patch, publish) && calls == 1, "identical pixels");
    vortex_test::reject([&] { state.update(base, 2, 2, {2}, patch, publish); });
    vortex_test::reject<std::runtime_error>([&] {
        state.update(base, 2, 2, {0, 1}, patch, [](const auto&, auto) { throw std::runtime_error("upload"); });
    });
    check(state.edited()[1]->indices[2] == 7, "failed publication committed");
    state.update(base, 2, 2, {0, 1}, patch, [](const auto& slots, auto changed) {
        check(changed == 1 && slots[1]->indices[2] == 3, "base alias");
    });
    check(!state.update(base, 2, 2, {}, patch, publish) && state.edited().empty(), "restore original");
}
