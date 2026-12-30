#include "vortex/render/first_person/scene_renderer.h"
#include <vortex/render/first_person/ray_lighting.h>

#include "../worker_pool.h"
#include "regional_work.h"
#include "decals/decal_pass.h"
#include "planes/plane_pass.h"
#include "postprocess/fisheye_pass.h"
#include "raycast/grid_query.h"
#include "sprites/sprite_pass.h"
#include "walls/masked_walls.h"
#include "walls/wall_rows.h"
#include "vortex/core/graphics/texture.h"
#include "vortex/render/first_person/planes/plane_regions.h"
#include "vortex/render/first_person/render_workers.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <memory>
#include <stdexcept>
#include <thread>
#include <vector>

#ifdef VORTEX_RENDER_PROFILE
#include "render_profile.h"
#else
#define VORTEX_MEASURE(phase)
#endif

#ifdef __APPLE__
#include <cstring>
#endif

namespace vortex::first_person {
namespace {
// Select timing once per view, keeping clock checks out of the untimed column loop.
template <bool Enabled>
class Sample {
public:
    Sample(const Timing& timing, Stage stage)
        : timing_(timing), stage_(stage), start_(Enabled ? timing.now() : 0) {}
    ~Sample()
    {
        if constexpr (Enabled) timing_.sample(timing_.context, stage_, timing_.now() - start_);
    }

private:
    const Timing& timing_;
    Stage stage_;
    std::uint64_t start_;
};

template <bool Timed, bool ParallelGrid = false, typename Visitor>
bool walkColumns(const View& view, Visitor visit, const Timing& timing, int begin, int end)
{
    const auto& p = view.projection;
    const Point origin{view.camera.x, view.camera.y};
    double backtrack = 0;
    {
        VORTEX_MEASURE(Rays);
        const Sample<Timed> sample(timing, Stage::Rays);
        if (view.grid) backtrack = view.grid->backtrack(origin);
    }

    const auto cast = [&](int column) {
        VORTEX_MEASURE(Rays);
        const auto direction = columnRay(p, column);
        const Sample<Timed> sample(timing, Stage::Rays);
        if (!view.grid) return castPreparedSceneRay(view.scene, direction);
        if constexpr (ParallelGrid)
            return detail::GridQuery::cast(*view.grid, view.scene, origin, direction, backtrack);
        else
            return view.grid->cast(view.scene, origin, direction, backtrack);
    };
    const auto emit = [&](int column, const RayHit& hit) {
        if (!std::isfinite(hit.distance)) return true;
        const auto projected = [&] {
            VORTEX_MEASURE(Projection);
            return view.project(hit);
        }();
        return visit(column, hit, projected);
    };
    if (!view.pairedEdges || !view.wallRows || p.width < 4 || p.width > 32768 || p.width % 4 ||
        !(std::abs(2 * p.focal - p.width) < 1e-8)) {
        for (int column = begin; column < end; ++column)
            if (!emit(column, cast(column))) return false;
        return true;
    }

    // Keep both lanes for reuse at the next column. Each worker reads its
    // own halo. Never feed resolved hits back into the raw window.
    const int reach = view.extendedPairEdges ? 4 : 2;
    std::array<RayHit, 9> window{};
    for (int x = std::max(0, begin - reach); x < std::min(p.width, begin + reach); ++x)
        window[x % window.size()] = cast(x);
    for (int column = begin; column < end; ++column) {
        if (column + reach < p.width) window[(column + reach) % window.size()] = cast(column + reach);
        auto hit = window[column % window.size()];
        if (!std::isfinite(hit.distance)) continue;
        const auto height = [&](const RayHit& source) {
            const auto profile = view.wallRows(view.wallBaseContext, source);
            return wall_detail::edgeHeight(profile, p.width, source.segmentPosition,
                                           view.wallHeight * p.focal, column);
        };
        // Near to far on each side. Right ties advance, left ties do not.
        for (int offset = 2; offset <= reach; offset += 2) {
            for (const int neighbor : {column - offset, column + offset}) {
                if (neighbor < 0 || neighbor >= p.width) continue;
                const auto& other = window[neighbor % window.size()];
                if (other.type == hit.type || !std::isfinite(other.distance)) continue;
                const double current = height(hit);
                if (current < 0 || (current == 0 && !view.extendedPairEdges)) continue;
                const double alternative = height(other);
                if (alternative <= 0 || alternative < current) continue;
                if (alternative == current && (!view.extendedPairEdges || neighbor < column)) continue;
                hit = other;
                hit.sampleColumn = column;
            }
        }
        if (!emit(column, hit)) return false;
    }
    return true;
}

bool drawMaskedWalls(const View& view, const SceneStyle& style, std::vector<std::uint32_t>& pixels,
                     RenderBuffers& buffers, detail::WorkerPool* pool) {
    const auto& p = view.projection;
    if (p.width <= 0 || p.height <= 0 || pixels.size() != std::size_t(p.width) * p.height ||
        buffers.depth.size() != pixels.size() || buffers.wallDepthColumns.size() != std::size_t(p.width))
        return false;

    std::atomic<bool> valid{true};
    detail::forRanges(pool, p.width, 32, [&](std::size_t begin, std::size_t end) {
        const auto draw = [&](int x, const RayHit& hit, const ProjectedColumn& projection,
                              const WallSample& sample, const std::vector<VerticalSpan>& runs) {
            const double gain = wallLightGain(view, x, hit);
            for (const auto& run : runs) {
                wall_detail::rasterizeRows(pixels, p.width, x, run.begin, run.end, projection, sample.texture,
                                           sample.textureX, sample.color, view.wallAttenuation, gain);
                for (int y = run.begin; y < run.end; ++y)
                    buffers.depth[std::size_t(y) * p.width + x] = hit.distance;
            }
            return true;
        };
        if (!wall_detail::visitMasked(view, style, buffers.wallDepthColumns, int(begin), int(end), draw))
            valid.store(false, std::memory_order_relaxed);
    });
    return valid.load(std::memory_order_relaxed);
}

} // namespace

bool validRegionalInputs(const View& view, const SceneStyle& style, const planes::RegionLayer& regions) {
    const auto& p = view.projection;
    const auto positive = [](double value) { return value > 0 && std::isfinite(value); };
    if (p.width <= 0 || p.height <= 0 || (style.layerCount && !style.layers) ||
        !std::isfinite(view.camera.x) || !std::isfinite(view.camera.y) || !std::isfinite(view.camera.angle) ||
        !std::isfinite(p.forwardX) || !std::isfinite(p.forwardY) ||
        std::abs(std::hypot(p.forwardX, p.forwardY) - 1) > 8 * std::numeric_limits<double>::epsilon() ||
        !positive(p.plane) || !positive(p.focal) || !positive(view.planeAndSpriteFocal) ||
        !positive(view.wallHeight) || !std::isfinite(p.eyeHeight) ||
        (!regions.elevations && (!positive(p.eyeHeight) || p.eyeHeight >= view.wallHeight)) ||
        !positive(view.spriteReferenceHeight) ||
        style.planes || !positive(style.planeRepeat) || regions.geometry.size() != regions.materials.size())
        return false;

    if (regions.elevations) {
        if (regions.elevations->size() != regions.geometry.size() || std::abs(p.eyeHeight) > 1048576 ||
            !view.scene.walls.empty() || !view.scene.dynamicSurfaces.empty() || view.grid ||
            (style.decals && !style.decals->empty()) ||
            (style.maskedWalls && !style.maskedWalls->surfaces.empty())) return false;
        for (auto space : *regions.elevations) if (!space.valid()) return false;
    }
    if (style.maskedWalls && style.maskedWalls->bands) {
        if (!regions.elevations || !style.wallMaterial) return false;
        for (const auto& band : *style.maskedWalls->bands) {
            if (!VerticalRange{band.bottom,band.top}.valid() || (band.masked && !style.maskedWalls->mask))
                return false;
        }
    }
    // Test the nearest possible wall with the rasterizer's own depth clamp.
    const auto nearest = projectWall(p.height, p.focal, p.eyeHeight, view.wallHeight, 0);
    if (!std::isfinite(nearest.unclippedBottom - nearest.unclippedTop)) return false;
    if (regions.backdrop.texture && !regions.backdrop.valid()) return false;
    for (const auto& pair : regions.materials) {
        for (auto surface : {pair.floor,pair.ceiling}) {
            if (surface.texture && !validTexture(*surface.texture)) return false;
            if (surface.opacity && (!surface.texture ||
                surface.opacity->size() != surface.texture->pixels.size())) return false;
        }
    }
    if (style.maskedWalls && !style.maskedWalls->surfaces.empty() &&
        (!style.maskedWalls->mask || !style.wallMaterial)) return false;
    for (std::size_t i = 0; i < style.layerCount; ++i) {
        const auto& layer = style.layers[i];
        if (bool(layer.bank) != bool(layer.objects)) return false;
    }
    if (style.decals && style.decalMaterialCount) {
        for (const auto& mark : *style.decals) {
            if (mark.visible && mark.material < style.decalMaterialCount &&
                (mark.surface == effects::Surface::Floor || mark.surface == effects::Surface::Ceiling))
                return false;
        }
    }
    return true;
}

namespace {
template <bool Timed>
bool renderScene(const View& view, const SceneStyle& style, std::vector<std::uint32_t>& pixels,
                 RenderBuffers& buffers, const Timing& timing, detail::WorkerPool* pool = nullptr,
                 const planes::RegionLayer* regions = nullptr)
{
    const auto& p = view.projection;
    if (p.width <= 0 || p.height <= 0) return false;

    const bool elevated = regions && regions->elevations;
    if (view.radiance && (regions || style.maskedWalls || view.wallBase || view.wallRows)) return false;
    if (!elevated && style.maskedWalls && style.maskedWalls->bands) return false;
    const bool requiresDepth = elevated || style.layerCount != 0 || style.maskedWalls;
    const bool requiresDecals = style.decals && !style.decals->empty() && style.decalMaterialCount;
    if (requiresDecals && !style.decalMaterials) return false;
    if (style.layerCount && !style.layers) return false;
    if (regions) {
        const auto limit = requiresDepth ? std::min(pixels.max_size(), buffers.depth.max_size())
                                         : pixels.max_size();
        if (std::size_t(p.width) > limit / std::size_t(p.height) || !validRegionalInputs(view, style, *regions)) return false;
    }
    const bool requiresCoverage = style.planes || regions || requiresDecals;
    auto& depth = buffers.depth;
    {
        VORTEX_MEASURE(Setup);
        pixels.resize(std::size_t(p.width) * p.height);
        fillBackground(pixels, p.width, p.height, style.ceilingColor, style.floorColor);
        if (regions && regions->backdrop.texture) {
            const auto& b = regions->backdrop;
            const auto rows = b.full ? p.height : p.height - p.height/2;
            detail::forRanges(pool,rows,16,[&](std::size_t first, std::size_t past) {
                for (auto y = first; y < past; ++y) {
                    const auto v = (2*y+1)*b.rows/(2u*rows);
                    const auto* line = b.texture->pixels.data()+v*b.texture->width+b.first;
                    for (int x = 0; x < p.width; ++x) {
                        auto c = line[(2ull*x+1)*b.columns/(2u*p.width)];
                        pixels[y*p.width+x] = packOpaqueRgb(c.r,c.g,c.b);
                    }
                }
            });
        }
    }
    if (requiresDepth) {
        VORTEX_MEASURE(Depth);
        VORTEX_MEASURE(DepthInit);
        depth.resize(pixels.size());
        // The first row holds the nearest wall distance until all walls are drawn.
        std::fill_n(depth.begin(), p.width, std::numeric_limits<double>::infinity());
    }

    if (requiresCoverage) {
        VORTEX_MEASURE(Setup);
        buffers.wallCoverage.assign(std::size_t(p.width), {p.height, 0});
    }
    buffers.wallLight.clear();
    if (view.radiance && requiresDecals) buffers.wallLight.resize(p.width);
    if (requiresDecals) {
        buffers.wallDepthColumns.assign(std::size_t(p.width),
            std::numeric_limits<double>::infinity());
    }

    const auto drawWall = [&](int column, const RayHit& hit, const ProjectedColumn& projected) {
        const auto material = [&] {
            VORTEX_MEASURE(Material);
            return style.wallMaterial ? style.wallMaterial(style.wallContext, hit) : WallSample{};
        }();
        const Sample<Timed> sample(timing, Stage::Walls);
        const auto rows = [&] {
            VORTEX_MEASURE(Walls);
            return rasterizeWallColumn(pixels, p.width, p.height, column, hit.distance,
                                       projected, material.texture, material.textureX, material.color, nullptr,
                                       view.wallAttenuation,wallLightGain(view,column,hit));
        }();
        if (view.radiance && rows.first < rows.second && hit.surfaceIndex != UINT32_MAX) {
            const auto& light = *view.radiance;
            const auto coord = light.wall(view.scene, hit);
            const auto scale = 1. / (projected.unclippedBottom - projected.unclippedTop);
            if (requiresDecals) buffers.wallLight[column] = {coord.face, coord.u, projected.unclippedTop, scale};
            for (int y = rows.first; y < rows.second; ++y) {
                auto& pixel = pixels[std::size_t(y) * p.width + column];
                const auto v = 1 - (y + .5 - projected.unclippedTop) * scale;
                pixel = light.resolve(pixel, light.map().radiance(coord.face, coord.u, v));
            }
        }
        if (requiresDepth) {
            VORTEX_MEASURE(Depth);
            depth[column] = hit.distance;
        }
        if (requiresCoverage) buffers.wallCoverage[column] = rows;
        if (requiresDecals) buffers.wallDepthColumns[column] = hit.distance;
        return true;
    };
    if (elevated) {
        buffers.wallDepthColumns.assign(p.width,std::numeric_limits<double>::infinity());
    } else if (pool && p.width > 64) {
        detail::forRanges(pool, p.width, 64, [&](std::size_t begin, std::size_t end) {
            walkColumns<Timed, true>(view, drawWall, timing, int(begin), int(end));
        });
    } else {
        walkColumns<Timed>(view, drawWall, timing, 0, p.width);
    }

    if (requiresDepth) {
        VORTEX_MEASURE(Depth);
        VORTEX_MEASURE(DepthExpand);
        const Sample<Timed> sample(timing, Stage::Walls);
        const auto rowsPerTask = std::max<std::size_t>(4, 32768 / p.width);
        detail::forRanges(pool, p.height - 1, rowsPerTask, [&](std::size_t begin, std::size_t end) {
            for (auto row = begin; row < end; ++row)
                std::copy_n(depth.data(), p.width, depth.data() + (row + 1) * p.width);
        });
    }

    if (elevated && style.maskedWalls && !drawMaskedWalls(view,style,pixels,buffers,pool)) return false;
    if (style.planes || regions) {
        VORTEX_MEASURE(Planes);
        const Sample<Timed> sample(timing, Stage::Planes);
        const planes::Projection projection{p.width, p.height, view.planeAndSpriteFocal, p.eyeHeight,
                                            view.wallHeight, view.light, view.lightField, view.radiance};
        const bool ok = planes::renderPass(pixels, view.camera, projection, style.planes, regions,
                                           style.planeRepeat, elevated ? nullptr : &buffers.wallCoverage,
                                           pool, elevated ? depth.data() : nullptr);
        if (regions && !ok) return false;
    }

    const Sample<Timed> sample(timing, Stage::Sprites);
    if (requiresDecals) {
        decals::renderPass(view, *style.decals, style.decalMaterials,
                           style.decalMaterialCount, pixels,
                           buffers.wallDepthColumns, buffers.wallCoverage, pool, &buffers.stains,buffers.wallLight.data());
    }
    if (requiresDepth) {
        // Decals already consumed these immutable wall depths.
        if (!requiresDecals && !elevated) {
            VORTEX_MEASURE(Depth);
            VORTEX_MEASURE(DepthColumns);
            buffers.wallDepthColumns.assign(depth.data(), depth.data() + p.width);
        }
        if (!elevated && style.maskedWalls && !drawMaskedWalls(view, style, pixels, buffers, pool)) return false;
        VORTEX_MEASURE(Sprites);
        sprites::Projection projection{p.width, p.height, view.planeAndSpriteFocal, p.eyeHeight,
                                             buffers.wallDepthColumns.data(), view.spriteReferenceHeight,
                                             view.light, view.lightField, view.radiance};
        for (std::size_t i = 0; i < style.layerCount; ++i) {
            const auto& layer = style.layers[i];
            if (!layer.bank || !layer.objects) continue;
            if (style.observeLayer) style.observeLayer(style.layerContext, i, false, pixels);
            projection.radiance = layer.selfLit ? nullptr : view.radiance;
            sprites::renderPass(pixels, depth, *layer.bank, *layer.objects, view.camera, projection, pool);
            if (style.observeLayer) style.observeLayer(style.layerContext, i, true, pixels);
        }
    }

    VORTEX_MEASURE(Fisheye);
    return !style.fisheye || detail::FisheyePass::apply(*style.fisheye, pixels, p.width, p.height, pool);
}

} // namespace

// Internal GPU preparation ranges use the same per-thread ray scratch
// as CPU rendering, never the single-caller StaticRayGrid scratch.
bool visitWallRange(const View& view, ColumnVisitor visitor, void* context, int begin, int end)
{
    const auto visit = [&](int x, const RayHit& hit, const ProjectedColumn& column) {
        return visitor(context, x, hit, column);
    };
    return walkColumns<false, true>(view, visit, {}, begin, end);
}

bool visitWallColumns(const View& view, ColumnVisitor visitor, void* context, Timing timing)
{
    const auto visit = [&](int column, const RayHit& hit, const ProjectedColumn& projected) {
        return visitor(context, column, hit, projected);
    };
    if (timing.now && timing.sample) return walkColumns<true>(view, visit, timing, 0, view.projection.width);
    return walkColumns<false>(view, visit, timing, 0, view.projection.width);
}

void fillBackground(std::vector<std::uint32_t>& pixels, int width, int height,
                    std::uint32_t ceiling, std::uint32_t floor)
{
    const auto upperPixels = std::size_t(height / 2 + height % 2) * width;
#ifdef __APPLE__
    // Preserve the bulk fill used by SDL on Darwin, including in Debug builds.
    if (pixels.empty()) return;
    memset_pattern4(pixels.data(), &ceiling, upperPixels * sizeof(ceiling));
    memset_pattern4(pixels.data() + upperPixels, &floor,
                    (pixels.size() - upperPixels) * sizeof(floor));
#else
    std::fill_n(pixels.begin(), upperPixels, ceiling);
    std::fill(pixels.begin() + upperPixels, pixels.end(), floor);
#endif
}

bool render(const View& view, const SceneStyle& style, std::vector<std::uint32_t>& pixels,
            RenderBuffers& buffers, Timing timing)
{
    if (timing.now && timing.sample) return renderScene<true>(view, style, pixels, buffers, timing);
    return renderScene<false>(view, style, pixels, buffers, timing);
}

bool renderWithRegions(const View& view, const SceneStyle& style, const planes::RegionLayer& regions,
                       std::vector<std::uint32_t>& pixels, RenderBuffers& buffers, Timing timing) {
    if (timing.now && timing.sample)
        return renderScene<true>(view, style, pixels, buffers, timing, nullptr, &regions);
    return renderScene<false>(view, style, pixels, buffers, timing, nullptr, &regions);
}

std::size_t LayerCapture::differences(const std::vector<std::uint32_t>& a,const std::vector<std::uint32_t>& b) {
    if (a.size()!=b.size()) throw std::invalid_argument("Different frame sizes");
    std::size_t count=0;
    for (std::size_t i=0;i<a.size();++i) count+=a[i]!=b[i];
    return count;
}

void LayerCapture::bind(SceneStyle& style,std::size_t layer) {
    layer_=layer;
    before.clear();
    changed=0;
    style.layerContext=this;
    style.observeLayer=[](void* context,std::size_t index,bool after,const auto& pixels) {
        auto& self=*static_cast<LayerCapture*>(context);
        if (index!=self.layer_) return;
        if (!after) self.before=pixels;
        else self.changed=differences(self.before,pixels);
    };
}

std::size_t LayerCapture::projected(const View& view,const SpriteLayer& layer) {
    if (!layer.bank || !layer.objects) return 0;
    const auto& p=view.projection;
    const sprites::Projection projection{p.width,p.height,view.planeAndSpriteFocal,p.eyeHeight,nullptr,
                                         view.spriteReferenceHeight};
    std::size_t count=0;
    for (const auto& object:*layer.objects) {
        if (object.image>=layer.bank->images.size()) continue;
        const auto bounds=sprites::project(object,layer.bank->images[object.image],view.camera,projection);
        if (bounds && bounds->left<p.width && bounds->left+bounds->width>0 &&
            bounds->top<p.height && bounds->top+bounds->height>0) ++count;
    }
    return count;
}

RenderWorkers::RenderWorkers(unsigned threadCount)
{
    if (threadCount == 0) threadCount = std::clamp(std::thread::hardware_concurrency(), 1u, 8u);
    if (threadCount > 1) pool_ = std::make_unique<detail::WorkerPool>(threadCount);
}

RenderWorkers::~RenderWorkers() = default;

unsigned RenderWorkers::threadCount() const {
    return pool_ ? pool_->threadCount() : 1;
}

bool RenderWorkers::composeMaskedWalls(const View& view, const SceneStyle& style,
                                       std::vector<std::uint32_t>& pixels, RenderBuffers& buffers) {
    return drawMaskedWalls(view, style, pixels, buffers, pool_.get());
}

bool RenderWorkers::applyFisheye(FisheyeEffect& effect,std::vector<std::uint32_t>& pixels,int width,int height) {
    return detail::FisheyePass::apply(effect,pixels,width,height,pool_.get());
}
void RenderWorkers::composeDecals(const View& v,const std::vector<effects::Decal>& marks,
    const decals::Material* palette,std::size_t count,std::vector<std::uint32_t>& pixels,RenderBuffers& buffers) {
    decals::renderPass(v,marks,palette,count,pixels,buffers.wallDepthColumns,buffers.wallCoverage,
                       pool_.get(),&buffers.stains,nullptr);
}

bool RenderWorkers::render(const View& view, const SceneStyle& style,
                           std::vector<std::uint32_t>& pixels, RenderBuffers& buffers)
{
#ifdef VORTEX_RENDER_PROFILE
    // The standalone profiler uses process-wide counters and allocation probes.
    return renderScene<false>(view, style, pixels, buffers, {});
#else
    return renderScene<false>(view, style, pixels, buffers, {}, pool_.get());
#endif
}

bool RenderWorkers::renderWithRegions(const View& view, const SceneStyle& style,
                                      const planes::RegionLayer& regions,
                                      std::vector<std::uint32_t>& pixels, RenderBuffers& buffers) {
#ifdef VORTEX_RENDER_PROFILE
    // As in render(), the standalone profiler owns process-wide counters.
    return renderScene<false>(view, style, pixels, buffers, {}, nullptr, &regions);
#else
    return renderScene<false>(view, style, pixels, buffers, {}, pool_.get(), &regions);
#endif
}

} // namespace vortex::first_person
