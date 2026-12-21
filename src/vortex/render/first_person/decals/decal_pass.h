#pragma once

#include "vortex/render/first_person/scene_renderer.h"

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace vortex::detail { class WorkerPool; }

namespace vortex::decals {
// Draw after walls/planes and before sprites. Works on disjoint scanline ranges,
// including without a WorkerPool, and never modifies depth.
void renderPass(const first_person::View& view, const std::vector<effects::Decal>& decals,
                const Material* materials, std::size_t materialCount,
                std::vector<std::uint32_t>& pixels,
                const std::vector<double>& wallDepth,
                const std::vector<std::pair<int, int>>& wallCoverage,
                detail::WorkerPool* pool, first_person::StainCache* cache=nullptr,
                const first_person::WallLightColumn* walls=nullptr);
} // namespace vortex::decals
