#pragma once

#include "vortex/render/first_person/scene_renderer.h"

#include "vortex/render/first_person/raycast/grid_traversal.h"

#include <cstddef>
#include <memory>

namespace vortex::detail { class WorkerPool; }

namespace vortex::first_person {

class RenderWorkers {
public:
    // Includes the calling thread. Zero selects a bounded hardware-based default.
    explicit RenderWorkers(unsigned threadCount = 0);
    ~RenderWorkers();

    // Calls on this instance must be serialized. Wall materials must support
    // concurrent calls and return textures that stay immutable during the wall pass.
    // Layer observers run on the calling thread between synchronized layer passes.
    // Sprite inputs must stay immutable while their layer runs.
    bool render(const View& view, const SceneStyle& style, std::vector<std::uint32_t>& pixels,
                RenderBuffers& buffers);

    using GridRayVisitor = void (*)(void*, std::size_t, GridRayTraversal&);
    // Synchronous batch. Serialize calls on this pool. Provide count immutable
    // rays and a valid visitor. Each callback owns its cursor for the call and
    // may stop early. Use disjoint result slots or synchronize shared writes.
    void visitGridRays(RayGridBounds grid, const GridRay* rays, std::size_t count,
                       GridRayVisitor visitor, void* context);

private:
    std::unique_ptr<detail::WorkerPool> pool_;
};

} // namespace vortex::first_person
