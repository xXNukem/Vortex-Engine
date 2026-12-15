#pragma once
#include "planes/grid_planes.h"
#include "sprites/indexed_actors.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace vortex::first_person {

// Grid-plane inputs for both backends. Select native floor and ceiling slots
// at each cell. A negative slot or an unvisited cell uses fill. Nonnegative
// slots must provide an indexed image. Panorama and ceiling key precede
// shading. Slot images are raw indices. The frame supplies their palette,
// key and translation. The initial framebuffer index is zero, including
// outside the map. Keep data immutable until render or submit returns.
struct GridTiles { int floor,ceiling; };
struct IndexedGridView {
    GridPlaneView planes;
    const std::array<std::uint32_t,256>& palette;
    IndexedMaterial panorama;
    const void* context;
    GridTiles (*tiles)(const void*,int x,int y);
    IndexedMaterial (*image)(const void*,unsigned slot);
    // For authored columns set this directly. For tabulated scenes
    // prepare() binds the lighting of the map to every surface.
    IndexedLighting lighting{};
    std::uint8_t fill{};
    int ceilingKey=0;
    // Optional borrowed coverage, in row-major cells and physical columns.
    // prepare() binds them automatically for a tabulated scene.
    const std::atomic_bool* visible{};
    std::size_t visibleCount{};
    const std::vector<GridWallHit>* hits{};
    int width() const;
    int height() const;
};

// Use the same slot lookup and borrowed context as the planes. The optional
// band resolver selects a packed ordinal. Shading and wall masking are
// independent. Unshaded draws select identity in the same resident catalog.
struct GridWallStyle {
    unsigned (*bandMaterial)(const void*,const GridBandHit&){};
    bool shaded=true,maskZero=true;
};

// One retained frame per rendering context. prepare() executes ray traversal,
// visibility, object publication and column preparation in that order. The
// object policy receives camera, wall hits and lighting after workers join.
// Return the columns of an IndexedActorLayer or authored sprite spans.
// Alternatively populate columns directly for
// authored spans. Render the same preparation any number of times using CPU
// render() or gpu::IndexedGridScene::render(). Both use identical plane
// coverage. Any exception invalidates this frame until the next preparation.
class IndexedGridFrame {
public:
    IndexedColumns columns;
    TabulatedWalls walls;

    template<class Objects>
    void prepare(RenderWorkers& workers,IndexedGridView& view,const GridTrace& rays,
                 GridWallStyle style,Objects objects) {
        columns.clear();
        auto& p=view.planes;
        const auto& profile=rays.profile;
        if (!view.image || p.gridWidth!=profile.width || p.gridHeight!=profile.height ||
            p.scale!=profile.scale || p.nativeHalfHeight!=profile.horizon ||
            std::size_t(view.width())!=rays.columns.size() || p.x<0 || p.y<0)
            throw std::invalid_argument("Inconsistent grid projection");
        const auto forward=walls.trace(workers,rays,p.x,p.y);
        p.forwardX=forward.dx;
        p.forwardY=forward.dy;
        view.visible=rays.visible;
        view.visibleCount=rays.visibleCount;
        view.hits=&rays.hits;
        view.lighting=style.shaded ? rays.map.lighting : IndexedLighting{};
        const GridWallMaterials materials{view.context,view.image,style.bandMaterial,rays.map.lighting,
                                           style.shaded,style.maskZero};
        const sprites::IndexedProjection camera{p.x,p.y,forward.dx,forward.dy,p.nativeWidth,
            2*p.nativeHalfHeight,p.scale,p.focalLength,profile.numerator,profile.nearDepth};
        const sprites::GridObjectView scene{camera,rays.hits,view.lighting};
        walls.prepare(columns,materials,rays.hits,objects(scene));
    }

    // A wall-only view needs no object provider.
    void prepare(RenderWorkers& workers,IndexedGridView& view,const GridTrace& rays,
                 GridWallStyle style={}) {
        prepare(workers,view,rays,style,[](const sprites::GridObjectView&) {
            return std::vector<std::vector<VerticalSpan>>{};
        });
    }

    // Resize and clear tightly packed output. The optional upper-half mask
    // tracks the panorama key before wall and object composition. A false
    // return or exception discards the frame, leaving resources reusable.
    bool render(RenderWorkers&,const IndexedGridView&,std::vector<std::uint32_t>& pixels,
                std::vector<std::uint8_t>* ceilingMask=nullptr);
    // Plane-only route for native probes and asynchronous backend recording.
    // Exactly one of target and visitor must be set. Callbacks complete before
    // return. Target buffers must cover the entire physical view and mask.
    void planes(RenderWorkers& workers,const IndexedGridView& view,const GridPlaneTarget* target,
                GridPlaneVisitor visitor=nullptr,void* context=nullptr) {
        planes(workers,view,target,visitor,context,nullptr);
    }
    // As above with optional visitor output per GridPlanePolicy::skyColumns.
    void planes(RenderWorkers&,const IndexedGridView&,const GridPlaneTarget*,
                GridPlaneVisitor,void*,std::vector<std::int32_t>* skyColumns);
private:
    GridPlaneScratch scratch_;
};
}
