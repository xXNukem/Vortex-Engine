#include <vortex/render/first_person/planes/grid_planes.h>

#include "../grid_arithmetic.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>

namespace vortex::first_person {
namespace {
constexpr GridArithmetic gridMath{"Grid plane dimensions exceed range"};

struct Batch {
    const GridPlaneView& view;
    const GridPlanePolicy& policy;
    GridPlaneScratch& scratch;
    const GridPlaneTarget* target;
    GridPlaneVisitor visitor;
    void* visitorContext;
    int width,horizon,group;
};
template<bool lit>
void compose(const Batch& b,const GridPlaneInterval& s,const GridPlaneMaterials& m) {
    const int top=b.horizon-1-s.row, bottom=b.horizon+s.row;
    const auto& t=*b.target;
    auto* upper=t.pixels+std::size_t(top)*b.width;
    auto* lower=t.pixels+std::size_t(bottom)*b.width;
    auto* mask=t.ceilingMask ? t.ceilingMask+std::size_t(top)*b.width : nullptr;
    // Both planes share a single walk of the covered sample centres. The
    // panorama phase depends on physical x even within a native pair.
    composeHorizontalSpan(upper,s.begin,s.end,s.uv,[](int){return true;},[&](int x,int u,int v) {
        auto floor=m.floor.indices ? m.floor.repeated(u,v) : m.fill;
        if constexpr (lit)
            if (m.floor.indices) {
                const bool emit = s.floorLight.emits() && m.floor.emission[m.floor.repeatedOffset(u, v)];
                if (emit) floor = m.floor.palette[m.floor.repeatedIndex(u, v)];
                if (!emit || !s.floorLight.modulates())
                    floor = s.floorLight.apply(floor, x - s.begin, s.end - s.begin);
            }
        lower[x]=floor;
        bool transparent=false;
        auto color=m.fill;
        if (m.ceiling.indices) {
            const auto index=m.ceiling.repeatedIndex(u,v);
            const auto mapped=m.ceiling.keyAfterTranslation && m.ceiling.translation ?
                m.ceiling.translation[index] : index;
            transparent=mapped==m.ceiling.key;
            color=m.ceiling.rgba(index);
            if constexpr (lit) {
                const bool emit = s.ceilingLight.emits() && m.ceiling.emission[m.ceiling.repeatedOffset(u, v)];
                if (emit) color = m.ceiling.palette[index];
                if (!emit || !s.ceilingLight.modulates())
                    color = s.ceilingLight.apply(color, x - s.begin, s.end - s.begin);
            }
        }
        if (mask) mask[x]=transparent;
        return transparent ? t.panorama.repeated(b.scratch.sky[x]/65536,s.skyUV.v/65536) : color;
    });
}
int skyColumn(const GridPlaneView& view,int group) {
    auto u=std::int64_t(view.panoramaOrigin)+(view.panoramaColumns ? (*view.panoramaColumns)[group] : group);
    if (view.panoramaPeriod) {
        u%=view.panoramaPeriod;
        if (u<0) u+=view.panoramaPeriod;
    }
    return gridMath.narrow(u*65536);
}
void renderCell(const Batch& b,int row,const RayCellInterval& cell) {
    const auto& view=b.view;
    const bool paired=view.scale==1 && view.pairNativeSamples;
    const auto& line=b.scratch.lines[row];
    const int stride=paired ? 2 : 1;
    const int begin=int(std::ceil(cell.enter/stride))*stride;
    const int end=int(std::ceil(std::min(cell.leave,double(b.width))/stride))*stride;
    if (begin>=end) return;
    const int nativeRow = row / view.scale;
    auto m = b.policy.resolve(b.policy.context, cell.x, cell.y, nativeRow);
    if (b.policy.lighting.spatial() && (m.floorSlot>=0 || m.ceilingSlot>=0)) {
        const auto shade=b.policy.lighting.at(cell.x, cell.y, unsigned(nativeRow));
        m.shadeTable=shade.table;
        m.floor.translation=m.ceiling.translation=shade.translation;
    }
    auto covered=[&](int col) {
        return !b.policy.covered || b.policy.covered(b.policy.context,col,row);
    };
    const int top=b.horizon-1-row;
    const auto light = b.policy.lighting.radiance();
    const auto divisions = !paired && light.read && light.subdivisions
                               ? std::min(64u, light.subdivisions(light.context, cell.x, cell.y))
                               : 0u;
    for (int x=begin; x<end;) {
        if (!covered(x)) { ++x; continue; }
        const int sample=paired ? x-x%2 : x;
        int limit=(b.target || b.policy.skyColumns) ? end : x+std::min(end-x,b.group-x%b.group);
        if (paired) limit=std::min(limit,sample+2);
        if (divisions > 1) {
            // Partition the scanline at the next U or V probe boundary.
            // Fixed-point floor is inclusive when travelling backwards.
            const auto trim = [&](int origin, int step) {
                if (!step || x+1 == limit) return;
                const auto t = std::uint16_t(std::uint16_t(origin + std::int64_t(x) * step) * divisions);
                const auto delta = std::int64_t(step) * divisions;
                const int count = 1 + int(delta > 0 ? (65535-t)/delta : t/-delta);
                if (count < limit-x) limit = x+count;
            };
            trim(line.x, line.dx);
            trim(line.y, line.dy);
        }
        int past=x+1;
        while (past < limit && covered(past))
            ++past;
        const int group=x/b.group;
        const int skyRow=top/view.scale;
        const int v=view.panoramaRows ? (*view.panoramaRows)[skyRow] : skyRow;
        GridPlaneInterval span{row,x,past,
            {std::uint16_t(line.x+std::int64_t(sample)*line.dx)*view.texelsPerCell,
             std::uint16_t(line.y+std::int64_t(sample)*line.dy)*view.texelsPerCell,
             paired ? 0 : gridMath.narrow(std::int64_t(line.dx)*view.texelsPerCell),
             paired ? 0 : gridMath.narrow(std::int64_t(line.dy)*view.texelsPerCell)},
            {b.target || b.policy.skyColumns ? 0 : skyColumn(view,group),
             gridMath.narrow(std::int64_t(v)*65536),0,0},
            m.floorSlot,m.ceilingSlot,m.shadeTable};
        if (light.read && (m.floorSlot >= 0 || m.ceilingSlot >= 0)) {
            const auto endpoints = [&](Receiver face) {
                const auto at = [&](int column) {
                    const double u = (line.x + std::int64_t(column)*line.dx) / 65536. - cell.x;
                    const double v = (line.y + std::int64_t(column)*line.dy) / 65536. - cell.y;
                    return light(face,cell.x,cell.y,0,u,v);
                };
                const auto first = at(light.exposure ? x : sample);
                return SpanLight{first, (paired && !light.exposure) || past == x+1 ? first : at(past-1)};
            };
            if (m.floorSlot >= 0) span.floorLight = endpoints(Receiver::Floor);
            if (m.ceilingSlot >= 0) span.ceilingLight = endpoints(Receiver::Ceiling);
            if (m.floorSlot >= 0 && m.floor.emission && light.emits(Receiver::Floor, cell.x, cell.y, 0))
                span.floorLight.enableEmission();
            if (m.ceilingSlot >= 0 && m.ceiling.emission && light.emits(Receiver::Ceiling, cell.x, cell.y, 0))
                span.ceilingLight.enableEmission();
        }
        if (b.visitor) b.visitor(b.visitorContext,span);
        else if (span.floorLight.first | span.floorLight.last | span.ceilingLight.first | span.ceilingLight.last)
            compose<true>(b,span,m);
        else compose<false>(b,span,m);
        x=past;
    }
}
void renderRow(void* context,std::size_t row,GridRayTraversal& cursor) {
    auto& batch=*static_cast<Batch*>(context);
    const auto& line=batch.scratch.lines[row];
    if (!line.dx && !line.dy) {
        if (line.x>=0 && line.y>=0 && line.x/65536<batch.view.gridWidth && line.y/65536<batch.view.gridHeight)
            renderCell(batch,int(row),{int(line.x/65536),int(line.y/65536),0,double(batch.width),0,0});
        return;
    }
    RayCellInterval cell;
    while (cursor.next(cell) && cell.enter<batch.width) renderCell(batch,int(row),cell);
}

}
void renderGridPlanes(const GridPlaneView& v,const GridPlanePolicy& policy,GridPlaneScratch& scratch,
    RenderWorkers& workers,const GridPlaneTarget* target,GridPlaneVisitor visitor,void* context) {
    if (!v.distances || !policy.resolve || v.gridWidth<=0 || v.gridHeight<=0 ||
        v.scale<=0 || v.nativeWidth<=0 || v.nativeWidth%2 || v.nativeHalfHeight<=0 ||
        v.texelsPerCell<=0 || v.texelsPerCell>32768 || v.focalLength<=0 || v.panoramaGroup<=0 ||
        v.panoramaPeriod<0 ||
        (v.panoramaColumns && v.panoramaColumns->size()<=std::size_t((v.nativeWidth-1)/v.panoramaGroup)) ||
        (v.panoramaRows && v.panoramaRows->size()<std::size_t(v.nativeHalfHeight)) ||
        bool(target)==bool(visitor) || (target && (!target->pixels || !target->panorama.indices ||
        !target->panorama.palette || target->panorama.width<=0 || target->panorama.height<=0)))
        throw std::invalid_argument("Invalid grid plane inputs");
    Batch batch{v, policy, scratch, target, visitor, context,
                gridMath.narrow(std::int64_t(v.nativeWidth) * v.scale),
                gridMath.narrow(std::int64_t(v.nativeHalfHeight) * v.scale),
                gridMath.narrow(std::int64_t(v.panoramaGroup) * v.scale)};
    gridMath.narrow(std::int64_t(batch.horizon) * 2);
    const int focal = gridMath.narrow(std::int64_t(v.focalLength) * v.scale);
    if (target && policy.skyColumns) throw std::invalid_argument("Sky table requires an interval visitor");
    if (auto* columns=target ? &scratch.sky : policy.skyColumns) {
        columns->resize(batch.width);
        for (int x=0;x<batch.width;++x) (*columns)[x]=skyColumn(v,x/batch.group);
    }
    scratch.lines.resize(batch.horizon);
    scratch.rays.resize(batch.horizon);
    for (int r=0;r<batch.horizon;++r) {
        const int depth=(r+1)%v.scale==0 ? v.distances[(r+1)/v.scale-1] :
            gridMath.narrow((std::int64_t(v.distances[0])*v.scale+(r+1)/2)/(r+1));
        if (depth<=0) throw std::invalid_argument("Nonpositive row depth");
        // Divide before the fixed-point products to preserve the native step.
        const int step = depth / focal;
        const int dx = gridMath.product16(step, v.forwardY);
        const int dy = gridMath.narrow(-std::int64_t(gridMath.product16(step, v.forwardX)));
        const auto x=std::int64_t(v.x)+gridMath.product16(depth,v.forwardX)-std::int64_t(batch.width/2)*dx;
        const auto y=std::int64_t(v.y)+gridMath.product16(depth,v.forwardY)-std::int64_t(batch.width/2)*dy;
        scratch.lines[r]={x,y,dx,dy};
        // Half a fixed unit selects the positive cell on exact sample boundaries.
        scratch.rays[r]={{(x+.5)/65536,(y+.5)/65536},{dx/65536.,dy/65536.}};
    }
    workers.visitGridRays({{0,0},v.gridWidth,v.gridHeight,1},scratch.rays.data(),scratch.rays.size(),renderRow,&batch);
}
}
