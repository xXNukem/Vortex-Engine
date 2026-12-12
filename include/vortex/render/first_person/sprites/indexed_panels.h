#pragma once
#include "vortex/render/first_person/raycast/projected_segment.h"
#include "vortex/render/first_person/sprites/indexed_billboards.h"
#include <algorithm>

namespace vortex::sprites {
struct IndexedPanel {
    first_person::FixedSegment endpoints;
    IndexedSplit64 split{};
};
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
            if (!panel) continue;
            if (used==panels_.size()) panels_.emplace_back();
            auto& projection=panels_[used];
            if (!first_person::projectTexturedSegment(view,panel->endpoints,projection.segment)) continue;
            projection.id=i;
            projection.split=panel->split;
            const auto& segment=projection.segment;
            insert({true,used++,segment.firstDepth,segment.firstHeight+segment.lastHeight});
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
private:
    struct Projection { std::size_t id; IndexedSplit64 split; first_person::ProjectedSegment segment; };
    std::vector<Projection> panels_;
    std::vector<MixedSurface> order_;
    std::vector<std::size_t> late_;
};

// Primary walls win equal-depth ties. Call once per visible projected column.
template<class Visit>
void visitPanelColumns(const first_person::ProjectedSegment& panel,const std::vector<std::uint32_t>& depths,Visit visit) {
    for (const auto& column:panel.columns) if (column.depth<depths.at(column.x)) visit(column);
}
}
