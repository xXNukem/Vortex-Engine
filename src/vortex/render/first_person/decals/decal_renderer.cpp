#include "decal_pass.h"
#include "vortex/render/first_person/ray_lighting.h"
#include "decal_raster_audit.h"

#include "../../../effects/stamp_masks.h"
#include "../../worker_pool.h"
#include "vortex/core/graphics/color.h"
#include "vortex/render/first_person/decals/decal_projection.h"
#include "vortex/render/first_person/planes/plane_renderer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <unordered_set>
#include <utility>
#include <vector>

#ifdef VORTEX_DECAL_RASTER_AUDIT
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ratio>
#endif

namespace vortex::decals {
namespace {
using mask_detail::maskSize;
using mask_detail::masks;
using mask_detail::Pixel;
using projection::finite;

struct Projected {
    const effects::Decal* decal = nullptr;
    const Material* material = nullptr;
    const mask_detail::Mask* mask = nullptr;
    projection::Axes basis{};
    projection::Box box{};
    // Wall sampling is prepared once per visible column, never once per pixel.
    struct Column { double depth = 0, uXY = 0, vXY = 0; };
    std::vector<Column> columns;
    first_person::PreparedStain* baked=nullptr;
};

std::vector<Projected> prepare(const first_person::View& view,
                               const std::vector<effects::Decal>& decals,
                               const Material* materials, std::size_t count,
                               const std::vector<double>& depth, detail::WorkerPool* pool)
{
    const auto& p=view.projection;
    // Projection only reads the immutable camera, wall depths, decals and palette.
    // Each worker builds one independent slot; compaction restores original order,
    // which is essential for overlapping marks and identical blending.
    const auto projectOne=[&](const effects::Decal& d, Projected& target) {
        const auto surface=projection::projectSurface(d,view,count);
        if (!surface) return false;
        const auto& basis=surface->basis;
        const auto& box=surface->box;
        target.decal=&d;target.material=&materials[d.material];
        const auto maskIndex = mask_detail::maskIndex(d.variation, static_cast<unsigned>(d.shape));
        target.mask = &masks()[maskIndex];
        target.basis=basis;target.box=box;
        if (d.surface==effects::Surface::Wall) {
            target.columns.resize(box.x1-box.x0);
            const double wallPlane=(d.point.x-view.camera.x)*d.normal.x+
                                   (d.point.y-view.camera.y)*d.normal.y;
            for (int x=box.x0;x<box.x1;++x) {
                const auto ray = first_person::columnRay(p, x);
                const double divisor = ray.x * d.normal.x + ray.y * d.normal.y;
                if (std::abs(divisor)<1e-10) continue;
                const double z=wallPlane/divisor;
                if (!(z>projection::nearClip) || !finite(depth[x]) ||
                    std::abs(depth[x]-z)>std::max(0.75,z*0.012)) continue;
                const double dx=view.camera.x + ray.x * z - d.point.x;
                const double dy=view.camera.y + ray.y * z - d.point.y;
                target.columns[x-box.x0]={z,dx*basis.u.x+dy*basis.u.y,
                                               dx*basis.v.x+dy*basis.v.y};
            }
        }
        return true;
    };
    if (pool && decals.size()>=128) {
        std::vector<Projected> slots(decals.size());
        detail::forRanges(pool, decals.size(), std::size_t(32),
                          [&](std::size_t first, std::size_t last) {
            for (auto i=first;i<last;++i) projectOne(decals[i],slots[i]);
        });
        const auto firstUnused = std::remove_if(slots.begin(), slots.end(), [](const Projected& slot) {
            return !slot.decal;
        });
        slots.erase(firstUnused, slots.end());
        return slots;
    }
    std::vector<Projected> output;
    output.reserve(std::min(decals.size(),std::size_t(512)));
    for (const auto& d:decals) {
        Projected target;
        if (projectOne(d,target)) output.push_back(std::move(target));
    }
    return output;
}

struct Receiver {
    const first_person::RayLighting* light;
    const first_person::WallLightColumn* wall;
    const planes::Row* plane;

    std::uint32_t shade(std::uint32_t color, int x, int y) const {
        if (plane) return light->resolve(color, light->plane(plane->x + x * plane->stepX,
                                                            plane->y + x * plane->stepY, plane->ceiling));
        const auto v = 1 - (y + .5 - wall->top) * wall->inverseHeight;
        return light->resolve(color, light->map().radiance(wall->face, wall->u, v));
    }
};

std::uint32_t blend(std::uint32_t background, Pixel pixel, const Material& material,
                    const Receiver& receiver, int x, int y)
{
    const unsigned alpha=(unsigned(pixel.coverage)*material.opacity+127)/255;
    if (!alpha) return background;
    const unsigned mix=pixel.contrast;
    const auto channel=[&](unsigned a,unsigned b) { return (a*mix+b*(255-mix)+127)/255; };
    auto ink = packOpaqueRgb(channel(material.primary.r,material.secondary.r),
                             channel(material.primary.g,material.secondary.g),
                             channel(material.primary.b,material.secondary.b));
    if (receiver.light) ink = receiver.shade(ink,x,y);
    const auto component=[&](unsigned shift) {
        return (((ink>>shift)&255)*alpha+((background>>shift)&255)*(255-alpha)+127)/255;
    };
    return packOpaqueRgb(component(24), component(16), component(8));
}

inline std::uint32_t applyInk(std::uint32_t pixel, std::uint32_t ink, const Receiver& receiver, int x, int y)
{
    const unsigned alpha=ink&255u;
    if (!alpha) return pixel;
    // With spatial light the cache holds straight colour. Shade before
    // premultiplication so a translucent mark cannot glow at its edges.
    if (receiver.light) {
        const auto rgb = receiver.shade(ink,x,y);
        const auto premultiply = [&](unsigned shift) { return (((rgb>>shift)&255)*alpha+127)/255; };
        ink = (premultiply(24)<<24) | (premultiply(16)<<16) | (premultiply(8)<<8) | alpha;
    }
    const unsigned remain=255u-alpha;
    const auto channel=[&](unsigned foreground,unsigned background) {
        return std::min(255u,foreground+(background*remain+127)/255);
    };
    return (channel(ink>>24,(pixel>>24)&255u)<<24)|
           (channel((ink>>16)&255u,(pixel>>16)&255u)<<16)|
           (channel((ink>>8)&255u,(pixel>>8)&255u)<<8)|255u;
}

template<bool Count, class Record>
void paint(std::vector<std::uint32_t>& pixels, int width, int x, int y,
           const Projected& d, double u, double v, const Record& record, const Receiver& receiver)
{
    if (!(u>=0 && u<1 && v>=0 && v<1)) return;
    auto& pixel=pixels[std::size_t(y)*width+x];
    if (d.decal->stain) {
        const auto& layer=*d.baked;
        constexpr int N=effects::StainLayer::resolution;
        const int xx=std::min(N-1,int(u*N)),yy=std::min(N-1,int(v*N));
        // The unlit path keeps the cached premultiplied ink.
        if constexpr (Count) record(x,y,layer.packed[std::size_t(yy)*N+xx]&255u);
        pixel=applyInk(pixel,layer.packed[std::size_t(yy)*N+xx],receiver,x,y);
    } else {
        const int ix=std::min(maskSize-1,int(u*maskSize));
        const int iy=std::min(maskSize-1,int(v*maskSize));
        const Pixel sample=(*d.mask)[std::size_t(iy)*maskSize+ix];
        if constexpr (Count) record(x,y,(unsigned(sample.coverage)*d.material->opacity+127)/255);
        if (sample.coverage) pixel=blend(pixel,sample,*d.material,receiver,x,y);
    }
}

// Limits are deliberately conservative. All active pixels retain the original
// incremental UV update and the original coverage/depth/alpha checks. Skipped
// prefix pixels still advance UV one addition at a time (no UV seam drift).
struct InkInterval { int begin = 0, end = 0; };

InkInterval planeInkInterval(const first_person::PreparedStain& layer, double u, double v,
                             double du, double dv, int count)
{
    const InkInterval whole{0,count};
    if (!layer.inkBoundsReady || !finite(u) || !finite(v) ||
        !finite(du) || !finite(dv) || count<=0) return whole;
    constexpr int N=effects::StainLayer::resolution;
    // Bound error of sequential additions relative to a linear UV trajectory.
    // Large errors (or extremely small derivatives) naturally disable clipping.
    const double n=double(count);
    const double epsilon=std::numeric_limits<double>::epsilon();
    const double eu=16*epsilon*(n+2)*(1+std::abs(u)+n*std::abs(du));
    const double ev=16*epsilon*(n+2)*(1+std::abs(v)+n*std::abs(dv));
    if (!finite(eu) || !finite(ev)) return whole;
    const double uLast=u+du*(n-1), vLast=v+dv*(n-1);
    if (!finite(uLast) || !finite(vLast)) return whole;
    // Most camera scanlines only cross a handful of the 32 source rows.
    const double minV=std::min(v,vLast)-ev, maxV=std::max(v,vLast)+ev;
    if (maxV < 0 || minV > 1) return {};
    const auto clampIndex=[](double t) {
        return int(std::clamp(std::floor(t),0.0,double(effects::StainLayer::resolution-1)));
    };
    const int firstRow=clampIndex(minV*N-1);
    const int lastRow=clampIndex(maxV*N+1);
    double earliest=n, latest=-1;
    bool uncertain=false;
    for (int r=firstRow;r<=lastRow;++r) {
        const int left=layer.inkFirst[r], right=layer.inkLast[r];
        if (left>=right) continue;
        double lo=0, hi=n-1;
        const auto constrain=[&](double value, double step, double lower, double upper) {
            if (step==0) return value>=lower && value<=upper;
            const double a=(lower-value)/step, b=(upper-value)/step;
            if (!finite(a) || !finite(b)) { uncertain=true; return false; }
            lo=std::max(lo,std::min(a,b));
            hi=std::min(hi,std::max(a,b));
            return lo<=hi;
        };
        // Include both UV cell edges and a conservative additive-rounding guard.
        if (!constrain(u,du,double(left)/N-eu,double(right)/N+eu) ||
            !constrain(v,dv,double(r)/N-ev,double(r+1)/N+ev)) {
            if (uncertain) return whole;
            continue;
        }
        earliest=std::min(earliest,lo);
        latest=std::max(latest,hi);
    }
    if (latest<earliest) return {};
    // Two extra screen samples absorb quotient rounding at exact UV seams.
    return {int(std::max(0.0,std::floor(earliest)-2)),
            int(std::min(n,std::ceil(latest)+3))};
}

// Estimate the screen edge for each source row, then correct it using the
// exact sample expression. Changing to repeated additions moves seam pixels.
auto wallInkEdges(double baseV, double dv, int top, int bottom) {
    constexpr int size = effects::StainLayer::resolution;
    std::array<int, size + 1> edges{};
    for (int i = 0; i <= size; ++i) {
        const double threshold = double(i) / size;
        const double raw = (threshold - baseV) / dv;
        const double guess = dv > 0 ? std::ceil(raw) : std::floor(raw) + 1;
        int y = int(std::clamp(guess, double(top), double(bottom)));
        if (dv > 0) {
            while (y > top && baseV + dv * (y - 1) >= threshold) --y;
            while (y < bottom && baseV + dv * y < threshold) ++y;
        } else {
            while (y > top && baseV + dv * (y - 1) < threshold) --y;
            while (y < bottom && baseV + dv * y >= threshold) ++y;
        }
        edges[i] = y;
    }
    return edges;
}

constexpr unsigned shadesPerMaterial = 8;

std::vector<Rgb> mixStainInks(const Material* materials, std::size_t count) {
    std::vector<Rgb> inks(count * shadesPerMaterial);
    for (std::size_t i = 0; i < count; ++i) {
        const auto& m = materials[i];
        for (unsigned shade = 0; shade < shadesPerMaterial; ++shade) {
            inks[i * shadesPerMaterial + shade] = m.shade(shade);
        }
    }
    return inks;
}

// Hash the palette bytes in order, including opacity. A host may edit a
// material in place without touching the revision of any stain.
std::uint64_t paletteSignature(const Material* materials, std::size_t count) {
    std::uint64_t signature = 1469598103934665603ull;
    const auto hash = [&](unsigned value) {
        signature ^= value;
        signature *= 1099511628211ull;
    };
    hash(static_cast<unsigned>(count));
    for (std::size_t i = 0; i < count; ++i) {
        const auto& m = materials[i];
        hash(m.primary.r);
        hash(m.primary.g);
        hash(m.primary.b);
        hash(m.secondary.r);
        hash(m.secondary.g);
        hash(m.secondary.b);
        hash(m.opacity);
    }
    return signature;
}

void bakeStain(const effects::StainLayer& source, first_person::PreparedStain& layer,
               const Material* materials, std::size_t materialCount, const std::vector<Rgb>& inks,
               std::uint64_t signature, bool straight) {
    for (std::size_t i = 0; i < source.texels.size(); ++i) {
        const auto& texel = source.texels[i];
        if (!texel.coverage || texel.material >= materialCount) {
            layer.packed[i] = 0;
            continue;
        }
        const unsigned shade = std::min(unsigned(texel.shade), shadesPerMaterial - 1);
        const auto ink = inks[std::size_t(texel.material) * shadesPerMaterial + shade];
        const unsigned alpha = (unsigned(texel.coverage) * materials[texel.material].opacity + 127) / 255;
        const auto premultiply = [alpha,straight](unsigned v) { return straight ? v : (v * alpha + 127) / 255; };
        layer.packed[i] = (premultiply(ink.r) << 24) | (premultiply(ink.g) << 16) |
                          (premultiply(ink.b) << 8) | alpha;
    }

    // Rebuild row bounds only on a dirty tile, using the final alpha.
    constexpr int size = effects::StainLayer::resolution;
    for (int row = 0; row < size; ++row) {
        int first = size, end = 0;
        for (int x = 0; x < size; ++x) {
            if (!(layer.packed[std::size_t(row) * size + x] & 255u)) continue;
            first = std::min(first, x);
            end = x + 1;
        }
        layer.inkFirst[row] = std::uint8_t(first);
        layer.inkLast[row] = std::uint8_t(end);
    }
    layer.inkBoundsReady = true;
    layer.paletteSignature = signature;
    layer.revision = source.revision;
}


struct Bake {
    const effects::StainLayer* source;
    first_person::PreparedStain* result;
};

std::vector<Bake> collectDirtyStains(std::vector<Projected>& prepared, first_person::StainCache& entries,
                                     std::uint64_t signature) {
    // A tile can be referenced by multiple decals. Deduplicate before dispatch,
    // otherwise workers could race while baking the same StainLayer.
    for (auto it=entries.begin();it!=entries.end();) {
        if (it->first.expired()) it=entries.erase(it);
        else ++it;
    }
    std::vector<Bake> dirty;
    std::unordered_set<const first_person::PreparedStain*> seen;
    for (auto& d:prepared) {
        const auto& source=d.decal->stain;
        if (!source) continue;
        auto& baked=entries[source][source.get()];
        d.baked=&baked;
        if (baked.inkBoundsReady && baked.revision==source->revision && baked.paletteSignature==signature)
            continue;
        if (seen.insert(&baked).second) dirty.push_back({source.get(),&baked});
    }
    return dirty;
}
} // namespace

void warmupMasks() { (void)masks(); }

template<bool Count, bool TimeBands=false>
static void runPass(const first_person::View& view, const std::vector<effects::Decal>& decals,
                const Material* materials, std::size_t materialCount,
                std::vector<std::uint32_t>& pixels,
                const std::vector<double>& wallDepth,
                const std::vector<std::pair<int, int>>& wallCoverage,
                detail::WorkerPool* pool, audit::Capture* capture,
                [[maybe_unused]] std::array<double, 3>* elapsed, first_person::StainCache* cache = nullptr,
                const first_person::WallLightColumn* walls = nullptr)
{
    const auto& p=view.projection;
#ifdef VORTEX_DECAL_RASTER_AUDIT
    using PerfClock = std::chrono::steady_clock;
    const auto p0=PerfClock::now();
#endif
    auto prepared=prepare(view,decals,materials,materialCount,wallDepth,pool);
    if (prepared.empty()) return;
#ifdef VORTEX_DECAL_RASTER_AUDIT
    const auto p1=PerfClock::now();
#endif
    const auto inks = mixStainInks(materials, materialCount);
    const auto signature = paletteSignature(materials, materialCount) ^ (view.radiance ? 1u : 0u);
    first_person::StainCache temporary;
    const auto dirty = collectDirtyStains(prepared, cache ? *cache : temporary, signature);
#ifdef VORTEX_DECAL_RASTER_AUDIT
    const auto p2=PerfClock::now();
#endif
    const auto bake=[&](std::size_t first,std::size_t last) {
        for (auto n=first;n<last;++n) {
            bakeStain(*dirty[n].source, *dirty[n].result, materials, materialCount, inks, signature, view.radiance != nullptr);
        }
    };
    // Small impact bursts stay serial. No new threads and no nested dispatch:
    // this pass joins before the ordered scanline composition starts.
    detail::forRanges(pool && dirty.size()>=16 ? pool : nullptr,
                      dirty.size(),std::size_t(4),bake);
#ifdef VORTEX_DECAL_RASTER_AUDIT
    const auto p3=PerfClock::now();
#endif
    std::size_t estimate=0;
    for (const auto& item:prepared)
        estimate+=std::size_t(item.box.x1-item.box.x0)*(item.box.y1-item.box.y0);
    const auto projection=planes::Projection{p.width,p.height,view.planeAndSpriteFocal,
                                              p.eyeHeight,view.wallHeight};
    // Floor and ceiling tiles share one row projection for each camera ray.
    std::vector<std::optional<planes::Row>> planeRows;
    if (std::any_of(prepared.begin(),prepared.end(),[](const Projected& d) {
        return d.decal->surface!=effects::Surface::Wall;
    })) {
        planeRows.resize(std::size_t(p.height));
        for (int y=0;y<p.height;++y) planeRows[std::size_t(y)]=planes::projectRow(view.camera,projection,y);
    }
#ifdef VORTEX_DECAL_RASTER_AUDIT
    const auto p4=PerfClock::now();
#endif
    // Each worker owns disjoint scanlines. Ordered overlapping decals are bit-identical
    // to the serial path, with no atomics, no framebuffer copies and no per-pixel RNG.
    const auto paintRows=[&](std::size_t first,std::size_t last) {
        for (const auto& item:prepared) {
            const auto& d=*item.decal;
            const int yBegin=std::max(item.box.y0,int(first));
            const int yEnd=std::min(item.box.y1,int(last));
            if (yBegin>=yEnd) continue;
            const unsigned group=d.surface==effects::Surface::Wall ? 0u : 1u;
#ifdef VORTEX_DECAL_RASTER_AUDIT
            PerfClock::time_point itemStart;
            if constexpr (TimeBands) itemStart=PerfClock::now();
#endif
            audit::Counts* counts=nullptr;
            if constexpr (Count) {
                counts=&capture->bands[first][group];
                counts->box+=std::uint64_t(yEnd-yBegin)*(item.box.x1-item.box.x0);
            }
            const auto visit=[&](int x,int y) {
                ++counts->visits;
                audit::Capture::mark(capture->visits[std::size_t(y)*p.width+x],group,
                                     counts->repeatedVisits,counts->multiVisited);
            };
            const auto record=[&](int x,int y,unsigned alpha) {
                if (!alpha) { ++counts->transparent; return; }
                ++counts->blended;
                audit::Capture::mark(capture->blends[std::size_t(y)*p.width+x],group,
                                     counts->repeatedBlends,counts->multiBlended);
            };
            if (d.surface==effects::Surface::Wall) {
                // A fixed wall column has linear texture coordinates in screen Y.
                // Reuse the derivatives instead of recalculating z and dividing per pixel.
                for (int x=item.box.x0;x<item.box.x1;++x) {
                    const auto& column=item.columns[x-item.box.x0];
                    if (!(column.depth>0)) {
                        if constexpr (Count) counts->depth+=yEnd-yBegin;
                        continue;
                    }
                    const int top=std::max(yBegin,wallCoverage[x].first);
                    const int bottom=std::min(yEnd,wallCoverage[x].second);
                    if constexpr (Count) counts->coverage+=yEnd-yBegin-std::max(0,bottom-top);
                    if (top>=bottom) continue;
                    const Receiver receiver{view.radiance, walls ? walls+x : nullptr, nullptr};
                    const double verticalStep=-column.depth/p.focal;
                    const double startZ=p.eyeHeight+(p.height*.5-.5)*column.depth/p.focal;
                    const double baseU=.5+(column.uXY+(startZ-d.point.z)*item.basis.u.z)/d.width;
                    const double baseV=.5+(column.vXY+(startZ-d.point.z)*item.basis.v.z)/d.height;
                    const double du=verticalStep*item.basis.u.z/d.width;
                    const double dv=verticalStep*item.basis.v.z/d.height;
                    // Accumulated wall tiles have no UV rotation: U stays
                    // constant down the column. Reject transparent/outside
                    // columns once, and sample only V in the inner loop.
                    // Individual decals preserve the original general path.
                    if (d.stain && du==0) {
                        if (!(baseU>=0 && baseU<1)) continue;
                        constexpr int N=effects::StainLayer::resolution;
                        const int texelX=std::min(N-1,int(baseU*N));
                        const auto* packed=item.baked->packed.data()+texelX;
                        const auto stride=std::size_t(p.width);
                        if (bottom-top>128 && dv!=0 && std::isfinite(baseV) && std::isfinite(dv)) {
                            const auto edges = wallInkEdges(baseV, dv, top, bottom);
                            for (int texelY=0;texelY<N;++texelY) {
                                const auto ink=packed[std::size_t(texelY)*N];
                                const int begin=dv>0?edges[texelY]:edges[texelY+1];
                                const int end=dv>0?edges[texelY+1]:edges[texelY];
                                if (!(ink&255u)) {
                                    if constexpr (Count) {
                                        counts->transparent+=end-begin;
                                        counts->emptyRuns+=end-begin;
                                    }
                                    continue;
                                }
                                for(int y=begin;y<end;++y) {
                                    if constexpr (Count) { visit(x,y); record(x,y,ink&255u); }
                                    auto& out=pixels[std::size_t(y)*p.width+x];
                                    out=applyInk(out,ink,receiver,x,y);
                                }
                            }
                        } else {
                            std::size_t offset=std::size_t(top)*p.width+x;
                            for (int y=top;y<bottom;++y,offset+=stride) {
                                if constexpr (Count) visit(x,y);
                                const double v=baseV+dv*y;
                                if (!(v>=0 && v<1)) continue;
                                const auto ink=packed[std::size_t(std::min(N-1,int(v*N)))*N];
                                if constexpr (Count) record(x,y,ink&255u);
                                if ((ink&255u)!=0) pixels[offset]=applyInk(pixels[offset],ink,receiver,x,y);
                            }
                        }
                    } else {
                        // Each pixel has the same UV regardless of worker row partitions.
                        // Repeated increments caused tiny differences at texel seams.
                        for (int y=top;y<bottom;++y) {
                            if constexpr (Count) visit(x,y);
                            paint<Count>(pixels,p.width,x,y,item,baseU+du*y,baseV+dv*y,record,receiver);
                        }
                    }
                }
            } else {
                for (int y=yBegin;y<yEnd;++y) {
                    const auto& row=planeRows[std::size_t(y)];
                    if (!row || row->ceiling!=(d.surface==effects::Surface::Ceiling)) continue;
                    const double dx=row->x + item.box.x0*row->stepX - d.point.x;
                    const double dy=row->y + item.box.x0*row->stepY - d.point.y;
                    double u=.5+(dx*item.basis.u.x+dy*item.basis.u.y)/d.width;
                    double v=.5+(dx*item.basis.v.x+dy*item.basis.v.y)/d.height;
                    const double du=(row->stepX*item.basis.u.x+row->stepY*item.basis.u.y)/d.width;
                    const double dv=(row->stepX*item.basis.v.x+row->stepY*item.basis.v.y)/d.height;
                    int firstInk=item.box.x1, lastInk=item.box.x0-1, inkSamples=0;
                    bool previousInk=false;
                    int xBegin=item.box.x0, xEnd=item.box.x1;
                    if (d.stain) {
                        const auto range=planeInkInterval(*item.baked,u,v,du,dv,xEnd-xBegin);
                        // Prefix additions must match v10 exactly at UV seams.
                        for (int i=0;i<range.begin;++i) {u+=du;v+=dv;}
                        xBegin+=range.begin;
                        xEnd=item.box.x0+range.end;
                    }
                    for (int x=xBegin;x<xEnd;++x,u+=du,v+=dv) {
                        if constexpr (Count) {
                            visit(x,y);
                            // Independent of occlusion: an oracle for UV/alpha scanline trimming.
                            if (d.stain) {
                                constexpr int N=effects::StainLayer::resolution;
                                const bool hasInk=u>=0 && u<1 && v>=0 && v<1 &&
                                    (item.baked->packed[int(v*N)*N+int(u*N)]&255u);
                                if (hasInk) {
                                    firstInk=std::min(firstInk,x); lastInk=x; ++inkSamples;
                                    if (!previousInk) ++counts->planeInkRuns;
                                }
                                previousInk=hasInk;
                            }
                        }
                        if (y>=wallCoverage[x].first && y<wallCoverage[x].second) {
                            if constexpr (Count) ++counts->coverage;
                            continue;
                        }
                        if (row->depth>=wallDepth[x]) {
                            if constexpr (Count) ++counts->depth;
                            continue;
                        }
                        paint<Count>(pixels,p.width,x,y,item,u,v,record,{view.radiance,nullptr,&*row});
                    }
                    if constexpr (Count) {
                        if (d.stain) {
                            const int span=std::max(0,lastInk-firstInk+1);
                            counts->planeEdgeEmpty+=item.box.x1-item.box.x0-span;
                            counts->planeInnerEmpty+=span-inkSamples;
                        }
                    }
                }
            }
#ifdef VORTEX_DECAL_RASTER_AUDIT
            if constexpr (TimeBands) {
                capture->bandTimes[first][group]+=
                    std::chrono::duration<double,std::milli>(PerfClock::now()-itemStart).count();
            }
#endif
        }
    };
    // Avoid dispatch overhead for tiny scenes. The same renderer runs in both modes.
    detail::forRanges(pool && estimate>=24000 ? pool : nullptr,
                      std::size_t(p.height),std::size_t(48),paintRows);
#ifdef VORTEX_DECAL_RASTER_AUDIT
    const auto p5=PerfClock::now();
    struct Samples { unsigned frames=0;double prepare=0,palette=0,bake=0,rowprep=0,raster=0,total=0,maxTotal=0;
        double input=0,projected=0,dirty=0,boxPixels=0; };
    static thread_local Samples perf;
    const auto ms=[](PerfClock::duration d){return std::chrono::duration<double,std::milli>(d).count();};
    if (elapsed) {
        *elapsed={ms(p4-p0),ms(p5-p4),ms(p1-p0)};
        return;
    }
    const double t=ms(p5-p0);
    perf.prepare+=ms(p1-p0);perf.palette+=ms(p2-p1);perf.bake+=ms(p3-p2);
    perf.rowprep+=ms(p4-p3);perf.raster+=ms(p5-p4);perf.total+=t;
    perf.maxTotal=std::max(perf.maxTotal,t);perf.input+=double(decals.size());
    perf.projected+=double(prepared.size());perf.dirty+=double(dirty.size());
    perf.boxPixels+=double(estimate);
    if (++perf.frames==90) {
        constexpr double n=90.0;
        std::fprintf(stderr,
            "VORTEX GORE PERF: %dx%d in=%.1f visible=%.1f dirty=%.1f bbox_pixels=%.0f "
            "total=%.3fms peak=%.3fms prep=%.3fms palette=%.3fms bake=%.3fms "
            "rowprep=%.3fms raster=%.3fms\n",
            p.width,p.height,perf.input/n,perf.projected/n,perf.dirty/n,perf.boxPixels/n,
            perf.total/n,perf.maxTotal,perf.prepare/n,perf.palette/n,perf.bake/n,
            perf.rowprep/n,perf.raster/n);
        perf={};
    }
#endif
}

#ifdef VORTEX_DECAL_RASTER_AUDIT
#include "decal_raster_replay.inc"
#endif

void renderPass(const first_person::View& view, const std::vector<effects::Decal>& decals,
                const Material* materials, std::size_t materialCount,
                std::vector<std::uint32_t>& pixels,
                const std::vector<double>& wallDepth,
                const std::vector<std::pair<int, int>>& wallCoverage,
                detail::WorkerPool* pool, first_person::StainCache* cache,
                const first_person::WallLightColumn* walls)
{
    const auto& p=view.projection;
    if (!materials || !materialCount || decals.empty() || p.width<=0 || p.height<=0 ||
        !finite(p.focal) || p.focal<=0 || !finite(view.planeAndSpriteFocal) ||
        view.planeAndSpriteFocal<=0 || !finite(view.wallHeight) ||
        pixels.size()!=std::size_t(p.width)*p.height || wallDepth.size()!=std::size_t(p.width) ||
        wallCoverage.size()!=std::size_t(p.width)) return;
#ifdef VORTEX_DECAL_RASTER_AUDIT
    static thread_local bool captured=false;
    if (!captured && std::getenv("VORTEX_CAPTURE_DECALS") && !decals.empty()) {
        captured=true;
        replayFrozen(view,decals,materials,materialCount,pixels,wallDepth,wallCoverage,pool);
    }
#endif
    std::vector<first_person::WallLightColumn> fallback;
    if (view.radiance && !walls) {
        fallback.resize(p.width);
        auto context = std::make_pair(&view,fallback.data());
        first_person::visitWallColumns(view, [](void* data,int x,const RayHit& hit,const ProjectedColumn& col) {
            auto& sample = *static_cast<decltype(context)*>(data);
            const auto c = sample.first->radiance->wall(sample.first->scene,hit);
            sample.second[x] = {c.face,c.u,col.unclippedTop,1./(col.unclippedBottom-col.unclippedTop)};
            return true;
        }, &context);
        walls = fallback.data();
    }
    runPass<false>(view,decals,materials,materialCount,pixels,wallDepth,wallCoverage,pool,nullptr,nullptr,cache,walls);
}
} // namespace vortex::decals
