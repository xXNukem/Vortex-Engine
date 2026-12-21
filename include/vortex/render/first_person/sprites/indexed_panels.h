#pragma once
#include "vortex/render/first_person/raycast/projected_segment.h"
#include "vortex/render/first_person/sprites/indexed_billboards.h"
#include "vortex/render/first_person/sprites/sprite_sampling.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace vortex::sprites {
struct IndexedPanel {
    first_person::FixedSegment endpoints;
    IndexedSplit64 split{};
};

// Exact conversion from unit-cell coordinates to the segment projector's
// 16.16 domain. The full frame must lie within its +/-8192-cell range.
inline first_person::FixedSegment panelFrame(const OpeningCell& cell) {
    if (cell.x < -8192 || cell.x >= 8192 || cell.y < -8192 || cell.y >= 8192)
        throw std::invalid_argument("Panel cell outside projection range");
    const auto frame=cell.frame();
    return {int(frame.a.x*65536),int(frame.a.y*65536),int(frame.b.x*65536),int(frame.b.y*65536)};
}

// Missing or passive IDs return no panel. A mapped driven ID produces one
// frame and its current split. Fully open frames leave the ordered draw list
// before any material resolution, visibility event or span generation.
inline std::optional<IndexedPanel> openingPanel(const OpeningGroups& groups,std::size_t id,
                                                bool shareCenter=false) {
    const auto pose=groups.pose(id);
    if (!pose) return {};
    return IndexedPanel{panelFrame(groups.cell(id)),openingSplit(*pose,shareCenter)};
}

// Alternating logical cells, optionally quantizing native half-heights
// down to pairs of rows and saturating at one row from the viewport edge.
struct PanelStipple {
    std::uint8_t color;
    bool odd=true,pairedRows=false;
};
struct IndexedPanelMaterial {
    const std::uint8_t* indices{}; // Borrowed column-major 64-square plane.
    std::optional<PanelStipple> stipple{}; // Replaces the texture if present.
    int heightLimit=INT32_MAX; // Exclusive native texture dispatch bound.
    std::uint8_t light{}; // Selector for the per-column style callback.
    // In IndexedActorLayer an optional spatial selector takes precedence.
    std::optional<std::pair<int,int>> cell{};
    IndexedRadiance radiance{};
    const std::uint8_t* emission{};
};
struct IndexedPanelScene {
    const first_person::SegmentView& projection;
    const IndexedProjection& view;
    const Bank& bank;
    const std::vector<IndexedBillboard>& sprites;
    const std::vector<std::uint32_t>& primaryDepth;
};

// Primary walls win equal-depth ties. Call once per visible projected column.
template<class Visit>
void visitPanelColumns(const first_person::ProjectedSegment& panel,const std::vector<std::uint32_t>& depths,Visit visit) {
    for (const auto& column:panel.columns) if (column.depth<depths.at(column.x)) visit(column);
}
struct MixedSurface {
    bool panel;
    std::size_t index;
    std::int64_t depth;
    int height;
};

// Compose projected billboards and oriented panels. Early billboards keep
// their prepared order. Panels are inserted in record order, then late
// billboards in placement order. before(new, existing) selects precedence,
// including depth/height ties. Observers may emit spans or record game hits.
// Scratch belongs to one render context. Projections are borrowed during emit.
// A projected height sum outside MixedSurface's int range throws overflow_error.
class IndexedPanels {
public:
    template<class Select,class Late,class Before,class Panel,class Sprite>
    void compose(const first_person::SegmentView& view,const std::vector<IndexedBillboard>& sprites,
                 std::size_t count,Select select,Late late,Before before,Panel emitPanel,Sprite emitSprite) {
        order_.clear();
        late_.clear();
        for (std::size_t i=0;i<sprites.size();++i) {
            if (late(sprites[i])) late_.push_back(i);
            else order_.push_back({false,i,sprites[i].depth,0});
        }
        auto insert=[&](MixedSurface item) {
            order_.insert(std::find_if(order_.begin(),order_.end(),
                [&](const auto& other){return before(item,other);}),item);
        };
        std::size_t used=0;
        for (std::size_t i=0;i<count;++i) {
            const std::optional<IndexedPanel> panel=select(i);
            if (!panel || panel->split.empty()) continue;
            if (used==panels_.size()) panels_.emplace_back();
            auto& projection=panels_[used];
            if (!first_person::projectTexturedSegment(view,panel->endpoints,projection.segment)) continue;
            projection.id=i;
            projection.split=panel->split;
            const auto& segment=projection.segment;
            if (segment.firstHeight > std::numeric_limits<int>::max() - segment.lastHeight)
                throw std::overflow_error("Panel height exceeds ordering range");
            const int height = segment.firstHeight + segment.lastHeight;
            insert({true, used++, segment.firstDepth, height});
        }
        std::sort(late_.begin(),late_.end(),[&](auto a,auto b){return sprites[a].placement<sprites[b].placement;});
        for (auto i:late_) insert({false,i,sprites[i].depth,0});
        for (const auto& item:order_) {
            if (item.panel) {
                const auto& panel=panels_[item.index];
                emitPanel(panel.id,panel.segment,panel.split);
            } else emitSprite(sprites[item.index]);
        }
    }

    // Prepare the complete mixed layer, including primary clipping, keyed
    // split textures, stipple and billboard spans. Resolve a material once
    // per projected panel and style(light,halfHeight) per visible textured
    // column. observe receives the prepared billboards in draw order, even
    // when retained as ordering anchors. Borrow all inputs synchronously.
    // Discard output on error. Tests in opening_system.cpp.
    template<class Select,class Late,class Before,class Material,class Style,class Observe>
    void prepare(const IndexedPanelScene& scene,std::size_t count,Select select,Late late,Before before,
                 Material material,Style style,Observe observe,IndexedSpriteSpans& output) {
        const auto& view=scene.view;
        const int scale=view.scale;
        if (scene.projection.width!=view.logicalWidth || scene.projection.scale!=scale ||
            scale<1 || scale>16 || view.logicalWidth<2 || view.logicalWidth>4096 ||
            view.logicalHeight<2 || view.logicalHeight>INT32_MAX/scale ||
            scene.primaryDepth.size() != std::size_t(view.logicalWidth) * std::size_t(scale))
            throw std::invalid_argument("Incompatible panel projection");
        const int horizon=(view.logicalHeight/2)*scale;
        output.columns.resize(scene.primaryDepth.size());
        for (auto& column:output.columns) column.clear();
        compose(scene.projection,scene.sprites,count,select,late,before,
            [&](auto id,const auto& panel,IndexedSplit64 split) {
                const IndexedPanelMaterial surface=material(id,panel);
                if (!surface.stipple && !surface.indices)
                    throw std::invalid_argument("Missing panel material");
                visitPanelColumns(panel,scene.primaryDepth,[&](const auto& col) {
                    auto& dst=output.columns[col.x];
                    if (surface.stipple) {
                        const auto mask=*surface.stipple;
                        double half=col.physicalHalfHeight;
                        if (scale==1 && mask.pairedRows)
                            half=col.halfHeight>=horizon-1 ? horizon : 2*(col.halfHeight/2);
                        const int first=coverageEdge(horizon-half,view.logicalHeight*scale);
                        const int past=coverageEdge(horizon+half,view.logicalHeight*scale);
                        first_person::appendStippledColumn(dst,first,past,scale,
                            int(mask.odd) ^ (col.x/scale & 1),mask.color);
                    } else if (col.halfHeight<surface.heightLimit) {
                        auto tint=style(surface.light,col.halfHeight);
                        if (surface.radiance.read && surface.cell) {
                            const auto at = [&](double v) {
                                return surface.radiance(Receiver::Panel, surface.cell->first,
                                                        surface.cell->second, unsigned(id),
                                                        col.lightU >= 0 ? col.lightU : (col.u + .5) / 64., v);
                            };
                            tint.vertical = IndexedBillboardLight{at(.01), at(.5), at(.99)};
                            if (surface.emission &&
                                surface.radiance.emits(Receiver::Panel, surface.cell->first,
                                                       surface.cell->second, unsigned(id)))
                                tint.emission = surface.emission;
                        }
                        appendSplitIndexedColumn64(surface.indices,col.u,split,tint,
                            col.x,horizon,scale,col.halfHeight,col.physicalHalfHeight+scale,dst);
                    }
                });
            },[&](const IndexedBillboard& sprite) {
                observe(sprite);
                appendIndexedSpriteSpans(view,scene.bank,sprite,output);
            });
    }
private:
    struct Projection { std::size_t id; IndexedSplit64 split; first_person::ProjectedSegment segment; };
    std::vector<Projection> panels_;
    std::vector<MixedSurface> order_;
    std::vector<std::size_t> late_;
};

}
