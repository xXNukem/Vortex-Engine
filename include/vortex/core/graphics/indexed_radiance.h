#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstddef>

namespace vortex {
// Optional, borrowed receiver sampler. Grid coordinates are zero-based. For
// planes and actors u,v increase with world X,Y inside the cell. For walls
// and bands they follow the displayed material (top left origin), with the
// grid face in id. Panels use their placement ordinal as id. Return 0xRRGGBB
// incident gain. Must support concurrent reads through frame preparation and
// composition. See docs/lighting.md and light_field.
enum class Receiver { Floor, Ceiling, Wall, Band, Actor, Panel };
// Source rows 0, 32 and 63, independent of billboard yaw. Optional
// row-major byte mask selects untranslated, self-emitting texels.
struct IndexedBillboardLight {
    std::uint32_t top{}, middle{}, bottom{};
    const std::uint8_t* emission{};
};
struct IndexedRadiance {
    const void* context{};
    std::uint32_t (*read)(const void*, Receiver, int, int, unsigned, double, double){};
    IndexedBillboardLight (*billboard)(const void*, double, double, std::size_t){};
    bool (*emitting)(const void*, Receiver, int, int, unsigned){};
    // Optional subdivisions per axis in plane cells containing interior
    // blockers. Zero or one preserves continuous scanline interpolation.
    unsigned (*subdivisions)(const void*, int, int){};
    // Exposure response for a whole frame. 128 is unit reflectance. Zero
    // darkens a texel fully. The default retains additive legacy gains.
    bool exposure{};
    static constexpr std::uint32_t modulation = 0x02000000u;
    static constexpr std::uint32_t unit = modulation | 0x808080u;
    std::uint32_t encode(std::uint32_t rgb) const {
        return (rgb & 0xffffffu) | (exposure ? modulation : 0u);
    }
    bool emits(Receiver kind, int x, int y, unsigned id) const {
        return read && (!emitting || emitting(context, kind, x, y, id));
    }
    std::uint32_t operator()(Receiver kind, int x, int y, unsigned id, double u, double v) const {
        return read ? encode(read(context, kind, x, y, id, u, v)) : 0;
    }
};

// Endpoints at the first and last covered sample. Integer interpolation
// matches the prepared GPU passes. Zero endpoints preserve the source.
struct SpanLight {
    std::uint32_t first{}, last{};
    // The prepared indexed atlas carries an optional self-emission index
    // in the green channel. The high bit is outside the RGB interpolant.
    static constexpr std::uint32_t emission = 0x01000000u;
    void enableEmission() {
        first |= emission;
        last |= emission;
    }
    bool emits() const { return (first & emission) != 0; }

    bool modulates() const { return first & IndexedRadiance::modulation; }
    std::uint32_t sample(unsigned offset, unsigned length) const {
        if (first == last || !offset || length <= 1) return first;
        const unsigned t = length <= 0x1000000u ? offset * 256 / (length - 1)
                                                : unsigned(std::uint64_t(offset) * 256 / (length - 1));
        // Two independent 16-bit lanes. Each weighted sum is at most 255*256.
        const auto rb = (first & 0xff00ffu) * (256 - t) + (last & 0xff00ffu) * t + 0x800080u;
        const auto green = (first & 0xff00u) * (256 - t) + (last & 0xff00u) * t + 0x8000u;
        return ((rb >> 8) & 0xff00ffu) | ((green >> 8) & 0xff00u) | (first & IndexedRadiance::modulation);
    }

    std::uint32_t apply(std::uint32_t rgba, unsigned offset, unsigned length) const {
        if (!(first | last)) return rgba;
        // Shared immutable shoulder curve. Each gain and input pair produces
        // exactly the same integer output as the indexed GPU resolve.
        static const auto response = [] {
            std::array<std::uint8_t, 65536> result{};
            for (unsigned c = 0; c < 256; ++c)
                for (unsigned g = 0; g < 256; ++g)
                    result[256 * g + c] = c + ((g * (255 - c) * std::min(c + 8, 64u) + 8192) >> 14);
            return result;
        }();
        static const auto exposure = [] {
            std::array<std::uint8_t, 65536> result{};
            for (unsigned c = 0; c < 256; ++c)
                for (unsigned g = 0; g < 256; ++g) {
                    const unsigned base = (c * std::min(g, 128u) + 64u) >> 7;
                    const unsigned extra = g - std::min(g, 128u);
                    result[256 * g + c] = base + ((extra * (255 - c) * std::min(c + 10, 64u) + 4096) >> 13);
                }
            return result;
        }();
        const auto& curve = modulates() ? exposure : response;
        const auto value = sample(offset, length);
        const auto channel = [&](unsigned shift) {
            const unsigned gain = (value >> shift) & 255;
            const unsigned g = shift ? gain : std::min(gain, 254u);
            const unsigned c = (rgba >> (shift + 8)) & 255;
            return unsigned(curve[256 * g + c]) << (shift + 8);
        };
        return channel(16) | channel(8) | channel(0) | (rgba & 255);
    }
};
}
