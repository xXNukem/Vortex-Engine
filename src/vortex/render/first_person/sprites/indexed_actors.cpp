#include "vortex/render/first_person/sprites/indexed_actors.h"
#include "vortex/core/math/fixed_point.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <stdexcept>
#include <vector>

namespace vortex::sprites {
const IndexedSpriteColumns& IndexedActorLayer::prepare(const GridObjectView& view,
        const IndexedActorBatch& actors,const IndexedPanelBatch* panels) {
    first_person::primaryDepths(view.hits,depths_);
    return prepare(view.camera,depths_,view.lighting,actors,panels);
}

const IndexedSpriteColumns& IndexedActorLayer::prepare(const IndexedProjection& view,
        const std::vector<std::uint32_t>& depths,const IndexedLighting& lights,
        const IndexedActorBatch& actors,const IndexedPanelBatch* panels) {
    if ((actors.count && !actors.read) || (panels && panels->count && (!panels->select || !panels->material)))
        throw std::invalid_argument("Incomplete indexed layer");
    attributes_.clear();
    attributes_.reserve(actors.count);
    prepareIndexedActors(actors.count,actors.directions,[&](std::size_t i) {
        const auto actor=actors.read(i);
        attributes_.push_back({actor.selector,actor.fallbackTable,actor.oddCellColor,actor.selfLit});
        return actor.pose;
    },placements_);
    const auto style=[&](std::size_t i,int size) {
        const auto& a=attributes_[i];
        const auto& p=placements_[i];
        const auto shade=a.selector ? lights.resolve(*a.selector,size,a.fallbackTable)
            : lights.at(int(math::fixedFloor<65536>(p.x)),int(math::fixedFloor<65536>(p.y)),size);
        auto result=IndexedSpriteStyle::shaded(shade,a.oddCellColor);
        const auto light = lights.radiance();
        if (a.selfLit) return result;
        if (light.billboard) {
            result.vertical = light.billboard(light.context, p.x / 65536., p.y / 65536., p.image);
            result.emission = result.vertical->emission;
            if (light.exposure) {
                auto& v = *result.vertical;
                v.top = light.encode(v.top);
                v.middle = light.encode(v.middle);
                v.bottom = light.encode(v.bottom);
            }
        } else if (!a.selector && light.read) {
            const int x=int(math::fixedFloor<65536>(p.x)), y=int(math::fixedFloor<65536>(p.y));
            result.gain=lights.radiance()(Receiver::Actor,x,y,0,p.x/65536.-x,p.y/65536.-y);
        }
        return result;
    };
    if (!panels) {
        prepareIndexedSprites(view,actors.bank,placements_,depths,lights,sprites_,spans_,style);
        return spans_.columns;
    }
    if (view.x<INT32_MIN || view.x>INT32_MAX || view.y<INT32_MIN || view.y>INT32_MAX)
        throw std::invalid_argument("Panel camera outside signed 16.16");
    prepareIndexedBillboards(view,actors.bank,placements_,depths,style,sprites_,true);
    const first_person::SegmentView camera{int(view.x),int(view.y),view.dx,view.dy,
        view.logicalWidth,view.scale,view.focalPixels,view.sizeNumerator,
        panels->leftSlope,panels->rightSlope,panels->rightClipDivisorSlope};
    panels_.prepare({camera,view,actors.bank,sprites_,depths},panels->count,std::cref(panels->select),
        [&](const auto& actor) { return actor.placement>=panels->lateFrom; },
        [&](const auto& a,const auto& b) {
            return panels->before ? panels->before(a,b) : a.depth>b.depth;
        },[&](auto id,const auto& segment) {
            auto m=panels->material(id,segment);
            if (m.cell) m.light=lights.selector(m.cell->first,m.cell->second,m.light);
            m.radiance=lights.radiance();
            return m;
        },[&](auto selector,int size) {
            return IndexedSpriteStyle::shaded(lights.resolve(selector,size));
        },[&](const auto& actor) { if (panels->observe) panels->observe(actor); },spans_);
    return spans_.columns;
}
}
