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
