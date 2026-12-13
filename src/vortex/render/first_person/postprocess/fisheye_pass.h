#pragma once

#include "vortex/render/first_person/postprocess/fisheye_effect.h"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace vortex::detail {

class WorkerPool;

struct FisheyePass {
    // Keep the operation order identical when the GPU resolves half-texel ties.
    static double radialScale(double dx, double dy, double aspect, double strength, double extent) {
        const double radius = (dx * dx * aspect * aspect + dy * dy) / extent;
        return 1.0 - strength * (1.0 - std::min(radius, 1.0));
    }

    static bool apply(FisheyeEffect& effect, std::vector<std::uint32_t>& pixels,
                      int width, int height, WorkerPool* pool);
};

} // namespace vortex::detail
