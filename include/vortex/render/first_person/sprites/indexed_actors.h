#pragma once
#include "actor_poses.h"
#include "indexed_panels.h"
#include "../walls/tabulated_walls.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace vortex::sprites {

// Read poses in tie order. A pose normally samples its own 16.16 cell.
// A stored selector or fallback table can instead express a self-lit image.
// Palette replacements operate on odd logical cells after translation.
struct IndexedActor {
    IndexedActorPose pose;
    std::optional<std::uint8_t> selector{};
    std::optional<unsigned> fallbackTable{};
    std::optional<std::uint8_t> oddCellColor{};
    bool selfLit{}; // Bypass incident radiance, retain explicit indexed shade.
};
struct IndexedActorBatch {
    const Bank& bank;
    std::size_t count;
    DirectionalView directions;
    std::function<IndexedActor(std::size_t)> read;
};

// Optional oriented panels use the actor camera and primary depths. Supply
// the three 16.16 frustum slopes of SegmentView. Select in record order,
// resolve materials only for projected panels. Placements from lateFrom
// onwards are inserted last. Default order is far to near with stable ties.
struct IndexedPanelBatch {
    int leftSlope,rightSlope,rightClipDivisorSlope;
    std::size_t count;
    std::function<std::optional<IndexedPanel>(std::size_t)> select;
    std::function<IndexedPanelMaterial(std::size_t,const first_person::ProjectedSegment&)> material;
    std::size_t lateFrom=std::size_t(-1);
    std::function<bool(const MixedSurface&,const MixedSurface&)> before{};
    std::function<void(const IndexedBillboard&)> observe{};
};

struct GridObjectView {
    IndexedProjection camera;
    const std::vector<first_person::GridWallHit>& hits;
    IndexedLighting lighting;
};

// Per-view scratch. prepare() reads each actor once, selects its directional
// image, tests wall depths and emits a single mixed layer. observe sees the
// ordered projected actors (including empty anchors when panels are enabled).
// Borrow the bank and tables through any inspection of billboards(). The
// returned spans own their indices and remain valid until the next call.
// Callbacks run synchronously. Discard partial results and retry on exception.
class IndexedActorLayer {
public:
    const IndexedSpriteColumns& prepare(const GridObjectView&,const IndexedActorBatch&,
                                        const IndexedPanelBatch* panels=nullptr);
    const IndexedSpriteColumns& prepare(const IndexedProjection&,const std::vector<std::uint32_t>& depths,
                                        const IndexedLighting&,const IndexedActorBatch&,
                                        const IndexedPanelBatch* panels=nullptr);
    const std::vector<IndexedBillboard>& billboards() const { return sprites_; }
private:
    std::vector<std::uint32_t> depths_;
    std::vector<IndexedPlacement> placements_;
    struct Attributes {
        std::optional<std::uint8_t> selector;
        std::optional<unsigned> fallbackTable;
        std::optional<std::uint8_t> oddCellColor;
        bool selfLit;
    };
    std::vector<Attributes> attributes_;
    std::vector<IndexedBillboard> sprites_;
    IndexedSpriteSpans spans_;
    IndexedPanels panels_;
};
}
