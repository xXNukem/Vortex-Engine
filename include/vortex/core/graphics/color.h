#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>

namespace vortex {
// Six-bit data may be normalized over the whole byte or stored in its
// high bits with bit replication on display. These differ by one at some
// levels. Check the source domain before converting. See indexed_page.cpp.
enum class ChannelEncoding { byte, nearestSixBits, upperSixBits };
constexpr std::uint8_t channelByte(unsigned value,ChannelEncoding format) {
    if (value>(format==ChannelEncoding::byte ? 255u : 63u))
        throw std::invalid_argument("Invalid channel level");
    if (format==ChannelEncoding::nearestSixBits) return std::uint8_t((value*255+31)/63);
    if (format==ChannelEncoding::upperSixBits) return std::uint8_t((value<<2)|(value>>4));
    return std::uint8_t(value);
}
constexpr std::uint8_t channelLevel(std::uint8_t value,ChannelEncoding format) {
    if (format==ChannelEncoding::nearestSixBits) return std::uint8_t((value*63+127)/255);
    if (format==ChannelEncoding::upperSixBits) return std::uint8_t(value>>2);
    return value;
}

struct Rgb {
    std::uint8_t r, g, b;
};

// Saturating opacity, truncated to a byte. A nonpositive or NaN weight
// leaves the result transparent. See timeline.cpp and presentation_sdl.cpp.
constexpr std::uint8_t opacity(float weight,std::uint8_t maximum=255) {
    return !(weight>0) ? 0 : weight>=1 ? maximum : std::uint8_t(weight*maximum);
}

// Linear interpolation of RGB byte values at finite, increasing stops.
// Clamp to the nearest endpoint and round each channel to nearest, ties
// upward. The stop array is borrowed for this sample only.
struct ColorStop { float at; Rgb color; };
template<std::size_t N>
Rgb sampleGradient(const std::array<ColorStop,N>& stops,float position) {
    static_assert(N>0);
    if (!std::isfinite(position) || !std::isfinite(stops.front().at))
        throw std::invalid_argument("Invalid gradient position");
    for (std::size_t i=1;i<N;++i)
        if (!(stops[i].at>stops[i-1].at) || !std::isfinite(stops[i].at-stops[i-1].at))
            throw std::invalid_argument("Invalid gradient interval");
    if (position<=stops.front().at) return stops.front().color;
    for (std::size_t i=1;i<N;++i) {
        const auto& a=stops[i-1];
        const auto& b=stops[i];
        if (position>b.at) continue;
        const float u=(position-a.at)/(b.at-a.at);
        const auto mix=[u](float x,float y){return std::uint8_t(std::lround(x+(y-x)*u));};
        return {mix(a.color.r,b.color.r),mix(a.color.g,b.color.g),mix(a.color.b,b.color.b)};
    }
    return stops.back().color;
}

// Compose byte-sized channels in 0xRRGGBBFF order. The shifts do not mask inputs.
constexpr std::uint32_t packOpaqueRgb(std::uint32_t red, std::uint32_t green, std::uint32_t blue)
{
    return (red << 24) | (green << 16) | (blue << 8) | 255u;
}
} // namespace vortex
