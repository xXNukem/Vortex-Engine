#include "vortex/render/first_person/sprites/sprite_renderer.h"
#include <vortex/render/first_person/ray_lighting.h>

#include "../../worker_pool.h"
#include "sprite_pass.h"
#include "sprite_projection.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

#ifdef VORTEX_RENDER_PROFILE
#include "render_profile.h"
#define VORTEX_PROBE(phase, ...) \
    (::vortex::render_profile::probe<::vortex::render_profile::phase>([&] { return (__VA_ARGS__); }))
#define VORTEX_WORK(counter, n) (::vortex::render_profile::work[::vortex::render_profile::counter] += (n))
#else
#define VORTEX_MEASURE(phase)
#define VORTEX_PROBE(phase, ...) (__VA_ARGS__)
#define VORTEX_WORK(counter, n)
#endif

namespace vortex::sprites {
std::uint32_t Projection::gain(const Instance& object) const {
    unsigned rgb = 0;
    if (radiance) {
        if (!object.selfLit) rgb = radiance->point(object.x, object.y, object.z);
        else if (radiance->exposure()) rgb = IndexedRadiance::unit & 0xffffffu;
    }
    return (rgb << 8) | lighting().sample(object.x, object.y);
}

IndexedBillboardLight Projection::vertical(const Instance& object, const Image& image) const {
    if (!radiance) return {};
    if (object.selfLit || object.height <= 0 || image.texture.height <= 1) {
        const auto rgb = gain(object) >> 8;
        return {rgb,rgb,rgb};
    }
    const auto at = [&](double row) {
        const auto offset = double(image.anchorY)/image.texture.height-row;
        return radiance->point(object.x,object.y,object.z+(object.flipY?-offset:offset)*object.height);
    };
    return {at(.06),at(.5),at(.94)};
}

namespace {
unsigned rowGain(const IndexedBillboardLight& light, int row, int height, unsigned base) {
    const auto y = unsigned(row)*2;
    const auto last = unsigned(height-1);
    const auto rgb = y <= last ? SpanLight{light.top,light.middle}.sample(y,height)
                               : SpanLight{light.middle,light.bottom}.sample(y-last,height);
    return (rgb << 8) | base;
}

using projection_detail::Bounds;
using projection_detail::sampleAxis;

struct Occluder {
    int x0 = 0, x1 = 0, y0 = 0, y1 = 0;
    double depth = 0;
    std::size_t area = 0;
};

struct Run { int begin, end, u; };

constexpr std::size_t spriteWorkPerTask = 32768;
constexpr std::size_t spriteRowsPerTask = 8;

std::size_t rasterGrain(std::size_t rows, std::size_t work)
{
    const auto tasks = std::max<std::size_t>(1, work / spriteWorkPerTask);
    return std::max(spriteRowsPerTask, 1 + (rows - 1) / tasks);
}

void buildRuns(std::vector<Run>& runs, const Instance& object, const Image& image,
               const Rectangle& rect, Bounds bounds, const double* limit)
{
    VORTEX_MEASURE(SpriteRuns);
    const auto width = image.texture.width;
    const auto first = runs.size();
    for (int x = bounds.x0; x < bounds.x1; ++x) {
        // Earlier sprites can only decrease depth, so the wall gate holds for every row.
        if (limit && VORTEX_PROBE(SpriteColumnGate, rect.depth >= limit[x])) {
            VORTEX_WORK(WallColumns, 1);
            continue;
        }
        const int u = sampleAxis(x, rect.left, rect.width, width, object.flipX, object.grid.columns);
        if (runs.size() != first && runs.back().end == x && runs.back().u == u)
            runs.back().end = x + 1;
        else
            runs.push_back({x, x + 1, u});
    }
}

bool hidden(const Image& image, const Rectangle& rect, Bounds bounds, Occluder& occluder)
{
    const auto [x0, x1, y0, y1] = bounds;
    if (x0 >= occluder.x0 && x1 <= occluder.x1 &&
        y0 >= occluder.y0 && y1 <= occluder.y1 && rect.depth >= occluder.depth) {
        VORTEX_WORK(HiddenRects, 1);
        return true;
    }
    const auto area = std::size_t(x1 - x0) * (y1 - y0);
    // An opaque sprite caps live depth throughout its clipped rectangle.
    // Failed depth tests (including the wall gate) already satisfy the cap.
    if (area > image.indices.size() && area >= occluder.area &&
        (occluder.area == 0 || rect.depth <= occluder.depth) &&
        std::find(image.indices.begin(), image.indices.end(), 0) == image.indices.end())
        occluder = {x0, x1, y0, y1, rect.depth, area};
    return false;
}

// Borrow the texel. With a by-value Rgb, Apple Clang 21 scaled all three channels even at full brightness.
std::uint32_t litTexel(const Rgb& texel, unsigned gain, const first_person::RayLighting* light, unsigned peak) {
    const auto color = (gain & 255) == 255 ? texel : scaleLight(texel, gain & 255);
    if (light && !(peak && std::max({texel.r,texel.g,texel.b}) >= peak)) return light->resolve(packOpaqueRgb(color.r,color.g,color.b),gain >> 8);
    return VORTEX_PROBE(SpriteTexel, packOpaqueRgb(color.r, color.g, color.b));
}

template<bool noNaN, bool overlaySpriteAtEqualDepth = false>
void raster(std::vector<std::uint32_t>& pixels, std::vector<double>& depth,
            const Instance& object, const Image& image, const Rectangle& rect,
            const Projection& projection, const IndexedBillboardLight& vertical, unsigned base,
            int y0, int y1, const Run* runs, std::size_t runCount)
{
    const auto& texture = image.texture;
    const double objectDepth = rect.depth;
    const bool flipY = object.flipY;
    VORTEX_MEASURE(SpriteRaster);
    for (int y = y0; y < y1; ++y) {
        const auto row = std::size_t(y) * projection.width;
        auto* rowDepth = depth.data() + row;
        auto* rowPixels = pixels.data() + row;
        const int v = sampleAxis(y, rect.top, rect.height, texture.height, flipY, object.grid.rows);
        const auto gain=projection.radiance ? rowGain(vertical,v,texture.height,base) : base;
        const auto textureRow = std::size_t(v) * texture.width;
        for (std::size_t i = 0; i < runCount; ++i) {
            const auto& run = runs[i];
            const auto source = textureRow + run.u;
            if (VORTEX_PROBE(SpriteTexel, image.indices[source] == 0)) {
                VORTEX_WORK(TransparentPixels, run.end - run.begin);
                continue;
            }
            const auto color = litTexel(texture.pixels[source], gain, projection.radiance, object.emissionPeak);
            int x = run.begin;
            if constexpr (noNaN && !overlaySpriteAtEqualDepth) {
                // Classify four pixels of the same opaque texel before writing.
                // Uniform blocks need one decision and mixed blocks reuse the mask.
                constexpr int blockWidth = 4;
                constexpr unsigned fullMask = (1u << blockWidth) - 1;
                for (; run.end - x >= blockWidth; x += blockWidth) {
                    const unsigned mask = VORTEX_PROBE(SpriteGate,
                        unsigned(!(objectDepth >= rowDepth[x])) |
                        (unsigned(!(objectDepth >= rowDepth[x + 1])) << 1) |
                        (unsigned(!(objectDepth >= rowDepth[x + 2])) << 2) |
                        (unsigned(!(objectDepth >= rowDepth[x + 3])) << 3));
                    VORTEX_WORK(DepthTests, blockWidth);
                    if (mask == 0) {
                        VORTEX_WORK(DepthRejects, blockWidth);
                        continue;
                    }
                    if (mask == fullMask) {
                        VORTEX_PROBE(SpriteWrite, (std::fill_n(rowPixels + x, blockWidth, color),
                                                  std::fill_n(rowDepth + x, blockWidth, objectDepth)));
                        VORTEX_WORK(Stores, blockWidth);
                        continue;
                    }
                    for (int lane = 0; lane < blockWidth; ++lane) {
                        if ((mask & (1u << lane)) == 0) {
                            VORTEX_WORK(DepthRejects, 1);
                            continue;
                        }
                        VORTEX_WORK(Stores, 1);
                        VORTEX_PROBE(SpriteWrite, (rowPixels[x + lane] = color,
                                                  rowDepth[x + lane] = objectDepth));
                    }
                }
            }
            for (; x < run.end; ++x) {
                VORTEX_WORK(DepthTests, 1);
                if (VORTEX_PROBE(SpriteGate, objectDepth >= rowDepth[x])) {
                    VORTEX_WORK(DepthRejects, 1);
                    if constexpr (!overlaySpriteAtEqualDepth) {
                        continue;
                    } else {
                        if (VORTEX_PROBE(SpriteGate,
                            objectDepth - rowDepth[x] > projection_detail::coincidentDepthTolerance ||
                            !projection.columnDepthLimit ||
                            rowDepth[x] >= projection.columnDepthLimit[x])) continue;
                        VORTEX_WORK(Stores, 1);
                        VORTEX_PROBE(SpriteWrite, rowPixels[x] = color);
                        continue;
                    }
                }
                VORTEX_WORK(Stores, 1);
                VORTEX_PROBE(SpriteWrite, rowPixels[x] = color);
                if constexpr (noNaN) {
                    VORTEX_PROBE(SpriteWrite, rowDepth[x] = objectDepth);
                } else {
                    // Unordered depth accepts color and retains its original bits.
                    if (VORTEX_PROBE(SpriteGate, objectDepth < rowDepth[x]))
                        VORTEX_PROBE(SpriteWrite, rowDepth[x] = objectDepth);
                }
            }
        }
    }
}

bool drawImpact(std::vector<std::uint32_t>& pixels, std::vector<double>& depth,
                const Instance& object, const Image& image, const Rectangle& rect,
                const Projection& projection, Bounds bounds, detail::WorkerPool* pool)
{
    const auto vertical=projection.vertical(object,image);
    const auto base=projection.lighting().sample(object.x,object.y);
    const auto& texture = image.texture;
    const auto plane = projection_detail::impactPlane(image, rect, projection, [&](int x, int y) {
        return depth[std::size_t(y) * projection.width + x];
    });
    if (!plane) return false;
    const bool flipX = object.flipX;
    const bool flipY = object.flipY;
    VORTEX_MEASURE(SpriteRaster);
    const auto rows = std::size_t(bounds.y1 - bounds.y0);
    const auto work = std::size_t(bounds.x1 - bounds.x0) * rows;
    detail::forRanges(pool, rows, rasterGrain(rows, work), [&](std::size_t begin, std::size_t end) {
        for (int y = bounds.y0 + int(begin); y < bounds.y0 + int(end); ++y) {
            const int v = sampleAxis(y, rect.top, rect.height, texture.height, flipY);
            const auto gain=projection.radiance ? rowGain(vertical,v,texture.height,base) : base;
            for (int x = bounds.x0; x < bounds.x1; ++x) {
                const auto target = std::size_t(y) * projection.width + x;
                const double inverse = plane->inverseAt(x);
                if (inverse<=0) continue;
                const double expected=1.0/inverse;
                // Reject a foreground object or a different wall plane.
                VORTEX_WORK(DepthTests, 1);
                if (VORTEX_PROBE(SpriteGate, !std::isfinite(depth[target]) ||
                    std::abs(depth[target] - expected) > plane->tolerance(expected))) {
                    VORTEX_WORK(DepthRejects, 1);
                    continue;
                }
                const int u = sampleAxis(x, rect.left, rect.width, texture.width, flipX);
                const auto source = std::size_t(v) * texture.width + u;
                if (VORTEX_PROBE(SpriteTexel, image.indices[source] == 0)) {
                    VORTEX_WORK(TransparentPixels, 1);
                    continue;
                }
                VORTEX_WORK(Stores, 1);
                const auto color = litTexel(texture.pixels[source], gain, projection.radiance, object.emissionPeak);
                VORTEX_PROBE(SpriteWrite, (pixels[target] = color,
                                           depth[target] = std::min(depth[target], rect.depth)));
            }
        }
    });
    return true;
}
} // namespace

std::optional<Rectangle> project(const Instance& object, const Image& image,
                               const CameraPose& camera, const Projection& p)
{
    if (!validMaskedImage(image) || p.width <= 0 || p.height <= 0 || p.focal <= 0 ||
        !std::isfinite(object.width) || object.width < 0 ||
        !std::isfinite(object.height) || object.height <= 0) return std::nullopt;
    const double dx = object.x - camera.x, dy = object.y - camera.y;
    const double c = std::cos(camera.angle), s = std::sin(camera.angle);
    const double depth = dx * c + dy * s;
    if (!std::isfinite(depth) || depth < 0.01) return std::nullopt;
    const auto& grid = object.grid;
    if (grid.columns || grid.rows) {
        const auto valid = [](const std::vector<int>* axis, int size) {
            return axis && !axis->empty() && axis->size() <= std::numeric_limits<int>::max() &&
                   std::all_of(axis->begin(), axis->end(), [size](int i) { return i >= 0 && i < size; });
        };
        if (object.wallImpact || object.maxProjectedPixels || !valid(grid.columns, image.texture.width) ||
            !valid(grid.rows, image.texture.height)) return std::nullopt;
        const int centerX = p.width / 2, centerY = p.height / 2;
        return Rectangle{double(centerX) + grid.left, double(centerY) + grid.top,
                         double(grid.columns->size()), double(grid.rows->size()), depth};
    }
    double scale = object.height * p.focal / (depth * image.texture.height);
    double horizontal = object.width > 0 ? object.width * p.focal / (depth * image.texture.width) : scale;
    if (!std::isfinite(scale) || !std::isfinite(horizontal)) return std::nullopt;
    if (object.maxProjectedPixels) {
        const double maxPixels = std::max(1.0, double(object.maxProjectedPixels) * p.height / p.referenceHeight);
        if (object.width > 0) {
            const auto ratio = std::min(1., maxPixels / std::max(image.texture.width * horizontal,
                                                                  image.texture.height * scale));
            horizontal *= ratio;
            scale *= ratio;
        } else {
            scale = std::min(scale, maxPixels / std::max(image.texture.width, image.texture.height));
            horizontal = scale;
        }
    }
    const double anchorX = projection_detail::displayedAnchor(image.texture.width, image.anchorX, object.flipX);
    const double anchorY = projection_detail::displayedAnchor(image.texture.height, image.anchorY, object.flipY);
    const double left = p.width * 0.5 + (dx * s - dy * c) * p.focal / depth - anchorX * horizontal;
    const double top = p.height * 0.5 - (object.z - p.eyeHeight) * p.focal / depth - anchorY * scale;
    const double width = image.texture.width * horizontal;
    const double height = image.texture.height * scale;
    if (!std::isfinite(left) || !std::isfinite(top) || !std::isfinite(width) || !std::isfinite(height) ||
        width <= 0 || height <= 0) return std::nullopt;
    return Rectangle{left, top, width, height, depth};
}

namespace {
struct Draw {
    const Instance* object;
    const Image* image;
    Rectangle rect;
    int y0, y1;
    std::size_t firstRun, runCount;
    IndexedBillboardLight vertical;
    unsigned base;
};

template<bool noNaN>
void rasterDraw(std::vector<std::uint32_t>& pixels, std::vector<double>& depth,
                const Projection& projection, const Draw& draw, const Run* runs, int y0, int y1)
{
    if (noNaN && draw.object->overlaySpriteAtEqualDepth)
        raster<true, true>(pixels, depth, *draw.object, *draw.image, draw.rect,
                           projection, draw.vertical, draw.base, y0, y1, runs + draw.firstRun, draw.runCount);
    else
        raster<noNaN>(pixels, depth, *draw.object, *draw.image, draw.rect,
                      projection, draw.vertical, draw.base, y0, y1, runs + draw.firstRun, draw.runCount);
}

template<bool noNaN>
void renderLayer(std::vector<std::uint32_t>& pixels, std::vector<double>& depth,
                 const Bank& bank, const std::vector<Instance>& objects, const CameraPose& camera,
                 const Projection& projection, detail::WorkerPool* pool)
{
    if (projection.width <= 0 || projection.height <= 0 ||
        pixels.size() != std::size_t(projection.width) * projection.height ||
        depth.size() != pixels.size()) return;

    Occluder occluder;
    std::vector<Run> runs;
    std::array<Draw, 128> draws;
    std::size_t drawCount = 0;
    std::size_t work = 0;
    int top = projection.height, bottom = 0;
    const auto flush = [&] {
        if (!drawCount) return;
        // Bands own complete rows of both buffers. Each sees the original order.
        // Dispatch only over rows touched by this batch.
        const auto rows = std::size_t(bottom - top);
        detail::forRanges(pool, rows, rasterGrain(rows, work), [&](std::size_t begin, std::size_t end) {
            // Keep repeatedly tested color and Z rows close in cache.
            constexpr int pixelsPerTile = 65536;
            const int tileRows = drawCount > 1 ? std::max(16, pixelsPerTile / projection.width)
                                              : int(end - begin);
            const int endRow = top + int(end);
            for (int bandTop = top + int(begin); bandTop < endRow;) {
                const int bandBottom = bandTop + std::min(tileRows, endRow - bandTop);
                for (std::size_t i = 0; i < drawCount; ++i) {
                    const auto& draw = draws[i];
                    const int y0 = std::max(draw.y0, bandTop);
                    const int y1 = std::min(draw.y1, bandBottom);
                    if (y0 >= y1) continue;
                    rasterDraw<noNaN>(pixels, depth, projection, draw, runs.data(), y0, y1);
                }
                bandTop = bandBottom;
            }
        });
        runs.clear();
        drawCount = work = 0;
        top = projection.height;
        bottom = 0;
    };

    for (const auto& object : objects) {
        if (object.image >= bank.images.size()) continue;
        const auto& image = bank.images[object.image];
        const auto rectangle = [&] {
            VORTEX_MEASURE(SpriteProject);
            return project(object, image, camera, projection);
        }();
        if (!rectangle) continue;
        VORTEX_WORK(Projected, 1);
        const auto bounds = [&] {
            VORTEX_MEASURE(SpriteClip);
            return projection_detail::clip(*rectangle, projection);
        }();
        const auto [x0, x1, y0, y1] = bounds;
        if (bounds.empty()) {
            VORTEX_WORK(EmptyRect, 1);
            continue;
        }
        // Every band needs the same live wall slope as seen by this impact in sprite order.
        if (object.wallImpact) {
            flush();
            if (drawImpact(pixels, depth, object, image, *rectangle, projection, bounds, pool)) continue;
        }
        if (noNaN && !object.overlaySpriteAtEqualDepth &&
            hidden(image, *rectangle, bounds, occluder)) continue;

        const auto first = runs.size();
        const auto* wallLimit = noNaN ? projection.columnDepthLimit : nullptr;
        // A run must never merge across sprite boundaries.
        const auto capacity = std::min(x1 - x0, image.texture.width);
        if (runs.capacity() < first + capacity)
            runs.reserve(std::max(first + capacity, runs.capacity() * 2));
        buildRuns(runs, object, image, *rectangle, bounds, wallLimit);
        const auto count = runs.size() - first;
        if (!count) {
            VORTEX_WORK(HiddenRects, 1);
            continue;
        }
        const Draw draw{&object, &image, *rectangle, y0, y1, first, count,
                        projection.vertical(object,image),projection.lighting().sample(object.x,object.y)};
        if (!pool) {
            rasterDraw<noNaN>(pixels, depth, projection, draw, runs.data(), y0, y1);
            runs.clear();
            continue;
        }
        draws[drawCount++] = draw;
        std::size_t columns = 0;
        for (std::size_t i = first; i < runs.size(); ++i) columns += runs[i].end - runs[i].begin;
        const auto rows = std::size_t(y1 - y0);
        // A fully transparent texture only tests one index per run. This
        // estimate controls scheduling and leaves the raster and S02 unchanged.
        if (columns * rows >= spriteWorkPerTask && image.indices.size() <= 4096 &&
            std::all_of(image.indices.begin(), image.indices.end(), [](auto index) { return index == 0; }))
            columns = count;
        work += columns * rows;
        top = std::min(top, y0);
        bottom = std::max(bottom, y1);
        if (drawCount == draws.size()) flush();
    }
    flush();
}
} // namespace

void render(std::vector<std::uint32_t>& pixels, std::vector<double>& depth,
            const Bank& bank, const std::vector<Instance>& objects, const CameraPose& camera,
            const Projection& projection, DepthInput depthInput)
{
    if (depthInput == DepthInput::NoNaN)
        renderLayer<true>(pixels, depth, bank, objects, camera, projection, nullptr);
    else
        renderLayer<false>(pixels, depth, bank, objects, camera, projection, nullptr);
}

void renderPass(std::vector<std::uint32_t>& pixels, std::vector<double>& depth,
                const Bank& bank, const std::vector<Instance>& objects, const CameraPose& camera,
                const Projection& projection, detail::WorkerPool* pool)
{
    renderLayer<true>(pixels, depth, bank, objects, camera, projection, pool);
}
} // namespace vortex::sprites
