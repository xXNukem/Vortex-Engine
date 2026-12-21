#include "plane_pass.h"
#include <vortex/render/first_person/ray_lighting.h>

#include "../../worker_pool.h"

#include "plane_sampling.h"
#include "region_scratch.h"
#include "elevation_rows.h"

#include <vortex/core/graphics/color.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

namespace vortex::planes {
namespace {
constexpr int blockWidth = 32;

struct CoverageBlock {
    int outerBegin, outerEnd;
    int innerBegin, innerEnd;

    enum class Visibility { Visible, Hidden, Mixed };

    Visibility visibility(int y) const
    {
        if (y < outerBegin || y >= outerEnd) return Visibility::Visible;
        if (y >= innerBegin && y < innerEnd) return Visibility::Hidden;
        return Visibility::Mixed;
    }
};

template <bool CheckCoverage, bool Lit>
void renderSpan(std::uint32_t* pixels, int begin, int end, int y, const Row& row,
                Surface surface, const plane_material::Sampling& sampling,
                const std::pair<int, int>* coverage, bool fixedPoint, unsigned guard,unsigned gain,
                std::uint64_t u, std::uint64_t v, std::uint64_t du, std::uint64_t dv,
                const first_person::RayLighting* light)
{
    if (!surface.texture) {
        const auto color = scaleLight(surface.fallback, gain);
        const auto packed = packOpaqueRgb(color.r, color.g, color.b);
        if constexpr (CheckCoverage) {
            for (int x = begin; x < end; ++x) {
                if (y < coverage[x].first || y >= coverage[x].second) pixels[x] = packed;
            }
        } else {
            std::fill(pixels + begin, pixels + end, packed);
        }
        return;
    }
    const auto& texture = *surface.texture;
    // Unsigned arithmetic reproduces one accumulator addition for every skipped column.
    u += std::uint64_t(begin) * du;
    v += std::uint64_t(begin) * dv;
    const auto* source = texture.pixels.data();
    for (int x = begin; x < end; ++x, u += du, v += dv) {
        if constexpr (CheckCoverage) {
            if (y >= coverage[x].first && y < coverage[x].second) continue;
        }
        plane_material::Texel uv;
        if (fixedPoint && std::uint32_t(u + guard) > 2 * guard &&
                          std::uint32_t(v + guard) > 2 * guard) {
            uv = {int((u >> 32) & 127), int((v >> 32) & 127)};
        } else {
            uv = plane_material::coordinates(row.x + x * row.stepX, row.y + x * row.stepY,
                                             texture.width, texture.height, sampling);
        }
        auto rgb = source[uv.y * std::size_t(texture.width) + uv.x];
        if (gain!=255) rgb=scaleLight(rgb,gain);
        const auto color = packOpaqueRgb(rgb.r, rgb.g, rgb.b);
        if constexpr (Lit) {
            const auto rgbGain = light->plane(row.x + x * row.stepX, row.y + x * row.stepY, row.ceiling);
            const auto peak=light->planeEmission(row.ceiling);
            pixels[x] = peak && std::max({rgb.r,rgb.g,rgb.b})>=peak ? color : light->resolve(color,rgbGain);
        } else pixels[x] = color;
    }
}

void renderRow(std::uint32_t* pixels, int width, int y, const Row& row, int left, int right,
               Surface surface, const plane_material::Sampling& sampling,
               const std::pair<int, int>* coverage, const std::vector<CoverageBlock>& blocks,SceneLighting lighting,
               const first_person::RayLighting* light = nullptr)
{
    // A 32.32 texel accumulator leaves
    // less than one low bit of truncation error per column (including origin).
    // Keep both axes inside the material sampler's normal coordinate range.
    const bool fixedPoint = surface.texture && surface.texture->width == 128 &&
        surface.texture->height == 128 && width <= 8192 &&
        std::abs(row.x) + width * std::abs(row.stepX) < sampling.fastPathLimit &&
        std::abs(row.y) + width * std::abs(row.stepY) < sampling.fastPathLimit;
    constexpr double fixedUnit = 0x1p32; // 32 fractional bits per texel
    const double scale = sampling.texelsPerUnit * fixedUnit;
    const auto fixed = [scale](double v) { return std::uint64_t(std::int64_t(v * scale)); };
    std::uint64_t u = 0, v = 0, du = 0, dv = 0;
    if (fixedPoint) {
        u = fixed(row.x);
        v = fixed(row.y);
        du = fixed(row.stepX);
        dv = fixed(row.stepY);
        if (row.stepX == 0 || row.stepY == 0) {
            // Sample constant axes once, including exact seams.
            const auto uv = plane_material::coordinates(row.x, row.y, 128, 128, sampling);
            if (row.stepX == 0) u = (std::uint64_t(uv.x) << 32) + 0x80000000u;
            if (row.stepY == 0) v = (std::uint64_t(uv.y) << 32) + 0x80000000u;
        }
    }
    // In low-word units, width + 1 covers accumulated truncation.
    // Another 16 covers double rounding and the sampler's 1e-9 texel guard.
    const unsigned guard = unsigned(width) + 16;
    const auto draw=[&](int begin,int end,bool check) {
        visitLightSpans(row,begin,end,lighting,[&](int first,int past,unsigned gain) {
            const auto run = [&](auto lit) {
                if (check)
                    renderSpan<true,decltype(lit)::value>(pixels,first,past,y,row,surface,sampling,coverage,
                                                          fixedPoint,guard,gain,u,v,du,dv,light);
                else
                    renderSpan<false,decltype(lit)::value>(pixels,first,past,y,row,surface,sampling,coverage,
                                                           fixedPoint,guard,gain,u,v,du,dv,light);
            };
            if (light) run(std::true_type{});
            else run(std::false_type{});
        });
    };
    if (blocks.empty()) {
        draw(left,right,false);
        return;
    }
    int begin = left;
    const auto pastBlock = 1 + (std::size_t(right) - 1) / blockWidth;
    for (std::size_t i = std::size_t(left) / blockWidth; i < pastBlock;) {
        using Visibility = CoverageBlock::Visibility;
        const auto visibility = blocks[i].visibility(y);
        do {
            ++i;
        } while (i < pastBlock && blocks[i].visibility(y) == visibility);
        const int end = i == pastBlock ? right : int(i) * blockWidth;
        if (visibility!=Visibility::Hidden) draw(begin,end,visibility==Visibility::Mixed);
        begin = end;
    }
}
} // namespace

std::optional<Row> projectRow(const CameraPose& camera, const Projection& p, int y)
{
    if (p.width <= 0 || p.height <= 0 || !std::isfinite(p.focal) ||
        p.focal <= 0 || y < 0 || y >= p.height) return std::nullopt;
    const double offset = y + 0.5 - p.height * 0.5;
    if (std::abs(offset) < 1e-9) return std::nullopt; // Pixel center exactly on the horizon.
    const bool ceiling = offset < 0;
    const double elevation = ceiling ? p.ceilingHeight - p.eyeHeight : p.eyeHeight;
    if (elevation <= 0) return std::nullopt;
    const double depth = elevation * p.focal / std::abs(offset);
    if (!std::isfinite(depth)) return std::nullopt;
    const double side = (0.5 - p.width * 0.5) / p.focal;
    const double forwardX = std::cos(camera.angle), forwardY = std::sin(camera.angle);
    const double step = depth / p.focal;
    return Row{camera.x + depth * (forwardX + forwardY * side),
               camera.y + depth * (forwardY - forwardX * side),
               forwardY * step, -forwardX * step, depth, ceiling};
}

bool renderPass(std::vector<std::uint32_t>& pixels, const CameraPose& camera,
                const Projection& p, const PlaneBank* materials, const RegionLayer* regions, double repeatPeriod,
                const std::vector<std::pair<int, int>>* wallCoverage, detail::WorkerPool* pool, double* depth)
{
    if (p.width <= 0 || p.height <= 0 || pixels.size() != std::size_t(p.width) * p.height) return false;
    if (wallCoverage && wallCoverage->size() != std::size_t(p.width)) return false;
    if (!(repeatPeriod > 0.0) || !std::isfinite(repeatPeriod)) return false;
    if (regions && regions->geometry.size() == 0) return true;
    const auto sampling = plane_material::makeSampling(repeatPeriod);
    std::vector<CoverageBlock> blocks;
    if (wallCoverage) {
        blocks.reserve(1 + (p.width - 1) / blockWidth);
        for (int begin = 0; begin < p.width;) {
            const int end = begin + std::min(blockWidth, p.width - begin);
            // The envelope excludes empty intervals. The intersection includes
            // them so one uncovered column prevents rejecting the whole block.
            CoverageBlock block{p.height, 0, 0, p.height};
            for (int x = begin; x < end; ++x) {
                const auto [top, bottom] = (*wallCoverage)[x];
                block.innerBegin = std::max(block.innerBegin, top);
                block.innerEnd = std::min(block.innerEnd, bottom);
                if (top < bottom) {
                    block.outerBegin = std::min(block.outerBegin, top);
                    block.outerEnd = std::max(block.outerEnd, bottom);
                }
            }
            blocks.push_back(block);
            begin = end;
        }
    }
    const auto* coverage = wallCoverage ? wallCoverage->data() : nullptr;
    const auto rowsPerTask = std::max<std::size_t>(4, 16384 / p.width);
    std::atomic<bool> valid{true};
    detail::forRanges(pool, p.height, rowsPerTask, [&](std::size_t begin, std::size_t end) {
        if (depth && regions && regions->elevations) {
            ElevationRows rows(*regions,p.eyeHeight);
            for (int y = int(begin); y < int(end); ++y) {
                const auto offset = std::size_t(y)*p.width;
                auto* z = depth + offset;
                const auto emit = [&](const Row& row, RegionInterval span, double) {
                    const auto& pair = regions->materials[span.region];
                    const auto& surface = row.ceiling ? pair.ceiling : pair.floor;
                    visitCoverage(surface,row,span.begin,span.end,repeatPeriod,[&](int firstPixel,int endPixel) {
                    int x = firstPixel;
                    while (x < endPixel) {
                        while (x < endPixel && z[x] <= row.depth) ++x;
                        const int first = x;
                        while (x < endPixel && z[x] > row.depth) z[x++] = row.depth;
                        if (x != first)
                            renderRow(pixels.data()+offset,p.width,y,row,first,x,
                                      surface,sampling,nullptr,blocks,p.lighting());
                    }
                    });
                };
                if (!rows.visit(camera,p,y,emit)) {
                    valid.store(false,std::memory_order_relaxed);
                    return;
                }
            }
            return;
        }
        RegionScratch scratch;
        std::vector<RegionInterval> intervals;
        for (int y = int(begin); y < int(end); ++y) {
            const auto row = projectRow(camera, p, y);
            if (!row) {
                if (regions && !(p.height % 2 && y == p.height / 2)) {
                    valid.store(false, std::memory_order_relaxed);
                    return;
                }
                continue;
            }
            auto* target = pixels.data() + std::size_t(y) * p.width;
            if (!regions) {
                const auto& texture = plane_material::select(*materials, row->ceiling);
                if (validTexture(texture))
                    renderRow(target, p.width, y, *row, 0, p.width, {&texture}, sampling,
                              coverage, blocks, p.lighting(), p.radiance);
                continue;
            }
            if (!scratch.intervals(regions->geometry, *row, p.width, intervals)) {
                valid.store(false, std::memory_order_relaxed);
                return;
            }
            for (const auto& span : intervals) {
                const auto& pair = regions->materials[span.region];
                const auto& surface = row->ceiling ? pair.ceiling : pair.floor;
                visitCoverage(surface,*row,span.begin,span.end,repeatPeriod,[&](int a,int b) {
                    renderRow(target,p.width,y,*row,a,b,surface,sampling,coverage,blocks,p.lighting());
                });
            }
        }
    });
    return valid.load(std::memory_order_relaxed);
}

void render(std::vector<std::uint32_t>& pixels, const CameraPose& camera,
            const Projection& p, const PlaneBank& materials, double repeatPeriod,
            const std::vector<std::pair<int, int>>* wallCoverage)
{
    renderPass(pixels, camera, p, &materials, nullptr, repeatPeriod, wallCoverage, nullptr);
}

} // namespace vortex::planes
