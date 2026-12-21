#include "vortex/render/first_person/walls/tabulated_walls.h"

#include "../grid_arithmetic.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <vector>

namespace vortex::first_person {
namespace {
constexpr GridArithmetic gridMath{"Grid projection outside span range"};

int columnOf(const GridWallProfile& p,unsigned face,std::uint16_t fraction) {
    const int u=int((std::int64_t(fraction)*p.texels)>>16);
    return face&p.mirrorFaces ? p.texels-1-u : u;
}
template<class Hit>
double coordinate(const GridWallProfile& p, const Hit& hit) {
    if (!hit.contact) return (hit.column + .5) / p.texels;
    const auto t = *hit.contact / 65536.;
    return hit.face & p.mirrorFaces ? 1 - t : t;
}
IndexedShade shade(const GridWallMaterials& m,unsigned level,unsigned depth) {
    return m.shaded ? m.lighting.resolve(level,depth) : m.lighting.table({});
}
ColumnSamples samples(const GridWallProfile& p,const GridWallMaterials& m,unsigned slot,
                      unsigned offset,int count,IndexedShade tint) {
    const auto source=m.image(m.context,slot);
    if (source.width!=p.texels || source.height!=p.texels ||
        std::uint64_t(offset)+count>std::uint64_t(p.texels)*p.texels)
        throw std::invalid_argument("Invalid grid wall material");
    auto result = ColumnSamples::from(slot, source.indices, offset, count, tint);
    if (source.emission && m.lighting.radiance().read) {
        const auto* mask = source.emission + offset;
        if (std::any_of(mask, mask + count, [](std::uint8_t byte) { return byte != 0; }))
            result.emission = mask;
    }
    return result;
}
}

void GridWallProfile::validate() const {
    constexpr auto max=std::numeric_limits<int>::max();
    if (width<1 || height<1 || width>max/height || horizon<2 || scale<1 || scale>max/2/horizon ||
        numerator<1 || nearDepth<1 || texels<2 || (texels&1) || texels>65534 ||
        bandRows<0 || bandRows>texels/2 || (bandRows && texels%bandRows) ||
        clipNumerator<=0 || clipDivisor<=0 || scale>max/texels)
        throw std::invalid_argument("Invalid tabulated wall profile");
}
int GridWallProfile::column(unsigned face,std::uint16_t fraction) const {
    validate();
    return columnOf(*this,face,fraction);
}
namespace {
std::array<VerticalSpan,2> primarySpans(const GridWallProfile& p,int projected) {
    if (projected<0) throw std::invalid_argument("Negative wall scale");
    const int scale=p.scale,middle=p.horizon*scale,half=p.texels/2;
    const int size=gridMath.narrow(std::int64_t(projected)+scale);
    const int extent=std::min(size,middle);
    const bool reduced=size<half*scale;
    const int divisor=gridMath.narrow(std::int64_t(size)+(reduced?scale:0));
    const int phase=reduced ? half : half-1;
    const int upper=gridMath.narrow(std::int64_t(half)*divisor-1-phase);
    return {{{middle-extent,middle,middle-1,upper,half,divisor,0},
             {middle,middle+extent,middle,phase,half,divisor,unsigned(half)}}};
}

std::optional<VerticalSpan> bandSpan(const GridWallProfile& p, int projected, int boundary, unsigned offset) {
    const int scale = p.scale;
    if (!p.bandRows || projected < 2 * scale || projected / scale > p.horizon) return {};
    const int half = p.texels / 2;
    const int bandHeight = projected - scale;
    const bool reduced = bandHeight < half * scale;
    const int divisor = bandHeight + (reduced ? scale : 0);
    const int origin = p.horizon * scale - 1 - bandHeight;
    const int phase = gridMath.narrow(std::int64_t(p.bandRows) * divisor - 1 - half + (!reduced));
    if (phase < 0) return {};

    const auto denominator = 1 + std::min<std::int64_t>(p.horizon - 1,
        std::int64_t(p.clipNumerator) * (projected / scale) / p.clipDivisor);
    const auto threshold = (p.numerator + denominator / 2) / denominator;
    const int clip = boundary > 0 && boundary >= threshold
        ? int(std::max<std::int64_t>(0, p.horizon * scale - std::int64_t(scale) * p.numerator / boundary))
        : 0;
    const int begin = std::max(origin - phase / half, clip - 1);
    if (begin > origin) return {};
    return VerticalSpan{begin, origin + 1, origin, phase, half, divisor, offset};
}
}

std::array<VerticalSpan,2> GridWallProfile::primary(int projected) const {
    validate();
    return primarySpans(*this,projected);
}

std::optional<VerticalSpan> GridWallProfile::band(int projected,int boundary,unsigned offset) const {
    validate();
    return bandSpan(*this, projected, boundary, offset);
}

namespace {
// Crossing coordinates are only needed at a boundary or an exposed band.
// Defer fixed-point projection across uninterrupted empty cells.
template<class Entry>
std::optional<GridBandHit> bandCrossing(const GridWallProfile& p,const GridWallPolicy& map,
    const RayCellInterval& cell,Entry entry,int& boundary) {
    if (!cell.entryFaces || !map.transition || !p.bandRows) return {};
    if (cell.x<0 || cell.y<0 || cell.x>=p.width || cell.y>=p.height) return {};
    const auto faces=cell.entryFaces;
    const int dx=bool(faces&gridMinX)-bool(faces&gridMaxX);
    const int dy=bool(faces&gridMinY)-bool(faces&gridMaxY);
    const int x=cell.x-dx,y=cell.y-dy;
    if (x<0 || x>=p.width || y<0 || y>=p.height) return {};
    if (!dx && !dy) return {};
    const auto state=map.transition(map.context,x,y,cell.x,cell.y);
    if (!state.bandAfter) {
        if (state.coveredBefore) boundary=entry().depth;
        return {};
    }
    if (state.coveredBefore) return {};
    const auto crossing=entry();
    const auto face=dy ? (dy>0 ? gridMinY : gridMaxY) : (dx>0 ? gridMinX : gridMaxX);
    const bool preserve=p.preserveNegativeCorner && dx<0 && dy<0;
    const int column=columnOf(p,preserve ? gridNoFace : face,crossing.coordinate);
    return GridBandHit{cell.y*p.width+cell.x,face,column,crossing.depth,boundary,map.lighting.selector(x,y),crossing.coordinate};
}

}

std::optional<GridBandHit> gridBandCrossing(const GridWallProfile& p,const GridWallPolicy& map,
    const RayCellInterval& cell,FixedCrossing crossing,int& boundary) {
    p.validate();
    return bandCrossing(p,map,cell,[=]{return crossing;},boundary);
}

std::optional<GridBandProjection> projectGridBand(const GridWallProfile& p,const GridWallMaterials& m,
                                                 const GridBandHit& hit,const GridWallHit& primary) {
    if (hit.depth<=0) return {};
    p.validate();
    const int scale = hit.depth == primary.depth
        ? primary.scale
        : gridMath.narrow(std::int64_t(p.scale) * p.numerator / hit.depth);
    auto span = bandSpan(p, scale, hit.boundary, 0);
    if (!span) return {};
    if (!m.bandMaterial || hit.column<0 || hit.column>=p.texels)
        throw std::invalid_argument("Unbound grid band material");
    const unsigned id=m.bandMaterial(m.context,hit);
    const auto perImage=unsigned(p.texels/p.bandRows);
    span->offset=((id%perImage)*p.texels+hit.column)*p.bandRows;
    return GridBandProjection{*span,id/perImage,shade(m,hit.light,scale/p.scale)};
}

FixedDirection TabulatedWalls::trace(RenderWorkers& workers,const GridTrace& input,std::uint32_t x,std::uint32_t y) {
    const auto& p=input.profile;
    const auto& map=input.map;
    const auto& columns=input.columns;
    auto& hits=input.hits;
    auto* visible=input.visible;
    p.validate();
    if (!map.cell || !map.material || columns.empty() || columns.size()>std::size_t(std::numeric_limits<int>::max()) ||
        !visible || input.visibleCount<std::size_t(p.width)*p.height)
        throw std::invalid_argument("Incomplete grid wall inputs");
    projectGridColumns(input.slopes,input.slopeCount,x,y,columns,projections_);
    profile_=p;
    hits.assign(columns.size(),{});
    bands_.resize(columns.size());
    for (auto& column:bands_) column.clear();
    boundaries_.assign(columns.size(),0);
    for (int i=0;i<p.width*p.height;++i) visible[i].store(false,std::memory_order_relaxed);
    struct Batch {
        TabulatedWalls& self;
        const GridWallPolicy& map;
        std::atomic_bool* visible;
        std::vector<GridWallHit>& hits;
    } batch{*this,map,visible,hits};
    visitProjectedCells(workers,p.width,p.height,projections_,rays_,
        [](void* data,std::size_t column,const ProjectedCell& probe) {
            auto& b=*static_cast<Batch*>(data);
            const auto& p=b.self.profile_;
            const auto& map=b.map;
            const auto& c=probe.cell;
            if (c.entryFaces && p.bandRows && map.transition) {
                const auto hit=bandCrossing(p,map,c,[&]{return probe.entry();},b.self.boundaries_[column]);
                if (hit) b.self.bands_[column].push_back(*hit);
            }
            const auto value=map.cell(map.context,c.x,c.y);
            if (value.visible) b.visible[c.y*p.width+c.x].store(true,std::memory_order_relaxed);
            if (!value.shape) return true;
            const auto contact=probe.surface(*value.shape);
            if (!contact) return true;
            const auto face=contact->face;
            const auto slot=map.material(map.context,c.x,c.y,value.kind,face);
            if (!value.kind || slot<0) throw std::invalid_argument("Invalid grid wall binding");
            int lightX=c.x,lightY=c.y;
            if (!value.lightFromCell) {
                lightX+=(face==gridMaxX)-(face==gridMinX);
                lightY+=(face==gridMaxY)-(face==gridMinY);
            }
            const int depth=contact->sample.depth;
            const int scale=gridMath.narrow(std::int64_t(p.scale)*p.numerator/std::max(depth,p.nearDepth));
            b.hits[column]={c.x,c.y,value.kind,slot,columnOf(p,face,contact->sample.coordinate),
                            depth,scale,face,map.lighting.selector(lightX,lightY),contact->sample.coordinate};
            return false;
        },&batch);
    return columns[columns.size()/2];
}

std::optional<IndexedColumnSurface> TabulatedWalls::primarySurface(const GridWallMaterials& m,
                                                                  const GridWallHit& hit) const {
    if (!hit.kind) return {};
    if (hit.slot<0 || hit.column<0 || hit.column>=profile_.texels)
        throw std::invalid_argument("Invalid grid wall hit");
    auto spans=primarySpans(profile_,hit.scale);
    const auto table=shade(m,hit.light,hit.scale/profile_.scale);
    const auto size=unsigned(profile_.texels);
    auto source = samples(profile_, m, hit.slot, size * hit.column, size, table);
    IndexedColumnSurface result{source,spans[0],spans[1],m.maskZero};
    if (const auto light=m.lighting.radiance(); light.read) {
        const double u=coordinate(profile_,hit);
        const auto at=[&](int row) {
            const double v=.5+(row+.5-profile_.horizon*profile_.scale)/(2.*(hit.scale+profile_.scale));
            return light(Receiver::Wall,hit.x,hit.y,hit.face,u,v);
        };
        if (source.emission && !light.emits(Receiver::Wall, hit.x, hit.y, hit.face))
            result.samples.emission = nullptr;
        auto illuminate = [&](VerticalSpan& s) {
            s.light = {at(s.begin), at(s.end - 1)};
            if (result.samples.emission) s.light.enableEmission();
        };
        auto half = [&](VerticalSpan& s, int side, VerticalSpan& extra) {
            const int split = profile_.horizon * profile_.scale +
                              side * ((hit.scale + profile_.scale) / 2);
            if (light.exposure && split > s.begin && split < s.end) {
                extra = s;
                s.end = extra.begin = split;
                illuminate(extra);
            }
            illuminate(s);
        };
        half(result.upper, -1, result.extra[0]);
        half(*result.lower, 1, result.extra[1]);
    }
    return result;
}
std::optional<IndexedColumnSurface> TabulatedWalls::bandSurface(const GridWallMaterials& m,const GridBandHit& hit,
                                                               const GridWallHit& primary) const {
    auto band=projectGridBand(profile_,m,hit,primary);
    if (!band) return {};
    auto& span=band->span;
    auto source = samples(profile_, m, band->slot, span.offset, profile_.bandRows, band->shade);
    span.offset=0;
    if (const auto light=m.lighting.radiance(); light.read) {
        const auto at=[&](int row) {
            return light(Receiver::Band,hit.cell%profile_.width,hit.cell/profile_.width,hit.face,
                         coordinate(profile_,hit),
                         double(spanNumerator(span,row))/span.divisor/profile_.bandRows);
        };
        span.light={at(span.begin),at(span.end-1)};
        if (source.emission &&
            light.emits(Receiver::Band, hit.cell % profile_.width, hit.cell / profile_.width, hit.face))
            span.light.enableEmission();
        else
            source.emission = nullptr;
    }
    return IndexedColumnSurface{source,span,{}};
}
void primaryDepths(const std::vector<GridWallHit>& hits,std::vector<std::uint32_t>& depths) {
    depths.resize(hits.size());
    std::transform(hits.begin(),hits.end(),depths.begin(),[](const auto& hit) {
        return hit.kind ? std::uint32_t(hit.depth) : UINT32_MAX;
    });
}
}
