#pragma once
#include "vortex/render/first_person/indexed_columns.h"
#include "vortex/render/first_person/raycast/tabulated_projection.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <vector>

namespace vortex::first_person {

// Fixed grid in cells. Depth is positive 16.16 forward distance. The
// native half-height of a projected wall is numerator / max(depth,near).
// Enlarge with integer scale. Textures are column-major, square, and even.
// Optional upper bands occupy consecutive blocks in a square atlas. Zero
// bandRows disables them. mirrorFaces controls U. A negative diagonal can
// preserve the original U on the band even when the Y face is mirrored.
struct GridWallProfile {
    int width,height,horizon,scale,numerator,nearDepth;
    int texels=64,bandRows=0;
    unsigned mirrorFaces=gridMinX|gridMaxY;
    bool preserveNegativeCorner=false;
    int clipNumerator=3,clipDivisor=2;
    void validate() const;
    int column(unsigned face,std::uint16_t fraction) const;
    std::array<VerticalSpan,2> primary(int projectedScale) const;
    std::optional<VerticalSpan> band(int projectedScale,int boundary,unsigned offset=0) const;
};

struct GridWallHit {
    int x,y,kind,slot,column,depth,scale;
    unsigned face;
    std::uint8_t light;
    std::optional<std::uint16_t> contact{}; // Unquantized transverse Q16 coordinate.
};
struct GridBandHit {
    int cell;
    unsigned face;
    int column,depth,boundary;
    std::uint8_t light;
    std::optional<std::uint16_t> contact{};
};
struct GridWallCell {
    int kind{}; // Nonzero application tag on a solid shape.
    std::optional<GridCellShape> shape{};
    bool visible=true,lightFromCell=false;
};
struct GridBandTransition {
    bool coveredBefore,bandAfter;
};
// Map and lighting are borrowed through the worker join. The map only
// classifies the requested cell or entry, and selects native material IDs.
// A missing band policy disables that layer. Unbound lighting selects zero.
struct GridWallPolicy {
    const void* context{};
    GridWallCell (*cell)(const void*,int x,int y){};
    int (*material)(const void*,int x,int y,int kind,unsigned face){};
    GridBandTransition (*transition)(const void*,int fromX,int fromY,int toX,int toY){};
    IndexedLighting lighting{};
};

// The independent entry operation updates the last ceiling boundary before
// returning a visible band. At a corner the predecessor is diagonal, face Y.
std::optional<GridBandHit> gridBandCrossing(const GridWallProfile&,const GridWallPolicy&,
    const RayCellInterval&,FixedCrossing,int& boundary);

struct GridBandProjection { VerticalSpan span; unsigned slot; IndexedShade shade; };

// Column source selection is synchronous. image(slot) returns the whole
// native texture. bandMaterial returns a packed subimage ordinal. Borrow
// all indices and translation tables through the last CPU/GPU replay.
struct GridWallMaterials {
    const void* context{};
    IndexedMaterial (*image)(const void*,unsigned slot){};
    unsigned (*bandMaterial)(const void*,const GridBandHit&){};
    IndexedLighting lighting{};
    bool shaded=true,maskZero=true;
};
std::optional<GridBandProjection> projectGridBand(const GridWallProfile&,const GridWallMaterials&,
                                                const GridBandHit&,const GridWallHit&);

void primaryDepths(const std::vector<GridWallHit>&,std::vector<std::uint32_t>&);

// Optional projection input. Columns and slopes use the fixed-point units
// documented by projectGridColumns. Visibility and hits are updated in place.
struct GridTrace {
    GridWallProfile profile;
    GridWallPolicy map;
    const int* slopes;
    std::size_t slopeCount;
    const std::vector<FixedDirection>& columns;
    std::atomic_bool* visible;
    std::size_t visibleCount;
    std::vector<GridWallHit>& hits;

    // Snapshot after traversal joins. Useful for maps and visibility queries.
    // The destination is a writable array or bitset, one bit per cell.
    template<class Output>
    void publish(Output& result,bool includeSolids=true) const {
        profile.validate();
        const auto count=std::size_t(profile.width)*profile.height;
        if (!visible || visibleCount<count || result.size()!=count)
            throw std::invalid_argument("Invalid grid visibility destination");
        for (std::size_t i=0;i<count;++i) result[i]=visible[i].load(std::memory_order_relaxed);
        if (includeSolids) for (const auto& hit:hits) if (hit.kind) {
            if (hit.x<0 || hit.y<0 || hit.x>=profile.width || hit.y>=profile.height)
                throw std::invalid_argument("Invalid grid visibility hit");
            result[hit.y*profile.width+hit.x]=true;
        }
    }
};

// One reusable scratch set per view. Give trace() the actual ray directions
// in left-to-right screen order. The centre column selects forward. Trace
// clears all visibility/hits, visits near to far, emits crossed bands, then
// stops at the first primary contact. A miss publishes kind=0. hits is also
// the authoritative result for object contacts, plane coverage and sonar.
// Call prepare() before the next trace with those same hits. All callbacks
// must support concurrent reads. Discard partial results after exceptions.
class TabulatedWalls {
public:
    FixedDirection trace(RenderWorkers&,const GridTrace&,std::uint32_t x,std::uint32_t y);

    template<class Sprites>
    void prepare(IndexedColumns& output,const GridWallMaterials& materials,
                 const std::vector<GridWallHit>& hits,const Sprites& sprites) const {
        if (hits.empty() || hits.size()!=bands_.size() || !materials.image)
            throw std::invalid_argument("Incomplete tabulated wall frame");
        output.prepare(int(hits.size()),2*profile_.horizon*profile_.scale,
            [&](int x){return bands_[x].size();},
            [&](int x,std::size_t i){return bandSurface(materials,bands_[x][i],hits[x]);},
            [&](int x){return primarySurface(materials,hits[x]);},sprites);
    }
    const std::vector<GridBandHit>& bands(std::size_t x) const { return bands_.at(x); }
private:
    std::optional<IndexedColumnSurface> primarySurface(const GridWallMaterials&,const GridWallHit&) const;
    std::optional<IndexedColumnSurface> bandSurface(const GridWallMaterials&,const GridBandHit&,
                                                   const GridWallHit&) const;
    GridWallProfile profile_{};
    std::vector<GridProjection> projections_;
    std::vector<GridRay> rays_;
    std::vector<int> boundaries_;
    std::vector<std::vector<GridBandHit>> bands_;
};
}
