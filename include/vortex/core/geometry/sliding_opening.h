#pragma once
#include "vortex/core/geometry/segment.h"
#include <algorithm>
#include <stdexcept>

namespace vortex {
// One linear opening in caller-defined integral travel units. The host chooses
// the target and supplies each step. Reversals preserve the current position.
class SlidingOpening {
public:
    SlidingOpening(unsigned limit, unsigned travel, bool opening)
        : limit_(limit), travel_(travel), opening_(opening) {
        if (!limit || travel > limit) throw std::invalid_argument("Invalid opening travel");
    }
    void aim(bool open) { opening_ = open; }
    void advance(unsigned step) {
        if (opening_) travel_ += std::min(step, limit_ - travel_);
        else travel_ -= std::min(step, travel_);
    }
    unsigned travel() const { return travel_; }
    bool open() const { return travel_ == limit_; }
    bool closing() const { return !opening_ && travel_ != 0; }

    // Translation for one leaf. Pass the opposite full offset for its partner.
    Point displacement(Point fullOffset) const {
        return segmentPoint({0, 0}, fullOffset, double(travel_) / limit_);
    }
private:
    unsigned limit_, travel_;
    bool opening_;
};
}
