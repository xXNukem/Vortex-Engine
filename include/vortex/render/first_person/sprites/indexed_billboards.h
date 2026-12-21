#pragma once
#include "vortex/core/geometry/opening_groups.h"
#include "vortex/core/graphics/indexed_lighting.h"

#include "vortex/render/first_person/sprites/sprite_types.h"
#include "vortex/render/first_person/vertical_spans.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <stdexcept>
#include <vector>

namespace vortex::first_person { class RenderWorkers; }

namespace vortex::sprites {

// Positions are in 1/65536 cells. The camera accepts signed or unsigned
// 32-bit raw coordinates. Placements accept signed coordinates. The normalized
// fixed-point forward basis defines depth. Positive lateral is (dy, -dx).
// focalPixels and sizeNumerator/depth are in logical pixels. Both are positive.
// The signed-word sampler supports up to 32767 pixels of focal distance and
// projected half-size. Dimensions after scaling fit in int. The native horizon
// and projection center use the integer halves of the logical dimensions.
struct IndexedProjection {
    std::int64_t x, y;
    std::int32_t dx, dy;
    int logicalWidth, logicalHeight, scale;
    int focalPixels, sizeNumerator, nearDepth;
};

struct IndexedPlacement {
    std::int32_t x, y;
    std::size_t image;
};

struct IndexedSpriteStyle {
    const std::uint8_t* translation{}; // Optional borrowed 256-byte table.
    std::optional<std::uint8_t> oddCellColor; // Replace nonzero translated samples on odd logical cells.

    std::uint32_t gain{}; // Packed incident RGB for this billboard or panel column.
    std::optional<IndexedBillboardLight> vertical{};
    const std::uint8_t* emission{};
    std::uint32_t incident(unsigned row) const {
        if (!vertical) return gain;
        if (row < 32) return SpanLight{vertical->top, vertical->middle}.sample(row, 33);
        return SpanLight{vertical->middle, vertical->bottom}.sample(row - 32, 32);
    }
    static IndexedSpriteStyle shaded(IndexedShade shade,std::optional<std::uint8_t> odd={}) {
        return {shade.translation,odd};
    }

    // Source index zero always preserves the destination. Ordinary translated
    // zero is a visible palette entry. Coordinates are logical pixel indices.
    std::optional<std::uint8_t> index(std::uint8_t source, int x, int y) const;
};

struct IndexedColumn {
    int screen_x, source_x;
};
struct IndexedBillboard {
    std::size_t image;
    std::uint32_t depth;
    int half_size, first_row, past_row;
    IndexedSpriteStyle style;
    std::vector<IndexedColumn> columns;
    std::vector<int> source_rows;
    std::size_t placement{}; // Input ordinal, preserved across sorting.
    int logicalCenter{}; // Signed native pixel center before clipping, independent of output scale.
};

using SpriteStyleResolver = std::function<IndexedSpriteStyle(std::size_t placement, int halfSize)>;

// Indexed-only 64x64 images need no RGB storage. Scale one uses a signed-word
// center and symmetric source cursors with half-width k and half-height k+1.
// Larger scales use physical pixel centers on unclipped fractional axes.
// Nearest wall depth wins ties. Accepted placements are stable far-to-near.
// Resolves styles synchronously in placement order after the near test.
// Invalid projection or visible image data throws. Reuse output across calls;
// discard any partial result on failure. An empty resolver uses identity.
// Keep images and selected translations immutable through column preparation.
void prepareIndexedBillboards(
    const IndexedProjection&, const Bank&, const std::vector<IndexedPlacement>&,
    const std::vector<std::uint32_t>& primaryDepth, const SpriteStyleResolver&,
    std::vector<IndexedBillboard>& output);

// As above, retaining depth-accepted placements with empty coverage as ordering
// anchors for hosts that interleave other surface types before rasterization.
void prepareIndexedBillboards(const IndexedProjection&, const Bank&, const std::vector<IndexedPlacement>&,
    const std::vector<std::uint32_t>&, const SpriteStyleResolver&, std::vector<IndexedBillboard>&,
    bool retainEmpty);

using IndexedSpriteColumns = std::vector<std::vector<first_person::VerticalSpan>>;

struct IndexedSpriteSpans {
    IndexedSpriteColumns columns;
    std::vector<first_person::SampleRun> rowRuns;
};

// Reuse output storage between frames. Convert the output of prepareIndexedBillboards, using the same view and bank,
// to backend-independent constant palette-index spans. Empty means no coverage.
void prepareIndexedSpriteSpans(const IndexedProjection&, const Bank&,
                               const std::vector<IndexedBillboard>&, IndexedSpriteSpans& output);

// Project and compose the entire ordered batch. The default resolver uses
// the placement's signed 16.16 cell and native projected height. The optional
// resolver can instead supply a stored selector, live translation or mask.
// Sources are borrowed through return. Reuse scratch and output between calls.
void prepareIndexedSprites(const IndexedProjection&,const Bank&,const std::vector<IndexedPlacement>&,
    const std::vector<std::uint32_t>& primaryDepth,const IndexedLighting&,
    std::vector<IndexedBillboard>& scratch,IndexedSpriteSpans& output,
    const SpriteStyleResolver& resolve={});

// Append one prepared placement at its position in a mixed draw list. The caller
// initializes output.columns to the physical width and keeps the bank immutable.
void appendIndexedSpriteSpans(const IndexedProjection&, const Bank&, const IndexedBillboard&,
                              IndexedSpriteSpans& output);

// Append a borrowed 64-index texture column about the viewport horizon. A native
// column uses paired rows of integer half-height k+1; a physical column samples
// pixel centers at the supplied fractional half-height (including the extra row).
// Source zero preserves earlier spans. Translation precedes any style override.
// Caller owns and serializes the output column. See vortex_sprite_sampling.
void appendIndexedColumn64(const std::uint8_t* indices, const IndexedSpriteStyle&, int x,
                           int horizon, int scale, int k, double physicalHalfHeight,
                           std::vector<first_person::VerticalSpan>& output);

// Outward displacement of the two halves on each texture axis, in texels
// (0..32). A shared center column lets the lower-U half also sample U=32.
struct IndexedSplit64 {
    int horizontal{}, vertical{};
    bool shareCenterColumn{};
    bool retracted{}; // Explicit endpoint, even for an unshifted/animated image.
    bool empty() const { return retracted || horizontal==32 || vertical==32; }
};

// Convert a sampled opening to the 64-texel split used by both ordered
// indexed columns and standard masked billboards. Fully open leaves vanish,
// including the shared centre column. Offsets are measured in texels.
inline IndexedSplit64 openingSplit(const OpeningPose& pose,bool shareCenter=false) {
    if (!(pose.offset.x>=0 && pose.offset.x<=32 && pose.offset.y>=0 && pose.offset.y<=32))
        throw std::invalid_argument("Invalid indexed opening offset");
    return {int(pose.offset.x),int(pose.offset.y),shareCenter && !pose.passable,pose.passable};
}

// Sample a column-major keyed panel into a row-major sprite image. The
// caller supplies the 4096 indices, RGB palette and placement anchors.
// Render-only scratch; the simulation and its sampled phase remain immutable.
void sampleOpeningImage(Image&,const std::uint8_t* source,const std::array<Rgb,256>& palette,
                        const OpeningPose&,bool shareCenter=false);

// A retained opening image for standard scenes. Configure once with a pinned
// 64x64 source and palette. Present any number of times per simulation tick.
// Call invalidate() after editing the source or palette. Revisions are tracked
// per slot, so multiple openings can share one bank without evicting each other.
class OpeningImage {
public:
    OpeningImage(const std::array<std::uint8_t,4096>& source,const std::array<Rgb,256>& palette)
        : source_(source),palette_(palette) {}
    void invalidate() { revision_=0; }
    void present(Bank& bank,std::size_t index,const OpeningPose& pose,bool shareCenter=false) {
        const auto split=openingSplit(pose,shareCenter);
        if (revision_==bank.imageRevision(index) && index==index_ && split.horizontal==split_.horizontal &&
            split.vertical==split_.vertical && split.shareCenterColumn==split_.shareCenterColumn &&
            split.retracted==split_.retracted) return;
        sampleOpeningImage(bank.editImage(index),source_.data(),palette_,pose,shareCenter);
        split_=split;
        index_=index;
        revision_=bank.imageRevision(index);
    }
    // Sample one shared image and append cell-centred billboards in link
    // order, skipping passive links and retracted groups. All driven leaves
    // must use the same displacement and a configured cell. Coordinates,
    // elevation and height are in cells. As for present(), serialize changes
    // to the borrowed bank and keep the sources alive through the last call.
    void appendGroup(Bank& bank,std::size_t image,const OpeningGroups& groups,std::size_t leaf,
                     std::vector<Instance>& output,bool shareCenter=false,double z=0,double height=1);
private:
    const std::array<std::uint8_t,4096>& source_;
    const std::array<Rgb,256>& palette_;
    std::uint64_t revision_{};
    std::size_t index_{};
    IndexedSplit64 split_{};
};

// As appendIndexedColumn64, sampling column u (0..63) of a borrowed,
// column-major 64x64 image. Split in source space before scaling and clipping.
// Uncovered texels preserve earlier spans. See vortex_sprite_sampling.
void appendSplitIndexedColumn64(const std::uint8_t* image, int u, IndexedSplit64 split,
                                const IndexedSpriteStyle&, int x, int horizon, int scale,
                                int k, double physicalHalfHeight,
                                std::vector<first_person::VerticalSpan>& output);

// Compose a prepared batch onto a packed RGBA frame. The caller serializes the
// worker pool and can reuse scratch across draws. False signals invalid spans.
bool composeIndexedSpriteColumns(const IndexedSpriteColumns&, const std::array<std::uint32_t,256>& palette,
                                 first_person::RenderWorkers&, first_person::SpanBatch& scratch,
                                 int width, int height, std::vector<std::uint32_t>& pixels);
}
