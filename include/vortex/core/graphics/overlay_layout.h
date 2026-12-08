#pragma once
#include "vortex/core/graphics/frame_operations.h"
#include <limits>
#include <vector>


namespace vortex {
// The top portion is an overlay on a world view. Row-specific left and right
// margins may be anchored to the viewport edges. Below it the logical image
// is centred, with caller-selected edge colors outside its horizontal extent.
struct OverlayLayout {
    int width,height,logicalWidth,viewRows,logicalRows;
    bool fractionalCenter;
    double scale() const { return double(height)/viewRows; }
    double base() const { return width/scale(); }
    double inset() const { const double x=(base()-logicalWidth)*.5; return fractionalCenter ? x : std::floor(x); }
    int rows() const { return int(std::lround(scale()*logicalRows)); }
    int margin(int requested) const {
        return base()>logicalWidth ? std::clamp(requested,0,logicalWidth/2) : 0;
    }
    // Panel samples outside [0,logicalWidth) select the corresponding edge color.
    int panelColumn(int x) const {
        return int(std::clamp(std::floor(x/scale()-inset()),-1.,double(logicalWidth)));
    }
    int panelRow(int y) const {
        return std::min(int((y-height)/scale()),logicalRows-viewRows-1);
    }
    bool valid() const {
        return width>0 && height>0 && logicalWidth>0 && viewRows>0 && logicalRows>=viewRows &&
               scale()*logicalRows<=std::numeric_limits<int>::max();
    }
    bool operator==(const OverlayLayout& o) const {
        return width==o.width && height==o.height && logicalWidth==o.logicalWidth &&
               viewRows==o.viewRows && logicalRows==o.logicalRows && fractionalCenter==o.fractionalCenter;
    }
};

// Per-view, reusable logical-to-physical mapping. Columns have three possible
// placements in order: centered, attached left, attached right. Both backends
// consume these same centres and half-open intervals.
class OverlayCoordinates {
public:
    struct Interval { int first,past; };
    struct Column { int sample; std::array<Interval,3> placement; };
    struct Row { int sample; Interval coverage; };
    bool prepare(const OverlayLayout& layout) {
        if (!layout.valid()) return false;
        if (layout==layout_) return true;
        layout_={};
        const auto scale=layout.scale(),inset=layout.inset(),base=layout.base();
        const PixelAxis xs{scale,layout.width},ys{scale,layout.height};
        columns_.resize(layout.logicalWidth);
        for (int x=0;x<layout.logicalWidth;++x) {
            auto& col=columns_[x];
            col.sample=xs.sample(inset+x);
            const double origins[]={inset+x,double(x),base-layout.logicalWidth+x};
            for (int k=0;k<3;++k) col.placement[k]={xs.edge(origins[k]),xs.edge(origins[k]+1)};
        }
        rows_.resize(layout.viewRows);
        for (int y=0;y<layout.viewRows;++y) rows_[y]={ys.sample(y),{ys.edge(y),ys.edge(y+1)}};
        panelColumns_.resize(layout.width);
        for (int x=0;x<layout.width;++x) panelColumns_[x]=layout.panelColumn(x);
        panelRows_.resize(layout.rows()-layout.height);
        for (int y=layout.height;y<layout.rows();++y) panelRows_[y-layout.height]=layout.panelRow(y);
        layout_=layout;
        return true;
    }
    const Column& column(int x) const { return columns_[x]; }
    const Row& row(int y) const { return rows_[y]; }
    int panelColumn(int x) const { return panelColumns_[x]; }
    int panelRow(int y) const { return panelRows_[y-layout_.height]; }
private:
    OverlayLayout layout_{};
    std::vector<Column> columns_;
    std::vector<Row> rows_;
    std::vector<int> panelColumns_,panelRows_;
};

// Physical half-open edges are rounded; sample centres truncate after scaling.
// EdgeWidth(y) gives the anchored margin in logical pixels for that row.
template<class EdgeWidth,class PanelEdge>
bool composeOverlay(const OverlayLayout& l,const std::vector<std::uint32_t>& world,
                    const std::vector<std::uint32_t>& overlay,std::vector<std::uint32_t>& output,
                    EdgeWidth edgeWidth,PanelEdge panelEdge,OverlayCoordinates* prepared=nullptr) {
    if (&world==&output || &overlay==&output || !l.valid() || world.size()!=std::size_t(l.width)*l.height ||
        overlay.size()!=std::size_t(l.logicalWidth)*l.logicalRows ||
        output.size()!=std::size_t(l.width)*l.rows()) return false;
    OverlayCoordinates temporary;
    auto& coords=prepared ? *prepared : temporary;
    if (!coords.prepare(l)) return false;
    const bool direct=l.height==l.viewRows && l.inset()>=0 && l.inset()==std::floor(l.inset());
    const int inset=direct ? int(l.inset()) : 0;
    std::copy(world.begin(),world.end(),output.begin());
    for (int y=0;y<l.viewRows;++y) {
        const int corner=l.margin(edgeWidth(y));
        const auto& row=coords.row(y);
        const auto* source=world.data()+std::size_t(row.sample)*l.width;
        const auto* ink=overlay.data()+std::size_t(y)*l.logicalWidth;
        if (direct) {
            auto* target=output.data()+std::size_t(y)*l.width;
            for (int x=0;x<l.logicalWidth;++x) if (source[inset+x]!=ink[x]) {
                const int placed=x<corner ? x : x>=l.logicalWidth-corner ? l.width-l.logicalWidth+x : inset+x;
                target[placed]=ink[x];
            }
            continue;
        }
        for (int x=0;x<l.logicalWidth;++x) {
            const auto& col=coords.column(x);
            if (source[col.sample]==ink[x]) continue;
            const auto range=col.placement[x<corner ? 1 : x>=l.logicalWidth-corner ? 2 : 0];
            for (int dy=row.coverage.first;dy<row.coverage.past;++dy)
                std::fill_n(output.data()+std::size_t(dy)*l.width+range.first,range.past-range.first,ink[x]);
        }
    }
    int previous=-1;
    for (int y=l.height;y<l.rows();++y) {
        const int row=coords.panelRow(y);
        auto* destination=output.data()+std::size_t(y)*l.width;
        if (row==previous) { std::copy_n(destination-l.width,l.width,destination); continue; }
        previous=row;
        const auto* source=overlay.data()+std::size_t(row+l.viewRows)*l.logicalWidth;
        const auto left=panelEdge(row,false),right=panelEdge(row,true);
        if (direct) {
            std::fill_n(destination,inset,left);
            std::copy_n(source,l.logicalWidth,destination+inset);
            std::fill(destination+inset+l.logicalWidth,destination+l.width,right);
            continue;
        }
        for (int x=0;x<l.width;++x) {
            const int u=coords.panelColumn(x);
            destination[x]=u<0 ? left : u>=l.logicalWidth ? right : source[u];
        }
    }
    return true;
}
}
