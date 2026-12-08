#include "vortex/core/math/fixed_point.h"
#include "vortex/render/first_person/sprites/indexed_billboards.h"
#include "vortex/render/first_person/sprites/sprite_sampling.h"

#include "vortex/render/first_person/render_workers.h"

#include <algorithm>
#include <cstdlib>
#include <stdexcept>

namespace vortex::sprites {
namespace {
void pairedSamples(IndexedBillboard& sprite, int center, int width, int horizon,
                   const std::vector<std::uint32_t>& primary) {
    const int k = sprite.half_size;
    int source = 0;
    int error = k >= 32 ? 62 - k : 2 * k - 31;
    const auto append = [&](int x, int u) {
        if (x >= 0 && x < width && sprite.depth < primary[x])
            sprite.columns.push_back({x, u});
    };
    for (int step = 0; step < k; ++step) {
        append(center - step, 31 - source);
        append(center + 1 + step, 32 + source);
        if (k >= 32) {
            if (error >= 0) {
                ++source;
                error -= 2 * k;
            }
            error += 62;
        } else {
            ++source;
            while (error < 0) {
                ++source;
                error += 2 * k;
            }
            error += 2 * k - 62;
        }
    }
    const int halfHeight = k + 1;
    const int visible = std::min(halfHeight, horizon);
    sprite.first_row = horizon - visible;
    sprite.past_row = horizon + visible;
    for (int y = sprite.first_row; y < sprite.past_row; ++y) {
        const bool upper = y < horizon;
        const int row = upper ? horizon - 1 - y : y - horizon;
        const int offset = halfHeight < 32 ? 32 * (row + 1) / (halfHeight + 1)
                                            : (32 * (row + 1) - 1) / halfHeight;
        sprite.source_rows.push_back(upper ? 31 - offset : 32 + offset);
    }
}

void physicalSamples(IndexedBillboard& sprite, const IndexedProjection& view,
                     double z, double lateral, const std::vector<std::uint32_t>& primary) {
    const double center = (view.logicalWidth / 2 + 1.0 + view.focalPixels * lateral / z) * view.scale;
    const double half = view.sizeNumerator / z;
    const double width = 2 * half * view.scale;
    const double height = 2 * (half + 1) * view.scale;
    const double left = center - width / 2;
    const double top = (view.logicalHeight / 2) * view.scale - height / 2;
    const int end = coverageEdge(left + width, view.logicalWidth * view.scale);
    for (int x = coverageEdge(left, view.logicalWidth * view.scale); x < end; ++x)
        if (sprite.depth < primary[x])
            sprite.columns.push_back({x, sourceTexel(x, left, width, 64)});
    sprite.first_row = coverageEdge(top, view.logicalHeight * view.scale);
    sprite.past_row = coverageEdge(top + height, view.logicalHeight * view.scale);
    for (int y = sprite.first_row; y < sprite.past_row; ++y)
        sprite.source_rows.push_back(sourceTexel(y, top, height, 64));
}
}

std::optional<std::uint8_t> IndexedSpriteStyle::index(std::uint8_t source, int x, int y) const {
    if (!source) return {};
    const auto mapped = translation ? translation[source] : source;
    if (!oddCellColor) return mapped;
    if (!mapped || ((x ^ y) & 1) == 0) return {};
    return oddCellColor;
}

void prepareIndexedBillboards(
    const IndexedProjection& view, const Bank& bank, const std::vector<IndexedPlacement>& placements,
    const std::vector<std::uint32_t>& primaryDepth, const SpriteStyleResolver& style,
    std::vector<IndexedBillboard>& result) {
    if (view.scale < 1 || view.logicalWidth < 1 || view.logicalHeight < 2 ||
        view.logicalWidth > INT32_MAX / view.scale || view.logicalHeight > INT32_MAX / view.scale ||
        view.x < INT32_MIN || view.x > UINT32_MAX || view.y < INT32_MIN || view.y > UINT32_MAX ||
        std::abs(std::int64_t(view.dx)) > 65536 || std::abs(std::int64_t(view.dy)) > 65536 ||
        view.nearDepth < 1 || view.sizeNumerator < 1 || view.focalPixels < 1 ||
        view.focalPixels > 32767 || view.sizeNumerator / view.nearDepth > 32767 ||
        primaryDepth.size() != std::size_t(view.logicalWidth * view.scale))
        throw std::invalid_argument("Invalid indexed billboard projection");
    std::size_t count = 0;
    for (std::size_t i = 0; i < placements.size(); ++i) {
        const auto& object = placements[i];
        const auto dx = object.x - view.x;
        const auto dy = object.y - view.y;
        const auto depth = math::fixedFloor<65536>(dx * view.dx) + math::fixedFloor<65536>(dy * view.dy);
        if (depth < view.nearDepth || depth >= UINT32_MAX) continue;
        const int k = int(view.sizeNumerator / depth);
        if (view.scale == 1 && !k) continue;
        const auto& image = bank.images.at(object.image);
        if (image.texture.width != 64 || image.texture.height != 64 || image.indices.size() != 4096)
            throw std::invalid_argument("Expected a 64x64 index plane");
        if (count == result.size()) result.emplace_back();
        auto& sprite = result[count];
        sprite.columns.clear();
        sprite.source_rows.clear();
        sprite.image = object.image;
        sprite.depth = std::uint32_t(depth);
        sprite.half_size = k;
        sprite.style = style ? style(i, k) : IndexedSpriteStyle{};
        if (view.scale == 1) {
            const auto lateral = math::fixedFloor<65536>(dx * view.dy) - math::fixedFloor<65536>(dy * view.dx);
            const auto scaled = lateral * view.focalPixels;
            // Keep the truncation at 16 fractional bits before flooring to an
            // integer center. Splitting the quotient avoids an oversized product.
            const auto offset = scaled / depth + math::fixedFloor<65536>((scaled % depth) * 65536 / depth);
            const auto word = static_cast<std::uint16_t>(view.logicalWidth / 2 + offset);
            const int center = word < 32768 ? int(word) : int(word) - 65536;
            pairedSamples(sprite, center, view.logicalWidth, view.logicalHeight / 2, primaryDepth);
        } else {
            const double z = (double(dx) * view.dx + double(dy) * view.dy) / 65536.0;
            const double lateral = (double(dx) * view.dy - double(dy) * view.dx) / 65536.0;
            physicalSamples(sprite, view, z, lateral, primaryDepth);
        }
        if (!sprite.columns.empty()) ++count;
    }
    result.resize(count);
    std::stable_sort(result.begin(), result.end(), [](const auto& a, const auto& b) {
        return a.depth > b.depth;
    });
}

void prepareIndexedSpriteSpans(const IndexedProjection& view, const Bank& bank,
                               const std::vector<IndexedBillboard>& sprites, IndexedSpriteSpans& output) {
    auto& columns = output.columns;
    columns.resize(sprites.empty() ? 0 : view.logicalWidth * view.scale);
    for (auto& column : columns) column.clear();
    auto& runs = output.rowRuns;
    for (const auto& sprite : sprites) {
        const auto& indices = bank.images.at(sprite.image).indices;
        first_person::sampleRuns(runs, sprite.first_row, sprite.source_rows, [&](int row) {
            return sprite.style.oddCellColor && row % view.scale == 0;
        });
        for (const auto& column : sprite.columns) {
            auto& spans = columns[column.screen_x];
            for (const auto& run : runs) {
                const auto source = indices[run.source * 64 + column.source_x];
                const auto index = sprite.style.index(source, column.screen_x / view.scale,
                                                      run.begin / view.scale);
                if (index) first_person::appendConstantRun(spans, run.begin, run.end, *index);
            }
        }
    }
}

bool composeIndexedSpriteColumns(const IndexedSpriteColumns& columns,
                                 const std::array<std::uint32_t,256>& palette,
                                 first_person::RenderWorkers& workers, first_person::SpanBatch& scratch,
                                 int width, int height, std::vector<std::uint32_t>& pixels) {
    if (columns.empty()) return true;
    if (width <= 0 || columns.size() != std::size_t(width)) return false;
    scratch.reset();
    for (const auto& column : columns) scratch.appendColumn(column);
    return workers.composeVerticalSpans(pixels, width, height, scratch.columns.data(),
                                       scratch.spans.data(), scratch.spans.size(),
                                       palette.data(), palette.size());
}
}
