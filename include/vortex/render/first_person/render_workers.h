#pragma once

#include "vortex/render/first_person/raycast/grid_traversal.h"
#include "vortex/render/first_person/scene_renderer.h"
#include "vortex/render/first_person/vertical_spans.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace vortex::detail { class WorkerPool; struct RegionalWork; }
namespace vortex::lighting { class Field; }
namespace vortex::perspective { struct Frame; }

namespace vortex::first_person {

class RenderWorkers {
public:
    // Includes the calling thread. Zero selects a bounded hardware-based default.
    explicit RenderWorkers(unsigned threadCount = 0);
    ~RenderWorkers();
    unsigned threadCount() const; // Actual count, including the calling thread.

    // Calls on this instance must be serialized. Wall materials must support
    // concurrent calls and return textures that stay immutable during the wall pass.
    // Layer observers run on the calling thread between synchronized layer passes.
    // Sprite inputs must stay immutable while their layer runs.
    bool render(const View& view, const SceneStyle& style, std::vector<std::uint32_t>& pixels,
                RenderBuffers& buffers);

    // Same inputs and failure rules as first_person::renderWithRegions.
    // Serialize pool calls and keep all region data immutable until return.
    bool renderWithRegions(const View& view, const SceneStyle& style, const RegionLayer& regions,
                           std::vector<std::uint32_t>& pixels, RenderBuffers& buffers);

    // For staged draws only. Use after the opaque scene and planes, before
    // sprites. Requires depth and wallDepthColumns initialized for this view.
    // Same borrowing, serialization and failure rules as render().
    bool composeMaskedWalls(const View&, const SceneStyle&, std::vector<std::uint32_t>&, RenderBuffers&);

    bool applyFisheye(FisheyeEffect&,std::vector<std::uint32_t>&,int width,int height);
    // Compose onto an existing frame using the caller's prepared wall
    // depths/coverage and view-local stain cache. Mutates only these outputs.
    void composeDecals(const View&,const std::vector<effects::Decal>&,const decals::Material*,
                       std::size_t materialCount,std::vector<std::uint32_t>&,RenderBuffers&);
    using GridRayVisitor = void (*)(void*, std::size_t, GridRayTraversal&);
    // Synchronous batch. Serialize calls on this pool. Provide count immutable
    // rays and a valid visitor. Each callback owns its cursor for the call and
    // may stop early. Use disjoint result slots or synchronize shared writes.
    void visitGridRays(RayGridBounds grid, const GridRay* rays, std::size_t count,
                       GridRayVisitor visitor, void* context);

    // Synchronous ordered overwrite, independent per column. Caller owns all
    // storage. Serialize pool calls; inputs and output must not alias. Clip to
    // the viewport without changing the source phase. Invalid batches return
    // false before writing. Empty column ranges leave existing pixels intact.
    bool composeVerticalSpans(std::vector<std::uint32_t>& pixels, int width, int height,
                              const ColumnSpans* columns, const VerticalSpan* spans,
                              std::size_t spanCount, const std::uint32_t* atlas,
                              std::size_t atlasSize);

private:
    friend struct vortex::detail::RegionalWork;
    friend struct vortex::perspective::Frame;
    friend class vortex::lighting::Field;
    std::unique_ptr<detail::WorkerPool> pool_;
};

} // namespace vortex::first_person
