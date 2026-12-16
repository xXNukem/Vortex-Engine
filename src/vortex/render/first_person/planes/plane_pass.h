#pragma once

#include "vortex/render/first_person/planes/plane_renderer.h"
#include "vortex/render/first_person/planes/plane_regions.h"

#include <cstdint>
#include <utility>
#include <vector>

namespace vortex::detail { class WorkerPool; }

namespace vortex::planes {

bool renderPass(std::vector<std::uint32_t>& pixels, const CameraPose& camera,
                const Projection& projection, const PlaneBank* materials, const RegionLayer* regions,
                double repeatPeriod,
                const std::vector<std::pair<int, int>>* wallCoverage, detail::WorkerPool* pool,
                double* depth = nullptr);

} // namespace vortex::planes
