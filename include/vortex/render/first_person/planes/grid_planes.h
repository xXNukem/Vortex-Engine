#pragma once

#include <vortex/core/graphics/indexed_lighting.h>
#include <vortex/render/first_person/planes/horizontal_span.h>
#include <vortex/render/first_person/render_workers.h>

#include <cstdint>
#include <optional>
#include <vector>

namespace vortex::first_person {

// Unit-cell grid anchored at zero. Origin and forward are 16.16. Distances
// has one 16.16 entry per native half-row, nearest the horizon first.
// nativeWidth must be even. Panorama starts at panoramaOrigin texels and
// advances a texel per panoramaGroup logical columns.
struct GridPlaneView {
    int gridWidth, gridHeight, nativeWidth, nativeHalfHeight, scale;
    int x, y, forwardX, forwardY, focalLength, texelsPerCell;
    int panoramaOrigin, panoramaGroup;
    bool pairNativeSamples;
    const int* distances;
    // Optional authored sky mapping per native group and per native row
    // (top to bottom). The period wraps the sum of origin and column offset.
    const std::vector<int>* panoramaColumns{};
    const std::vector<int>* panoramaRows{};
    int panoramaPeriod{};
};
struct GridPlaneMaterials {
    int floorSlot, ceilingSlot;
    std::optional<unsigned> shadeTable;
    IndexedMaterial floor, ceiling;
    std::uint32_t fill;
};
// row counts outwards from the horizon. UV is phased at begin.
struct GridPlaneInterval {
    int row, begin, end;
    HorizontalUV uv, skyUV;
    int floorSlot, ceilingSlot;
    std::optional<unsigned> shadeTable;
    SpanLight floorLight{}, ceilingLight{};
};
using GridPlaneVisitor = void (*)(void*, const GridPlaneInterval&);
struct GridPlanePolicy {
    void* context;
    // Resolve selected materials (throw for a missing required slot). Null
    // image data represents an intentional solid fill. The ceiling key
    // selects the panorama before/after translation as specified by material.
    GridPlaneMaterials (*resolve)(void*, int cellX, int cellY, int nativeRow);
    bool (*covered)(void*, int x, int physicalRow);
    // If bound, resolve a single table per cell and native row for both
    // planes. Material keys and sky keep their existing interpretation.
    IndexedLighting lighting{};
    // Optional visitor output, exclusive through return. Receives signed 16.16
    // panorama U per physical x before callbacks. Intervals can then cross sky
    // groups: use this table instead of skyUV.u. See tests/vortex/grid_planes.
    std::vector<std::int32_t>* skyColumns{};
};
struct GridPlaneTarget {
    std::uint32_t* pixels; // Tightly packed, full physical viewport.
    std::uint8_t* ceilingMask; // Optional upper half, one byte per pixel.
    IndexedMaterial panorama;
};
struct GridPlaneScratch {
    struct Line { std::int64_t x,y; int dx,dy; };
    std::vector<Line> lines;
    std::vector<GridRay> rays;
    std::vector<std::int32_t> sky;
};
// Borrow inputs, target and exclusive scratch through return. Exactly one
// of visitor and target must be supplied. Worker callbacks execute concurrently
// on disjoint physical rows. Exceptions propagate after workers join. Discard
// partial output on failure. Scratch capacity survives all calls.
void renderGridPlanes(const GridPlaneView&, const GridPlanePolicy&, GridPlaneScratch&,
    RenderWorkers&, const GridPlaneTarget* target, GridPlaneVisitor visitor=nullptr, void* visitorContext=nullptr);

}
