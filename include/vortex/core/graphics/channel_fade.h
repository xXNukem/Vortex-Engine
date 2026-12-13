#pragma once
#include "integer_line.h"
#include "color.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>

namespace vortex {
// Immutable RGB transfer for makeChannelTables and IndexedMaterial::writeChannels.
// Percentages saturate at 100. Input channels are numbered R=0,G=1,B=2,
// values are bytes. Tested exhaustively in tests/vortex/indexed_text.cpp.
class ChannelTransfer {
public:
    // Scale in the selected precision, truncating before expansion. The
    // upper-bit convention preserves original bytes at full brightness.
    static ChannelTransfer brightness(unsigned percent,ChannelEncoding format=ChannelEncoding::byte) {
        ChannelTransfer result;
        result.level_=std::min(percent,100u);
        result.format_=format;
        return result;
    }

    // Quantize to six bits, scale and saturate each source channel, then
    // blend with a six-bit target. The source weight is truncated to 16.16,
    // independently of the integer target contribution. Apply the optional
    // output percentage to the expanded byte. All settings are copied.
    static ChannelTransfer tint(unsigned percent,std::array<unsigned,3> target,
                                std::array<unsigned,3> gain={1,1,1},unsigned output=100) {
        ChannelTransfer result;
        percent=std::min(percent,100u);
        result.scale_=(100-percent)*65536u/100;
        result.level_=std::min(output,100u);
        for (unsigned i=0;i<3;++i) {
            if (target[i]>63) throw std::invalid_argument("Invalid six-bit target");
            result.gain_[i]=std::min(gain[i],63u);
            result.bias_[i]=target[i]*percent/100;
        }
        return result;
    }

    // Brightness is uniform. A tint rejects channel indices outside RGB.
    unsigned operator()(unsigned channel,unsigned byte) const {
        if (scale_) {
            if (channel >= gain_.size()) throw std::out_of_range("Invalid tint channel");
            const auto v=channelLevel(std::uint8_t(byte),ChannelEncoding::nearestSixBits);
            const auto mixed=((std::min(63u,v*gain_[channel])*(*scale_))>>16)+bias_[channel];
            return channelByte(mixed,ChannelEncoding::nearestSixBits)*level_/100;
        }
        if (format_ == ChannelEncoding::upperSixBits && level_ == 100) return byte;
        if (format_ == ChannelEncoding::nearestSixBits || format_ == ChannelEncoding::upperSixBits) {
            const auto value = channelLevel(std::uint8_t(byte), format_);
            return channelByte(value * level_ / 100, format_);
        }
        return byte*level_/100;
    }

private:
    std::optional<unsigned> scale_;
    std::array<unsigned,3> gain_{},bias_{};
    unsigned level_=100;
    ChannelEncoding format_=ChannelEncoding::byte;
};

// Sample an integer line at the first pixel in each column, forcing the
// exact terminal value. Useful for palette ramps with quantized channels.
// Units are native channel levels, sample in [0,Steps]. One immutable
// lookup table per instantiation is shared by all threads.
template<unsigned Steps,unsigned Maximum=255>
unsigned channelFade(unsigned from,unsigned to,unsigned sample) {
    static_assert(Steps && Steps<static_cast<unsigned>(std::numeric_limits<int>::max()) && Maximum<=255);
    if (from>Maximum || to>Maximum || sample>Steps)
        throw std::invalid_argument("Channel fade out of range");
    static const auto lines=[] {
        std::array<std::array<std::uint8_t,Steps+1>,Maximum+1> result{};
        for (unsigned d=0;d<=Maximum;++d) {
            int last=-1;
            visitIntegerLine(0,0,Steps,int(d),VerticalEndpoint::Include,[&](int x,int y) {
                if (x!=last) result[d][x]=std::uint8_t(y);
                last=x;
            });
            result[d][Steps]=std::uint8_t(d);
        }
        return result;
    }();
    return from<to ? from+lines[to-from][sample] : from-lines[from-to][sample];
}
}
