#pragma once

#include "vortex/render/first_person/planes/plane_regions.h"

#include <cstddef>
#include <vector>

namespace vortex::planes {

// Exclusive to one range of rows. Retain capacity across successive queries.
struct RegionScratch {
    struct Event {
        int column;
        std::size_t region;
        int boundaryDelta; // Zero toggles even-odd parity.
    };
    struct Active {
        std::size_t region;
        std::ptrdiff_t boundaries;
        bool inside;
    };

    std::vector<Event> events;
    std::vector<Active> active;

    bool intervals(const RegionSet& regions, const Row& row, int width,
                   std::vector<RegionInterval>& output,
                   const std::vector<std::size_t>* selection = nullptr);
};
} // namespace vortex::planes
