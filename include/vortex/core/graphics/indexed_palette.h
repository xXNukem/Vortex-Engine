#pragma once

#include <vortex/core/graphics/color.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>

namespace vortex::palette {

using Color=std::array<std::uint8_t,3>;
using Channels=std::array<Color,256>;
using Pixels=std::array<std::uint32_t,256>;

// Stored channel triplets are RGB, packed words are 0xRRGGBBFF. All
// operations copy their inputs. Out-of-domain components and incomplete
// tables throw invalid_argument. See tests/vortex/indexed_page.cpp.
constexpr Color expand(Color color,ChannelEncoding source) {
    for (auto& c:color) c=channelByte(c,source);
    return color;
}
constexpr std::uint32_t pack(Color color,ChannelEncoding source=ChannelEncoding::byte) {
    const auto rgb=expand(color,source);
    return packOpaqueRgb(rgb[0],rgb[1],rgb[2]);
}

inline Channels decode(const std::uint8_t* bytes,std::size_t count,ChannelEncoding source) {
    if (!bytes || count<768) throw std::invalid_argument("Incomplete RGB palette");
    Channels table;
    for (auto& color:table) for (auto& c:color) c=channelByte(*bytes++,source);
    return table;
}
inline Channels quantize(Channels bytes,ChannelEncoding destination) {
    for (auto& color:bytes) for (auto& c:color) c=channelLevel(c,destination);
    return bytes;
}
inline std::array<Rgb,256> textureColors(const Channels& bytes) {
    std::array<Rgb,256> result;
    for (std::size_t i=0;i<bytes.size();++i) result[i]={bytes[i][0],bytes[i][1],bytes[i][2]};
    return result;
}

// Update a contiguous range in increasing index order. Read the native
// RGB triplet for each absolute index once, including unchanged entries.
// If requested, publish the native table alongside its packed counterpart.
// Reject the whole edit before writing if a component or callback fails.
// Return true only if a published color changed. Synchronize before drawing.
template<class Read>
bool update(Pixels& pixels,std::size_t first,std::size_t count,ChannelEncoding source,
            Read read,Channels* native=nullptr) {
    if (first>pixels.size() || count>pixels.size()-first) throw std::invalid_argument("Invalid palette range");
    Channels values;
    Pixels packed;
    for (auto i=first;i<first+count;++i) {
        values[i]=read(i);
        packed[i]=pack(values[i],source);
    }
    bool changed=false;
    for (auto i=first;i<first+count;++i) {
        changed|=pixels[i]!=packed[i];
        pixels[i]=packed[i];
        if (native) {
            changed|=(*native)[i]!=values[i];
            (*native)[i]=values[i];
        }
    }
    return changed;
}

inline Pixels pack(const Channels& table,ChannelEncoding source=ChannelEncoding::byte) {
    Pixels pixels;
    for (std::size_t i=0;i<table.size();++i) pixels[i]=pack(table[i],source);
    return pixels;
}
inline Pixels pack(const std::array<Rgb,256>& table) {
    Pixels pixels;
    for (std::size_t i=0;i<table.size();++i) pixels[i]=packOpaqueRgb(table[i].r,table[i].g,table[i].b);
    return pixels;
}

// Generate each channel in index-major RGB order, with the same encoding
// contract as update. A writer may stream components sequentially.
template<class Read>
Pixels generate(ChannelEncoding source,Read read) {
    Pixels pixels;
    for (unsigned i=0;i<pixels.size();++i) {
        const auto r=channelByte(read(i,0u),source);
        const auto g=channelByte(read(i,1u),source);
        const auto b=channelByte(read(i,2u),source);
        pixels[i]=packOpaqueRgb(r,g,b);
    }
    return pixels;
}
}
