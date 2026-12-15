#include "vortex/render/first_person/indexed_grid.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

namespace vortex::first_person {
namespace {
int extent(int count,int scale,int halves=1) {
    if (count<=0 || scale<=0 || count>std::numeric_limits<int>::max()/halves/scale)
        throw std::invalid_argument("Invalid grid extent");
    return count*scale*halves;
}
struct Sources {
    const IndexedGridView& view;
    static GridPlaneMaterials cell(void* data,int x,int y,int) {
        const auto& v=static_cast<Sources*>(data)->view;
        const auto index=std::size_t(y)*v.planes.gridWidth+x;
        const auto fill=v.palette[v.fill];
        if (v.visible && !v.visible[index].load(std::memory_order_relaxed)) return {-1,-1,{},{},{},fill};
        const auto slots=v.tiles(v.context,x,y);
        const auto image=[&](int slot,int key) {
            if (slot<0) return IndexedMaterial{};
            auto material=v.image(v.context,unsigned(slot));
            if (!material.indices || material.width<=0 || material.height<=0)
                throw std::invalid_argument("Missing grid plane material");
            material.palette=v.palette.data();
            material.key=key;
            material.translation=nullptr;
            return material;
        };
        return {slots.floor,slots.ceiling,{},image(slots.floor,-1),image(slots.ceiling,v.ceilingKey),fill};
    }
    static bool visible(void* data,int x,int row) {
        const auto& v=static_cast<Sources*>(data)->view;
        const auto& hit=(*v.hits)[x];
        return !hit.kind || row-v.planes.scale>=hit.scale;
    }
};
}
int IndexedGridView::width() const { return extent(planes.nativeWidth,planes.scale); }
int IndexedGridView::height() const { return extent(planes.nativeHalfHeight,planes.scale,2); }
void IndexedGridFrame::planes(RenderWorkers& workers,const IndexedGridView& v,const GridPlaneTarget* target,
                              GridPlaneVisitor visitor,void* context,std::vector<std::int32_t>* skyColumns) {
    if (!v.tiles || !v.image || v.ceilingKey< -1 || v.ceilingKey>255 ||
        (v.hits && v.hits->size()!=std::size_t(v.width())) ||
        (v.visible && (v.planes.gridHeight<=0 || v.visibleCount/v.planes.gridHeight<std::size_t(v.planes.gridWidth))))
        throw std::invalid_argument("Incomplete grid plane data");
    Sources sources{v};
    const GridPlanePolicy policy{&sources,Sources::cell,v.hits ? Sources::visible : nullptr,v.lighting,skyColumns};
    renderGridPlanes(v.planes,policy,scratch_,workers,target,visitor,context);
}
bool IndexedGridFrame::render(RenderWorkers& workers,const IndexedGridView& v,std::vector<std::uint32_t>& pixels,
                              std::vector<std::uint8_t>* mask) {
    const auto width=v.width(),height=v.height();
    if (columns.width()!=width || columns.height()!=height || std::size_t(width)>pixels.max_size()/height)
        throw std::invalid_argument("Indexed grid frame dimensions disagree");
    const auto count=std::size_t(width)*height;
    // The indexed GPU pass also clears to index zero before palette
    // resolution (including the portion outside the grid and masked holes).
    pixels.assign(count,v.palette[0]);
    if (mask) mask->assign(count/2,0);
    auto sky=v.panorama;
    sky.palette=v.palette.data();
    const GridPlaneTarget target{pixels.data(),mask ? mask->data() : nullptr,sky};
    planes(workers,v,&target);
    return columns.compose(workers,v.palette,pixels);
}
}
