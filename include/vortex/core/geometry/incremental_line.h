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
        const auto x=dx*sx_,y=dy*sy_;
        vertical_=y>x;
        major_=vertical_?y:x;
        minor_=vertical_?x:y;
        error_=2*minor_-major_;
    }
    // Seek to a major-axis offset from the original endpoint. Return the
    // unsigned minor-axis offset and preserve the error for subsequent steps.
    // Deferring exact half-step ties selects the directed stroke convention.
    // All products of two uint32 distances plus the bias fit in uint64.
    std::uint32_t seek(std::uint32_t steps,bool deferTies=false) {
        if (!major_) return 0;
        const auto bias=(major_-deferTies)/2;
        const auto position=std::uint64_t(steps)*minor_+bias;
        error_=2*minor_-major_-deferTies+2*(std::int64_t(position%major_)-bias);
        return std::uint32_t(position/major_);
    }
    template<class Move> bool advance(Move&& move) {
        if (!major_) return true;
        if (!move(vertical_,vertical_?sy_:sx_)) return false;
        const bool diagonal=error_>=0;
        error_+=2*minor_;
        if (!diagonal) return true;
        error_-=2*major_;
        return move(!vertical_,vertical_?sx_:sy_);
    }
private:
    int sx_,sy_;
    bool vertical_;
    std::int64_t major_,minor_,error_;
};
}
