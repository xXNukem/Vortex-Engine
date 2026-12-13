#pragma once
#include <cstdint>

namespace vortex {
// Directed integer line with caller-owned position and lifetime. Direction components
// may be differences of two int32 coordinates. Each call visits the major axis first,
// then the minor axis on half-step ties. Returning false ends the traversal at that
// axis; previous accepted moves stand. Reset direction by assigning a new line.
// No borrowed storage. See tests/vortex/integer_line.cpp.
class IncrementalLine {
public:
    IncrementalLine(std::int64_t dx=0,std::int64_t dy=0)
        : sx_((dx>0)-(dx<0)),sy_((dy>0)-(dy<0)) {
        const auto magnitude = [](std::int64_t value) {
            // INT64_MIN has no positive signed counterpart.
            const auto bits = static_cast<std::uint64_t>(value);
            return value < 0 ? std::uint64_t{0} - bits : bits;
        };
        const auto x = magnitude(dx), y = magnitude(dy);
        vertical_=y>x;
        major_=vertical_?y:x;
        minor_=vertical_?x:y;
        remainder_ = major_ / 2;
    }
    // Seek to a major-axis offset from the original endpoint. Return the
    // unsigned minor-axis offset and preserve the error for subsequent steps.
    // Deferring exact half-step ties selects the directed stroke convention.
    std::uint32_t seek(std::uint32_t steps,bool deferTies=false) {
        if (!major_) return 0;
        const auto bias = (major_ - deferTies) / 2;
        if (major_ <= UINT32_MAX) {
            // For a pair of int32 endpoints the product plus bias fits in uint64.
            const auto position = steps * minor_ + bias;
            remainder_ = position % major_;
            return static_cast<std::uint32_t>(position / major_);
        }

        // Wider directions can overflow the product. Accumulate the same quotient
        // and remainder one bit at a time without requiring a 128-bit integer.
        remainder_ = 0;
        std::uint32_t offset = 0;
        for (int bit = 31; bit >= 0; --bit) {
            offset = 2 * offset + accumulate(remainder_);
            if ((steps >> bit) & 1u) offset += accumulate(minor_);
        }
        return offset + accumulate(bias);
    }
    template<class Move> bool advance(Move&& move) {
        if (!major_) return true;
        if (!move(vertical_,vertical_?sy_:sx_)) return false;
        if (!accumulate(minor_)) return true;
        return move(!vertical_,vertical_?sx_:sy_);
    }
private:
    // The biased remainder stays below major_. Adding at most major_ (2^63)
    // fits in uint64 even when the doubled signed error would overflow.
    bool accumulate(std::uint64_t amount) {
        remainder_ += amount;
        if (remainder_ < major_) return false;
        remainder_ -= major_;
        return true;
    }

    int sx_,sy_;
    bool vertical_;
    std::uint64_t major_,minor_,remainder_;
};
}
