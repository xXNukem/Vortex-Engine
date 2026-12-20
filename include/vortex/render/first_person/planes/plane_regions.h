#pragma once

#include "vortex/core/geometry/point.h"
#include "vortex/core/geometry/vertical_range.h"
#include "vortex/core/graphics/texture.h"
#include "vortex/render/first_person/planes/plane_renderer.h"

#include "vortex/core/geometry/region.h"
#include <cstddef>
#include <limits>
#include <optional>
#include <vector>

namespace vortex {
struct PlanarSubdivision;
struct PlanarFaces;
}

namespace vortex::planes {

using Contour = std::vector<Point>;

enum class RegionError { none, nonFinite, degenerate, selfContact, partialEdge, overlap, numericRange };

// Zero-based input indices. Edge i starts at vertex i and wraps at the last vertex.
struct RegionIssue {
    RegionError reason = RegionError::none;
    std::optional<std::size_t> region, edge, otherRegion, otherEdge;
};

struct RegionInterval {
    int begin, end;
    std::size_t region;
};

enum class FaceRegionError {
    none, invalidFace, duplicateFace, invalidGeometry, invalidBoundary, invalidIncidence, capacity, allocation
};

struct FaceRegionIssue {
    FaceRegionError reason = FaceRegionError::none;
    std::optional<std::size_t> face, edge; // Local Core indices when available.
};

// Owns an initially empty snapshot of bounded XY surfaces.
// Read concurrently with distinct outputs. Exclude all readers during replacement.
// See docs/rendering.md and tests/vortex/plane_regions.cpp for limits and examples.
class RegionSet {
public:
    // Copy and validate in input order. On failure retain the previous snapshot.
    // Shared vertices and whole edges are allowed. Clear issue on success.
    bool replace(const std::vector<Contour>& contours, RegionIssue* issue = nullptr);

    // Publish bounded faces from the same certified Core drawing in material order.
    // Copy XY only. Limit selected boundary uses before closing copies. On false
    // preserve the snapshot. See docs/rendering.md and tests/vortex/plane_regions.cpp.
    bool replaceFaces(const PlanarSubdivision& graph, const PlanarFaces& faces,
                      const std::vector<std::size_t>& order, FaceRegionIssue* issue = nullptr,
                      std::size_t maxUses = std::numeric_limits<std::size_t>::max());

    std::size_t size() const noexcept { return regions_.size(); }

    // First closed surface containing world, or nullopt for exterior/nonfinite points.
    std::optional<std::size_t> locate(Point world) const;

    // Borrowed until the next successful replace. Preserve index order.
    const std::vector<regions::Footprint>& footprints() const { return regions_; }
private:
    using Region = regions::Footprint;
    // Large planar snapshots reuse a conservative index for horizontal
    // ray crossings. A row can touch several bins. Long edges live once.
    struct IndexedEdge {
        Point a, b;
        std::size_t region, first;
    };
    struct Index {
        double base{}, extent{};
        std::vector<std::vector<IndexedEdge>> bins;
        std::vector<IndexedEdge> tall;
        std::size_t bin(double y) const;
    };
    void publish(std::vector<Region>& next);
    Index index_;
    std::vector<Region> regions_;
    friend struct RegionScratch;
};

// Immutable loans through a synchronous first_person::renderWithRegions call.
// A null texture selects the solid RGB value. A non-null texture must be valid.
struct Surface {
    const Texture* texture = nullptr;
    Rgb fallback{};
    const std::vector<std::uint8_t>* opacity = nullptr; // Optional binary texel coverage.
    bool absent = false; // No fragments or depth writes.
};

// Borrow a rectangular crop from an immutable RGB texture. It fills either
// the upper half or the complete target, behind all depth-tested geometry.
struct Backdrop {
    const Texture* texture = nullptr;
    int first{}, columns{}, rows{};
    bool full{};
    bool valid() const {
        return texture && validTexture(*texture) && first >= 0 && columns > 0 && rows > 0 &&
               columns <= texture->width - first && rows <= texture->height;
    }
};

// Resolve binary cutouts with the same world sampling in both backends.
template<class Emit>
void visitCoverage(const Surface& surface, const Row& row, int first, int past, double repeat, Emit emit) {
    if (surface.absent) return;
    if (!surface.opacity) return emit(first,past);
    const auto& image = *surface.texture;
    int begin = first;
    for (int x = first; x < past; ++x) {
        const auto texel = plane_material::coordinates(std::fma(x,row.stepX,row.x),
            std::fma(x,row.stepY,row.y),image.width,image.height,repeat);
        if (!(*surface.opacity)[std::size_t(texel.y)*image.width+texel.x]) {
            if (begin < x) emit(begin,x);
            begin = x+1;
        }
    }
    if (begin < past) emit(begin,past);
}

struct RegionMaterials {
    Surface floor, ceiling;
};

// Projected pixel centers use fma(column, step, origin) per axis. Replace output
// with sorted disjoint [begin,end) runs clipped to [0,width), before occlusion.
// Invalid row, width or numeric range returns false and clears output.
bool regionIntervals(const RegionSet& regions, const Row& row, int width,
                     std::vector<RegionInterval>& output);

} // namespace vortex::planes

namespace vortex::first_person {
// Exactly one pair per region, in the same order. Images may be shared freely.
struct RegionLayer {
    const planes::RegionSet& geometry;
    const std::vector<planes::RegionMaterials>& materials;
    // Optional absolute world Z per region in the same order. When present
    // eyeHeight and sprite Z are absolute. Supply all walls through bands,
    // leaving the opaque scene and cutout surfaces empty. Borrow unchanged
    // through synchronous renderWithRegions. See docs/variable-heights.md.
    const std::vector<VerticalRange>* elevations = nullptr;
    planes::Backdrop backdrop{};
};
} // namespace vortex::first_person

namespace vortex::planes {
using first_person::RegionLayer;
}
