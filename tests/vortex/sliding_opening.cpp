#include "vortex/core/geometry/sliding_opening.h"

int main() {
    vortex::SlidingOpening motion(24, 0, true);
    motion.advance(6);
    auto offset = motion.displacement({-8, 12});
    if (offset.x != -2 || offset.y != 3) return 1;
    motion.aim(false);
    motion.advance(2);
    if (!motion.closing() || motion.travel() != 4) return 2;
    motion.aim(true);
    motion.advance(~0u);
    if (!motion.open()) return 3;
    motion.aim(false);
    motion.advance(~0u);
    return motion.travel() != 0 || motion.closing();
}
