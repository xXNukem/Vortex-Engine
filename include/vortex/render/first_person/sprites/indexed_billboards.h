#pragma once

#include "vortex/render/first_person/sprites/sprite_types.h"
#include "vortex/render/first_person/vertical_spans.h"

#include <array>
#include <functional>
#include <optional>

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

using IndexedSpriteColumns = std::vector<std::vector<first_person::VerticalSpan>>;

struct IndexedSpriteSpans {
    IndexedSpriteColumns columns;
    std::vector<first_person::SampleRun> rowRuns;
};

// Reuse output storage between frames. Convert the output of prepareIndexedBillboards, using the same view and bank,
// to backend-independent constant palette-index spans. Empty means no coverage.
void prepareIndexedSpriteSpans(const IndexedProjection&, const Bank&,
                               const std::vector<IndexedBillboard>&, IndexedSpriteSpans& output);

// Compose a prepared batch onto a packed RGBA frame. The caller serializes the
// worker pool and can reuse scratch across draws. False signals invalid spans.
bool composeIndexedSpriteColumns(const IndexedSpriteColumns&, const std::array<std::uint32_t,256>& palette,
                                 first_person::RenderWorkers&, first_person::SpanBatch& scratch,
                                 int width, int height, std::vector<std::uint32_t>& pixels);
}
