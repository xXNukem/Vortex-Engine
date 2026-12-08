#include "decal_pass.h"
#include "../../../effects/stamp_masks.h"
#include <vortex/render/first_person/decals/decal_projection.h>
#include "decal_raster_audit.h"

#include "../../worker_pool.h"
#include "vortex/render/first_person/planes/plane_renderer.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <unordered_set>
#include <vector>

namespace vortex::decals {
namespace {
using namespace vortex::decals::mask_detail;
using namespace projection;
struct Projected {
    const effects::Decal* decal = nullptr;
    const Material* material = nullptr;
    const Material* palette = nullptr;
    std::size_t paletteSize = 0;
    const Rgb* mixedInk = nullptr; // Precomputed once per render call (legacy stamps).
    const Mask* mask = nullptr;
    Axes basis{};
    Box box{};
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
    std::vector<Projected> output;
    output.reserve(std::min(decals.size(),std::size_t(512)));
    // Projection only reads the immutable camera, wall depths, decals and palette.
    // Each worker builds one independent slot; compaction restores original order,
    // which is essential for overlapping marks and identical blending.
    const auto projectOne=[&](const effects::Decal& d, Projected& target) {
        const auto surface=projection::projectSurface(d,view,count);
        if (!surface) return false;
        const auto& basis=surface->basis;
        const auto& box=surface->box;
        target.decal=&d;target.material=&materials[d.material];
        target.palette=materials;target.paletteSize=count;
        const unsigned shape = static_cast<unsigned>(d.shape);
        target.mask=&masks()[(d.variation%maskVariations)*maskShapes +
                             std::min(shape,maskShapes-1)];
        target.basis=basis;target.box=box;
        if (d.surface==effects::Surface::Wall) {
            target.columns.resize(box.x1-box.x0);
            const double wallPlane=(d.point.x-view.camera.x)*d.normal.x+
                                   (d.point.y-view.camera.y)*d.normal.y;
            for (int x=box.x0;x<box.x1;++x) {
                const double offset=(2*(x+0.5)/p.width-1)*p.plane;
                const double rx=p.forwardX+p.forwardY*offset;
                const double ry=p.forwardY-p.forwardX*offset;
                const double divisor=rx*d.normal.x+ry*d.normal.y;
                if (std::abs(divisor)<1e-10) continue;
                const double z=wallPlane/divisor;
                if (!(z>nearClip) || !finite(depth[x]) ||
                    std::abs(depth[x]-z)>std::max(0.75,z*0.012)) continue;
                const double dx=view.camera.x+rx*z-d.point.x;
                const double dy=view.camera.y+ry*z-d.point.y;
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
        std::size_t valid=0;
        for (std::size_t i=0;i<slots.size();++i) if (slots[i].decal) {
            if (valid!=i) slots[valid]=std::move(slots[i]);
            ++valid;
        }
        slots.resize(valid);
        return slots;
    }
    for (const auto& d:decals) {
        Projected target;
        if (projectOne(d,target)) output.push_back(std::move(target));
    }
    return output;
}

std::uint32_t blend(std::uint32_t background, Pixel pixel, const Material& material)
{
    const unsigned alpha=(unsigned(pixel.coverage)*material.opacity+127)/255;
    if (!alpha) return background;
    const unsigned mix=pixel.contrast;
    const auto component=[&](unsigned a,unsigned b,unsigned old) {
        const unsigned ink=(a*mix+b*(255-mix)+127)/255;
        return (ink*alpha+old*(255-alpha)+127)/255;
    };
    const unsigned red=component(material.primary.r,material.secondary.r,(background>>24)&255);
    const unsigned green=component(material.primary.g,material.secondary.g,(background>>16)&255);
    const unsigned blue=component(material.primary.b,material.secondary.b,(background>>8)&255);
    return (red<<24)|(green<<16)|(blue<<8)|255;
}

inline std::uint32_t applyInk(std::uint32_t pixel, std::uint32_t ink)
{
    const unsigned alpha=ink&255u;
    if (!alpha) return pixel;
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
           const Projected& d, double u, double v, const Record& record)
{
    if (!(u>=0 && u<1 && v>=0 && v<1)) return;
    auto& pixel=pixels[std::size_t(y)*width+x];
    if (d.decal->stain) {
        const auto& layer=*d.baked;
        constexpr int N=effects::StainLayer::resolution;
        const int xx=std::min(N-1,int(u*N)),yy=std::min(N-1,int(v*N));
        // Baked premultiplied ink: one texel lookup and three background
        // multiplies. Palette interpolation and foreground multiplication
        // happen only when the tile is dirty, outside the render workers.
        if constexpr (Count) record(x,y,layer.packed[std::size_t(yy)*N+xx]&255u);
        pixel=applyInk(pixel,layer.packed[std::size_t(yy)*N+xx]);
    } else {
        const int ix=std::min(maskSize-1,int(u*maskSize));
        const int iy=std::min(maskSize-1,int(v*maskSize));
        const Pixel sample=(*d.mask)[std::size_t(iy)*maskSize+ix];
        if constexpr (Count) record(x,y,(unsigned(sample.coverage)*d.material->opacity+127)/255);
        if (sample.coverage) pixel=blend(pixel,sample,*d.material);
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

} // namespace

void warmupMasks() { (void)masks(); }

template<bool Count, bool TimeBands=false>
static void runPass(const first_person::View& view, const std::vector<effects::Decal>& decals,
                const Material* materials, std::size_t materialCount,
                std::vector<std::uint32_t>& pixels,
                const std::vector<double>& wallDepth,
                const std::vector<std::pair<int, int>>& wallCoverage,
                detail::WorkerPool* pool, audit::Capture* capture, std::array<double,3>* elapsed, first_person::StainCache* cache=nullptr)
{
    const auto& p=view.projection;
    using PerfClock=std::chrono::steady_clock;
#ifdef VORTEX_DECAL_RASTER_AUDIT
    const auto p0=PerfClock::now();
#endif
    auto prepared=prepare(view,decals,materials,materialCount,wallDepth,pool);
    if (prepared.empty()) return;
#ifdef VORTEX_DECAL_RASTER_AUDIT
    const auto p1=PerfClock::now();
#endif
    // Prepare eight green shades per material once per render call. The stain
    // atlas carries one tiny shade index per painted texel, not RGB interpolation
    // or procedural noise in the pixel hot path.
    std::vector<Rgb> inks(materialCount*8);
    for (std::size_t i=0;i<materialCount;++i) {
        const auto& m=materials[i];
        for (unsigned shade=0;shade<8;++shade) {
            const unsigned mix=48+shade*23; // 48..209: visibly dark to light.
            const auto c=[&](unsigned a,unsigned b) { return std::uint8_t((a*mix+b*(255-mix)+127)/255); };
            inks[i*8+shade]={c(m.primary.r,m.secondary.r),c(m.primary.g,m.secondary.g),
                              c(m.primary.b,m.secondary.b)};
        }
    }
    // Include all actual palette bytes so a game can dynamically replace its
    // blood/soot palette and still invalidate the baked colors correctly.
    std::uint64_t paletteSignature=1469598103934665603ull;
    const auto hash=[&](unsigned value) {paletteSignature^=value;paletteSignature*=1099511628211ull;};
    hash(unsigned(materialCount));
    for (std::size_t i=0;i<materialCount;++i) {
        const auto& m=materials[i];
        hash(m.primary.r);hash(m.primary.g);hash(m.primary.b);
        hash(m.secondary.r);hash(m.secondary.g);hash(m.secondary.b);hash(m.opacity);
    }
    // A tile can be referenced by multiple decals. Deduplicate before dispatch,
    // otherwise workers could race while baking the same StainLayer.
    first_person::StainCache temporary;
    auto& entries=cache ? *cache : temporary;
    for (auto it=entries.begin();it!=entries.end();) {
        if (it->first.expired()) it=entries.erase(it);
        else ++it;
    }
    struct Bake { const effects::StainLayer* source; first_person::PreparedStain* result; };
    std::vector<Bake> dirty;
    std::unordered_set<const first_person::PreparedStain*> seen;
    for (auto& d:prepared) {
        d.mixedInk=inks.data();
        const auto& source=d.decal->stain;
        if (!source) continue;
        auto& baked=entries[source][source.get()];
        d.baked=&baked;
        if (baked.inkBoundsReady && baked.revision==source->revision && baked.paletteSignature==paletteSignature)
            continue;
        if (seen.insert(&baked).second) dirty.push_back({source.get(),&baked});
    }
#ifdef VORTEX_DECAL_RASTER_AUDIT
    const auto p2=PerfClock::now();
#endif
    const auto bake=[&](std::size_t first,std::size_t last) {
        for (auto n=first;n<last;++n) {
            auto& layer=*dirty[n].result;
            const auto& source=*dirty[n].source;
            for (std::size_t i=0;i<source.texels.size();++i) {
                const auto& t=source.texels[i];
                if (!t.coverage || t.material>=materialCount) {layer.packed[i]=0;continue;}
                const auto& m=materials[t.material];
                const auto ink=inks[std::size_t(t.material)*8+std::min(unsigned(t.shade),7u)];
                const unsigned alpha=(unsigned(t.coverage)*m.opacity+127)/255;
                const auto premul=[&](unsigned v) {return (v*alpha+127)/255;};
                layer.packed[i]=(premul(ink.r)<<24)|(premul(ink.g)<<16)|
                                 (premul(ink.b)<<8)|alpha;
            }
            // Run once per dirty baked tile; no per-frame alpha scanning.
            constexpr int N=effects::StainLayer::resolution;
            for (int row=0;row<N;++row) {
                int first=N,last=0;
                for (int x=0;x<N;++x) {
                    if (!(layer.packed[std::size_t(row)*N+x]&255u)) continue;
                    first=std::min(first,x);last=x+1;
                }
                layer.inkFirst[row]=std::uint8_t(first);
                layer.inkLast[row]=std::uint8_t(last);
            }
            layer.inkBoundsReady=true;
            layer.paletteSignature=paletteSignature;
            layer.revision=source.revision;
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
    // All floor/ceiling tiles in this frame share the same camera rays. Cache
    // their row projection ONCE, rather than recalculating it per tile per row.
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
                            // One 32-texel vertical column can cover hundreds
                            // of screen pixels. Find its exact runs using the
                            // same floating-point UV expression as the legacy
                            // sampler, then skip fully transparent source rows.
                            // Rounding at texel seams is resolved by testing
                            // the original expression, keeping identical pixels.
                            std::array<int,N+1> edges{};
                            for (int i=0;i<=N;++i) {
                                const double threshold=double(i)/N;
                                const double raw=(threshold-baseV)/dv;
                                const double guess=dv>0 ? std::ceil(raw):std::floor(raw)+1;
                                int y=int(std::clamp(guess,double(top),double(bottom)));
                                if (dv>0) {
                                    while (y>top && baseV+dv*(y-1)>=threshold) --y;
                                    while (y<bottom && baseV+dv*y<threshold) ++y;
                                } else {
                                    while (y>top && baseV+dv*(y-1)<threshold) --y;
                                    while (y<bottom && baseV+dv*y>=threshold) ++y;
                                }
                                edges[i]=y;
                            }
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
                                    out=applyInk(out,ink);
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
                                if ((ink&255u)!=0) pixels[offset]=applyInk(pixels[offset],ink);
                            }
                        }
                    } else {
                        // Each pixel has the same UV regardless of worker row partitions.
                        // Repeated increments caused tiny differences at texel seams.
                        for (int y=top;y<bottom;++y) {
                            if constexpr (Count) visit(x,y);
                            paint<Count>(pixels,p.width,x,y,item,baseU+du*y,baseV+dv*y,record);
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
                        paint<Count>(pixels,p.width,x,y,item,u,v,record);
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
                detail::WorkerPool* pool, first_person::StainCache* cache)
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
    runPass<false>(view,decals,materials,materialCount,pixels,wallDepth,wallCoverage,pool,nullptr,nullptr,cache);
}
} // namespace vortex::decals
