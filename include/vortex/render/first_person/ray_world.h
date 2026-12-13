#pragma once
#include "scene_renderer.h"
#include "vortex/core/math/constants.h"

#include <cmath>
#include <cstdint>
#include <memory>
#include <new>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace vortex::first_person {

// Physical viewport in pixels, lens angle in radians. All coordinates,
// elevations and sizes use the same world units as the segments. Optional
// reference widths keep the horizontal expansion and the sprite focal
// length independently configurable.
struct RayViewport {
    int width,height;
    double eyeHeight,wallHeight,fov;
    int referenceWidth{},focalWidth{};
    WallAttenuation attenuation{};
    double spriteReferenceHeight=150;
    const IndexedLightField* lightField{};
};

// A scan avoids building an index for one-off or editable scenes.
// forceGrid requests an index even for small worlds, e.g. for comparisons.
enum class RayIndex { automatic,scan,forceGrid };

// Retained static geometry for the standard CPU and GPU renderers. Import
// segments with a common material or enumerate emit(a,b,id) once in native
// tie order. Replace after any change to geometry, order or IDs. Source
// containers are borrowed only during import. Each replacement builds the
// matching spatial index, falling back to the ordered scan if unsuitable.
// A failing import keeps the previous world. See tests/vortex/ray_world.cpp.
class RayWorld {
public:
    RayWorld()=default;
    explicit RayWorld(const std::vector<Segment>& segments,std::uint16_t material=0) {
        replace([&](auto emit){for (auto s:segments) emit(s.a,s.b,material);});
    }

    template<class Enumerate>
    void replace(Enumerate enumerate,RayIndex mode=RayIndex::automatic) {
        std::vector<Surface> surfaces;
        enumerate([&](Point a,Point b,std::uint16_t id) {
            if (!std::isfinite(a.x) || !std::isfinite(a.y) || !std::isfinite(b.x) || !std::isfinite(b.y))
                throw std::invalid_argument("Non-finite ray surface");
            surfaces.push_back({a,b,id});
        });
        std::unique_ptr<StaticRayGrid> index;
        if (mode!=RayIndex::scan) try {
            index=std::make_unique<StaticRayGrid>([&](auto visit) {
                for (const auto& s:surfaces) visit(s.a,s.b);
            },mode==RayIndex::forceGrid);
            if (!index->valid()) index.reset();
        } catch (const std::bad_alloc&) {
            // The acceleration structure is optional.
        }
        index_=std::move(index);
        surfaces_.swap(surfaces);
        origin_.reset();
        scene_.walls.clear();
        scene_.dynamicSurfaces.clear();
    }

    // The returned view borrows the prepared geometry and index until the
    // next prepare/replace or destruction. Lighting is caller-owned through
    // drawing. Use one world per render context, with serialized updates.
    View prepare(CameraPose camera,const RayViewport& viewport) {
        const auto& v=viewport;
        if (v.width<=0 || v.height<=0 || !(v.fov>0 && v.fov<math::pi) ||
            !(v.wallHeight>0) || !std::isfinite(v.wallHeight) || !std::isfinite(v.eyeHeight) ||
            !std::isfinite(camera.x) || !std::isfinite(camera.y) || !std::isfinite(camera.angle))
            throw std::invalid_argument("Invalid ray viewport");
        const auto projection=standardProjection(v.width,v.height,camera.angle,v.eyeHeight,v.fov,
                                                  v.referenceWidth,v.focalWidth);
        if (!origin_ || origin_->x!=camera.x || origin_->y!=camera.y) {
            const Point next{camera.x,camera.y};
            prepareStaticSurfaces(scene_,next,[&](auto emit) {
                for (const auto& s:surfaces_) emit(s.a,s.b,s.material);
            },surfaces_.size());
            origin_=next;
        }
        scene_.dynamicSurfaces.clear();
        return {camera,projection.columns,v.wallHeight,projection.planeAndSpriteFocal,scene_,index_.get(),
                v.attenuation,v.spriteReferenceHeight,nullptr,v.lightField};
    }

    // Re-sample moving faces on every preparation, even with a stationary
    // camera. Groups and the visibility selector are borrowed for this call.
    template<class Groups,class Coverage>
    View prepare(CameraPose camera,const RayViewport& viewport,const Groups* groups,Coverage coverage) {
        auto view=prepare(camera,viewport);
        if (groups) prepareOpeningSurfaces(scene_,*origin_,*groups,coverage);
        return view;
    }
private:
    struct Surface { Point a,b;std::uint16_t material; };
    std::vector<Surface> surfaces_;
    std::optional<Point> origin_;
    PreparedRayScene scene_;
    std::unique_ptr<StaticRayGrid> index_;
};
}
