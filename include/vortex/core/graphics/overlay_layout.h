#pragma once
#include "vortex/core/graphics/frame_operations.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <vector>

namespace vortex {
// Resolve equal-size frames in declaration order. Zero or the current key
// exposes the next backing pixel. Its value participates in subsequent steps.
// Subranges use linear offsets. Unaffected pixels are copied from the input.
struct KeyedBacking {
    const std::vector<std::uint32_t>& pixels;
    std::uint32_t key=0;
};
inline bool composeKeyed(const std::vector<std::uint32_t>& input,
                         std::initializer_list<KeyedBacking> layers,
                         std::vector<std::uint32_t>& output,
                         std::size_t first=0,std::size_t count=SIZE_MAX) {
    if (&input==&output || first>input.size()) return false;
    if (count==SIZE_MAX) count=input.size()-first;
    if (count>input.size()-first) return false;
    for (const auto& layer:layers)
        if (&output==&layer.pixels || layer.pixels.size()!=input.size()) return false;
    output.resize(input.size());
    std::copy_n(input.begin(),first,output.begin());
    const auto end=first+count;
    for (auto i=first;i<end;++i) {
        auto pixel=input[i];
        for (const auto& layer:layers)
            if (!pixel || pixel==layer.key) pixel=layer.pixels[i];
        output[i]=pixel;
    }
    std::copy(input.begin()+end,input.end(),output.begin()+end);
    return true;
}

struct OverlayInset {
    // Physical destination origin, source dimensions in texels and integer magnification.
    // The inset uses a full logical canvas (viewRows == logicalRows).
    // Zoom zero selects the original full-view, center-sample comparison.
    int x{},y{},width{},height{},zoom{};
    // Skip source rows before magnification (e.g. asymmetric horizons).
    int cropTop{};
    bool fits(int w,int h) const {
        if (!zoom) return cropTop==0;
        return zoom>0 && cropTop>=0 && cropTop<height && height<=std::numeric_limits<int>::max()/zoom &&
               x>=0 && x<w && y>=0 && y<h && width>0 && width<=(w-x)/zoom && height-cropTop<=(h-y)/zoom;
    }
    bool operator==(const OverlayInset& o) const {
        return x==o.x && y==o.y && width==o.width && height==o.height && zoom==o.zoom && cropTop==o.cropTop;
    }
};
// The top portion is an overlay on a world view. Row-specific left and right
// margins may be anchored to the viewport edges. Below it the logical image
// is centred, with caller-selected edge colors outside its horizontal extent.
struct OverlayLayout {
    int width,height,logicalWidth,viewRows,logicalRows;
    bool fractionalCenter;
    OverlayInset insetWorld{};
    double scale() const { return double(height)/viewRows; }
    double base() const { return width/scale(); }
    // Preserve logical pixel aspect when the world extends to the sides.
    float displayAspect(float logicalAspect) const {
        return logicalAspect*(width/(logicalWidth*float(scale())));
    }
    struct Output { int width,height; float aspect; };
    // Target size before centering. A logical target includes the complete
    // overlay, a bare world fills its drawable. An aspect of zero disables
    // centering. Invalid layouts have no output.
    Output output(bool withOverlay,bool logical=false,float aspect=0) const {
        if (!valid() || (logical && !withOverlay) || (insetWorld.zoom && logical)) return {};
        if (logical) return {logicalWidth,logicalRows,aspect};
        if (!withOverlay) return {width,height,0};
        return {width,rows(),displayAspect(aspect)};
    }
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
               (!insetWorld.zoom || logicalRows==viewRows) && insetWorld.fits(width,height) &&
               scale()*logicalRows<=std::numeric_limits<int>::max();
    }
    bool operator==(const OverlayLayout& o) const {
        return width==o.width && height==o.height && logicalWidth==o.logicalWidth &&
               viewRows==o.viewRows && logicalRows==o.logicalRows && fractionalCenter==o.fractionalCenter && insetWorld==o.insetWorld;
    }
};

// Capture the centred logical viewport before drawing over it. The HUD
// panel below the view is left untouched. Same pixel centres as composeOverlay.
// Frames use tightly packed rows. With a shorter 1:1 view, copy only present
// rows. Zoom zero uses the layout. A positive zoom selects an explicit
// integer source step for clipped frames (one below 1x, fractional if
// requested above 1x). Insets use separate key-only semantics. Invalid
// sizes, aliases or negative zoom leave the destination unchanged.
inline bool captureOverlay(const OverlayLayout& layout,const std::vector<std::uint32_t>& world,
                           std::vector<std::uint32_t>& logical,int zoom=0) {
    if (zoom<0 || &world==&logical || !layout.valid() || layout.insetWorld.zoom ||
        std::uint64_t(layout.width)*layout.height!=world.size() ||
        std::uint64_t(layout.logicalWidth)*layout.logicalRows!=logical.size()) return false;
    if (layout.width==layout.logicalWidth && layout.height<=layout.viewRows) {
        std::copy(world.begin(),world.end(),logical.begin());
        return true;
    }
    double scale=layout.scale(),inset=layout.inset();
    if (zoom && (!layout.fractionalCenter || layout.height<=layout.viewRows)) {
        const int step=layout.height<=layout.viewRows ? 1 : zoom;
        scale=step;
        // Integer zoom truncates both the source width and the signed offset.
        const int sourceWidth = layout.width / step;
        const int centeredOffset = (sourceWidth - layout.logicalWidth) / 2;
        inset = centeredOffset;
    }
    blitNearest(world.data(),layout.width,layout.height,layout.width,logical.data(),layout.logicalWidth,
                layout.logicalWidth,layout.viewRows,inset,0,scale,scale);
    return true;
}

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

// A captured logical framebuffer compares each texel with the original
// world sample. A sparse overlay reserves zero for transparency. Insets
// always use zero transparency. Physical half-open edges are rounded; sample centres truncate after scaling.
// With an inset world, zero overlay pixels preserve the magnified source and
// every other overlay pixel covers it. Uncovered space outside the source is black.
// EdgeWidth(y) gives the anchored margin in logical pixels for that row.
enum class OverlayKey { capturedWorld, zero };
template<class EdgeWidth,class PanelEdge>
bool composeOverlay(const OverlayLayout& l,const std::vector<std::uint32_t>& world,
                    const std::vector<std::uint32_t>& overlay,std::vector<std::uint32_t>& output,
                    EdgeWidth edgeWidth,PanelEdge panelEdge,OverlayCoordinates* prepared,
                    OverlayKey key) {
    const auto& view=l.insetWorld;
    const int sourceWidth=view.zoom ? view.width : l.width;
    const int sourceHeight=view.zoom ? view.height : l.height;
    if (&world==&output || &overlay==&output || !l.valid() || world.size()!=std::size_t(sourceWidth)*sourceHeight ||
        overlay.size()!=std::size_t(l.logicalWidth)*l.logicalRows ||
        output.size()!=std::size_t(l.width)*l.rows()) return false;
    OverlayCoordinates temporary;
    auto& coords=prepared ? *prepared : temporary;
    if (!coords.prepare(l)) return false;
    const bool direct=l.height==l.viewRows && l.inset()>=0 && l.inset()==std::floor(l.inset());
    const int inset=direct ? int(l.inset()) : 0;
    if (view.zoom) {
        std::fill_n(output.begin(),std::size_t(l.width)*l.height,255u);
        blitNearest(world.data()+std::size_t(view.cropTop)*view.width,
                    view.width,view.height-view.cropTop,view.width,
                    output.data()+std::size_t(view.y)*l.width+view.x,l.width,
                    view.width*view.zoom,(view.height-view.cropTop)*view.zoom,0,0,1.0/view.zoom,1.0/view.zoom);
    } else std::copy(world.begin(),world.end(),output.begin());
    for (int y=0;y<l.viewRows;++y) {
        const int corner=l.margin(edgeWidth(y));
        const auto& row=coords.row(y);
        const auto* source=view.zoom || key==OverlayKey::zero ? nullptr
            : world.data()+std::size_t(row.sample)*l.width;
        const auto* ink=overlay.data()+std::size_t(y)*l.logicalWidth;
        if (direct) {
            auto* target=output.data()+std::size_t(y)*l.width;
            for (int x=0;x<l.logicalWidth;++x) if (ink[x]!=(source ? source[inset+x] : 0u)) {
                const int placed=x<corner ? x : x>=l.logicalWidth-corner ? l.width-l.logicalWidth+x : inset+x;
                target[placed]=ink[x];
            }
            continue;
        }
        for (int x=0;x<l.logicalWidth;++x) {
            const auto& col=coords.column(x);
            if (ink[x]==(source ? source[col.sample] : 0u)) continue;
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

template<class EdgeWidth,class PanelEdge>
bool composeOverlay(const OverlayLayout& layout,const std::vector<std::uint32_t>& world,
                    const std::vector<std::uint32_t>& overlay,std::vector<std::uint32_t>& output,
                    EdgeWidth edgeWidth,PanelEdge panelEdge,OverlayCoordinates* prepared=nullptr) {
    return composeOverlay(layout,world,overlay,output,edgeWidth,panelEdge,prepared,OverlayKey::capturedWorld);
}

// Compose a zero-transparent overlay with no side anchors and black panel
// extensions. Sizes the caller-owned output, keeping the input frames intact.
inline bool composeOverlay(const OverlayLayout& layout,const std::vector<std::uint32_t>& world,
                           const std::vector<std::uint32_t>& overlay,std::vector<std::uint32_t>& output,
                           OverlayCoordinates* prepared=nullptr) {
    if (&world==&output || &overlay==&output || !layout.valid() || layout.rows()<=0 ||
        std::size_t(layout.width)>output.max_size()/layout.rows()) return false;
    output.resize(std::size_t(layout.width)*layout.rows());
    return composeOverlay(layout,world,overlay,output,[](int){return 0;},[](int,bool){return 0u;},prepared,OverlayKey::zero);
}
}
