#include "vortex/render/first_person/sprites/indexed_billboards.h"

#include "vortex/core/math/fixed_point.h"
#include "vortex/render/first_person/render_workers.h"
#include "vortex/render/first_person/sprites/sprite_sampling.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <stdexcept>
#include <vector>

namespace vortex::sprites {
namespace {
int pairedRow(int y, int horizon, std::int64_t halfHeight) {
    const bool upper = y < horizon;
    const std::int64_t row = upper ? horizon - 1 - y : y - horizon;
    const auto phase = 32 * (row + 1);
    const int offset = int(halfHeight < 32 ? phase / (halfHeight + 1) : (phase - 1) / halfHeight);
    return upper ? 31 - offset : 32 + offset;
}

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
        sprite.source_rows.push_back(pairedRow(y,horizon,halfHeight));
    }
}

void physicalSamples(IndexedBillboard& sprite, const IndexedProjection& view,
                     double z, double lateral, const std::vector<std::uint32_t>& primary) {
    // Truncate in logical coordinates before scaling, even for an odd viewport.
    const int logicalCenter = view.logicalWidth / 2;
    const int horizon = (view.logicalHeight / 2) * view.scale;
    const double center = (logicalCenter + 1.0 + view.focalPixels * lateral / z) * view.scale;
    const double half = view.sizeNumerator / z;
    const double width = 2 * half * view.scale;
    const double height = 2 * (half + 1) * view.scale;
    const double left = center - width / 2;
    const double top = horizon - height / 2;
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
    prepareIndexedBillboards(view,bank,placements,primaryDepth,style,result,false);
}

void prepareIndexedBillboards(
    const IndexedProjection& view, const Bank& bank, const std::vector<IndexedPlacement>& placements,
    const std::vector<std::uint32_t>& primaryDepth, const SpriteStyleResolver& style,
    std::vector<IndexedBillboard>& result,bool retainEmpty) {
    if (view.scale < 1 || view.logicalWidth < 1 || view.logicalHeight < 2 ||
        view.logicalWidth > INT32_MAX / view.scale || view.logicalHeight > INT32_MAX / view.scale ||
        view.x < INT32_MIN || view.x > UINT32_MAX || view.y < INT32_MIN || view.y > UINT32_MAX ||
        std::abs(std::int64_t(view.dx)) > 65536 || std::abs(std::int64_t(view.dy)) > 65536 ||
        view.nearDepth < 1 || view.sizeNumerator < 1 || view.focalPixels < 1 ||
        view.focalPixels > 32767 || view.sizeNumerator / view.nearDepth > 32767 ||
        primaryDepth.size() != std::size_t(view.logicalWidth) * std::size_t(view.scale))
        throw std::invalid_argument("Invalid indexed billboard projection");
    std::size_t count = 0;
    for (std::size_t i = 0; i < placements.size(); ++i) {
        const auto& object = placements[i];
        const auto dx = object.x - view.x;
        const auto dy = object.y - view.y;
        const auto projected = math::projectFixed16(dx, dy, view.dx, view.dy);
        const auto depth = projected.depth;
        if (depth < view.nearDepth || depth >= UINT32_MAX) continue;
        const int k = int(view.sizeNumerator / depth);
        if (view.scale == 1 && !k && !retainEmpty) continue;
        const auto& image = bank.images.at(object.image);
        if (image.texture.width != 64 || image.texture.height != 64 || image.indices.size() != 4096)
            throw std::invalid_argument("Expected a 64x64 index plane");
        if (count == result.size()) result.emplace_back();
        auto& sprite = result[count];
        sprite.columns.clear();
        sprite.source_rows.clear();
        sprite.image = object.image;
        sprite.placement = i;
        sprite.depth = std::uint32_t(depth);
        sprite.half_size = k;
        sprite.style = style ? style(i, k) : IndexedSpriteStyle{};
        const auto scaled = projected.lateral * view.focalPixels;
        // Keep the truncation at 16 fractional bits before flooring to an
        // integer center. Splitting the quotient avoids an oversized product.
        const auto offset = scaled / depth + math::fixedFloor<65536>((scaled % depth) * 65536 / depth);
        const auto word = static_cast<std::uint16_t>(view.logicalWidth / 2 + offset);
        sprite.logicalCenter = word < 32768 ? int(word) : int(word) - 65536;
        if (view.scale == 1) {
            pairedSamples(sprite, sprite.logicalCenter, view.logicalWidth, view.logicalHeight / 2, primaryDepth);
        } else {
            const double z = (double(dx) * view.dx + double(dy) * view.dy) / 65536.0;
            const double lateral = (double(dx) * view.dy - double(dy) * view.dx) / 65536.0;
            physicalSamples(sprite, view, z, lateral, primaryDepth);
        }
        if (retainEmpty || !sprite.columns.empty()) ++count;
    }
    result.resize(count);
    std::stable_sort(result.begin(), result.end(), [](const auto& a, const auto& b) {
        return a.depth > b.depth;
    });
}

void prepareIndexedSprites(const IndexedProjection& view,const Bank& bank,
        const std::vector<IndexedPlacement>& placements,const std::vector<std::uint32_t>& primaryDepth,
        const IndexedLighting& lighting,std::vector<IndexedBillboard>& scratch,
        IndexedSpriteSpans& output,const SpriteStyleResolver& resolve) {
    prepareIndexedBillboards(view,bank,placements,primaryDepth,[&](std::size_t i,int size) {
        if (resolve) return resolve(i,size);
        const auto& p=placements[i];
        return IndexedSpriteStyle::shaded(lighting.at(int(math::fixedFloor<65536>(p.x)),
                                                     int(math::fixedFloor<65536>(p.y)),size));
    },scratch);
    prepareIndexedSpriteSpans(view,bank,scratch,output);
}

void prepareIndexedSpriteSpans(const IndexedProjection& view, const Bank& bank,
                               const std::vector<IndexedBillboard>& sprites, IndexedSpriteSpans& output) {
    auto& columns = output.columns;
    columns.resize(sprites.empty() ? 0 : view.logicalWidth * view.scale);
    for (auto& column : columns) column.clear();
    for (const auto& sprite : sprites) appendIndexedSpriteSpans(view,bank,sprite,output);
}

void appendIndexedSpriteSpans(const IndexedProjection& view, const Bank& bank,
                              const IndexedBillboard& sprite, IndexedSpriteSpans& output) {
    auto& runs = output.rowRuns;
    auto& columns = output.columns;
    const auto& indices = bank.images.at(sprite.image).indices;
    first_person::sampleRuns(runs, sprite.first_row, sprite.source_rows, [&](int row) {
        return sprite.style.oddCellColor && row % view.scale == 0;
    });
    for (const auto& column : sprite.columns) {
        auto& spans = columns[column.screen_x];
        for (const auto& run : runs) {
            const auto offset = run.source * 64 + column.source_x;
            const auto source = indices[offset];
            auto index = sprite.style.index(source, column.screen_x / view.scale, run.begin / view.scale);
            if (!index) continue;
            const bool emit = sprite.style.emission && sprite.style.emission[offset];
            first_person::appendConstantRun(spans, run.begin, run.end, emit ? source : *index,
                                            emit ? 0 : sprite.style.incident(run.source));
        }
    }
}

void appendIndexedColumn64(const std::uint8_t* indices,const IndexedSpriteStyle& style,int x,
                           int horizon,int scale,int k,double half,std::vector<first_person::VerticalSpan>& out) {
    // The native sampler includes one extra row even for the largest half-size.
    const auto nativeHalf = std::int64_t(k) + 1;
    const int first = scale == 1 ? horizon - int(std::min<std::int64_t>(horizon, nativeHalf))
                                 : coverageEdge(horizon - half, 2 * horizon);
    const int past = scale == 1 ? 2 * horizon - first : coverageEdge(horizon + half, 2 * horizon);
    for (int y = first; y < past; ++y) {
        const int row = scale == 1 ? pairedRow(y, horizon, nativeHalf)
                                   : sourceTexel(y, horizon - half, 2 * half, 64);
        const auto index = style.index(indices[row], x / scale, y / scale);
        if (index) {
            const bool emit = style.emission && style.emission[row];
            first_person::appendConstantRun(out, y, y + 1, emit ? indices[row] : *index,
                                            emit ? 0 : style.incident(row));
        }
    }
}

namespace {
const std::uint8_t* splitColumn(const std::uint8_t* image,int u,IndexedSplit64 split,
                                std::array<std::uint8_t,64>& shifted) {
    if (u < 0 || u >= 64 || split.horizontal < 0 || split.horizontal > 32 ||
        split.vertical < 0 || split.vertical > 32)
        throw std::invalid_argument("Indexed split coordinates");
    if (split.empty()) return nullptr;
    if (!image) throw std::invalid_argument("Missing opening image");

    const bool low = u < 32;
    const int source = low ? u + split.horizontal : u - split.horizontal;
    if (low ? source >= 32 + int(split.shareCenterColumn) : source < 32)
        return nullptr;

    const auto* column = image + 64 * source;
    if (split.vertical) {
        const int length = 32 - split.vertical;
        std::copy_n(column + split.vertical, length, shifted.begin());
        std::fill(shifted.begin() + length, shifted.end() - length, 0);
        std::copy_n(column + 32, length, shifted.end() - length);
        column = shifted.data();
    }
    return column;
}
}

void sampleOpeningImage(Image& image,const std::uint8_t* source,const std::array<Rgb,256>& palette,
                        const OpeningPose& pose,bool shareCenter) {
    if (!source) throw std::invalid_argument("Missing opening image");
    const auto split=openingSplit(pose,shareCenter);
    image.texture.width=image.texture.height=64;
    image.indices.resize(4096);
    image.texture.pixels.resize(4096);
    std::array<std::uint8_t,64> shifted;
    for (int u=0;u<64;++u) {
        const auto* column=splitColumn(source,u,split,shifted);
        for (int v=0;v<64;++v) {
            const auto id = column ? column[v] : std::uint8_t{0};
            image.indices[v*64+u]=id;
            image.texture.pixels[v*64+u]=palette[id];
        }
    }
}

void OpeningImage::appendGroup(Bank& bank,std::size_t image,const OpeningGroups& groups,
                               std::size_t leaf,std::vector<Instance>& output,bool shareCenter,
                               double z,double height) {
    const auto& group=groups.at(leaf);
    const auto offset=groups.cell(leaf).fullOffset;
    for (auto id:group.leaves) if (groups.bound(id)) {
        const auto other=groups.cell(id).fullOffset;
        if (other.x!=offset.x || other.y!=offset.y)
            throw std::invalid_argument("Incompatible shared opening displacements");
    }
    const auto pose=group.pose(offset);
    present(bank,image,pose,shareCenter);
    if (split_.empty()) return;
    for (auto id:group.leaves) if (groups.bound(id)) {
        const auto p=groups.cell(id).center();
        output.push_back({p.x,p.y,z,height,image});
    }
}

void appendSplitIndexedColumn64(const std::uint8_t* image, int u, IndexedSplit64 split,
                                const IndexedSpriteStyle& style, int x, int horizon, int scale,
                                int k, double physicalHalfHeight,
                                std::vector<first_person::VerticalSpan>& out) {
    std::array<std::uint8_t,64> shifted;
    const auto* column=splitColumn(image,u,split,shifted);
    if (!column) return;
    auto tint = style;
    std::array<std::uint8_t, 64> mask;
    if (style.emission) tint.emission = splitColumn(style.emission, u, split, mask);
    appendIndexedColumn64(column, tint, x, horizon, scale, k, physicalHalfHeight, out);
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
