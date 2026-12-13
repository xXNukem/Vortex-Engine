#pragma once
#include "pixel_canvas.h"
#include "vortex/core/geometry/point.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <vector>

namespace vortex {

// Pixel radii are inclusive. Equal kinds may form a cluster. A displaced
// label retains its anchor. Paint leader, background and border in that order,
// then draw any icon or text at (x,y). See tests/vortex/map_view.cpp.
template<class Kind>
struct MapLabel {
    Kind kind;
    int anchorX,anchorY,x,y,radiusX,radiusY;
    unsigned count;

    template<class Pixel>
    void draw(const PixelCanvas<Pixel>& target,Pixel ink,Pixel fill,Pixel leader,unsigned dash=0) const {
        const auto extent=[](int center,int radius) {
            return radius>=0 && radius<=INT_MAX/2 && center>=INT_MIN+radius && center<=INT_MAX-radius;
        };
        if (!extent(x,radiusX) || !extent(y,radiusY))
            throw std::invalid_argument("Invalid map label bounds");
        if (x!=anchorX || y!=anchorY) {
            target.stroke({anchorX,anchorY},{x,y},leader,dash);
            target.dot(anchorX,anchorY,ink);
        }
        const IndexedRect box{x-radiusX,y-radiusY,radiusX*2+1,radiusY*2+1};
        target.fill(box.x,box.y,box.width,box.height,fill);
        target.border(box,ink);
    }
};
struct MapObstacle { int x,y,rx,ry; };
struct MapLabelLayout {
    int anchorInset,mergeDistance,spacing,step,maxRadius;
    bool combineOverflow{};
};

// Fit around pixel centres, or fit from the top left of a continuous
// viewport for floating-point line renderers. World Y increases upwards.
enum class MapFit { pixelCenters,continuous };
template<class Real=double>
class MapProjection {
    static_assert(std::is_floating_point_v<Real>);
    friend class VectorMap;
    IndexedRect view_;
    Real x_,y_,worldX_,worldY_,scale_;
    MapProjection(IndexedRect view,Real x,Real y,Real worldX,Real worldY,Real scale)
        : view_(view),x_(x),y_(y),worldX_(worldX),worldY_(worldY),scale_(scale) {}
public:
    Point project(Point p) const {
        return {x_+(p.x-worldX_)*scale_,y_+(worldY_-p.y)*scale_};
    }
    PixelPoint at(Point p) const {
        const auto xy=project(p);
        if (!(xy.x>=INT_MIN && xy.x<=INT_MAX && xy.y>=INT_MIN && xy.y<=INT_MAX))
            throw std::out_of_range("Map position outside pixel coordinates");
        return {int(std::lround(xy.x)),int(std::lround(xy.y))};
    }

    // Supply records with .kind and world .x, .y. Project in input order,
    // cluster by the rounded running centre, then search concentric square
    // rings in increasing row/column order. Reserve a one-pixel inner border.
    // measure(kind,count) returns nonnegative pixel radii. Omit unplaceable
    // labels or combine their counts with the first placed label of that kind
    // without changing its measured box. Inputs are borrowed only for the call.
    template<class Kind,class Range,class Measure>
    std::vector<MapLabel<Kind>> labels(const Range& points,MapLabelLayout rules,
                                      std::vector<MapObstacle> reserved,Measure measure) const {
        const auto& r=rules;
        const int right=view_.x+(view_.width-1),bottom=view_.y+(view_.height-1);
        if (r.anchorInset<0 || r.anchorInset>(std::min(view_.width,view_.height)-1)/2 ||
            r.mergeDistance<0 || r.spacing<0 || r.step<=0 || r.maxRadius<0)
            throw std::invalid_argument("Invalid label layout");
        for (auto o:reserved) if (o.rx<0 || o.ry<0) throw std::invalid_argument("Invalid map obstacle");
        using Label=MapLabel<Kind>;
        std::vector<Label> clusters,placed;
        const auto combine=[](Label& label,unsigned count) {
            if (label.count>UINT_MAX-count) throw std::overflow_error("Too many map labels");
            label.count+=count;
        };
        for (const auto& p:points) {
            const auto xy=at({p.x,p.y});
            const int ax=std::clamp(xy.x,view_.x+r.anchorInset,right-r.anchorInset);
            const int ay=std::clamp(xy.y,view_.y+r.anchorInset,bottom-r.anchorInset);
            auto it=std::find_if(clusters.begin(),clusters.end(),[&](const Label& label) {
                return label.kind==p.kind && std::abs(label.anchorX-ax)<=r.mergeDistance &&
                       std::abs(label.anchorY-ay)<=r.mergeDistance;
            });
            if (it==clusters.end()) clusters.push_back({p.kind,ax,ay,0,0,0,0,1});
            else {
                const double n=it->count;
                combine(*it,1);
                it->anchorX=int(std::lround((it->anchorX*n+ax)/it->count));
                it->anchorY=int(std::lround((it->anchorY*n+ay)/it->count));
            }
        }
        const auto limit = std::min(r.maxRadius, std::max(view_.width, view_.height));
        for (auto label:clusters) {
            const PixelPoint size=measure(label.kind,label.count);
            if (size.x<0 || size.y<0) throw std::invalid_argument("Invalid map label radii");
            const auto place=[&](std::int64_t x,std::int64_t y) {
                if (x-size.x<=view_.x || x+size.x>=right || y-size.y<=view_.y || y+size.y>=bottom)
                    return false;
                for (auto o:reserved)
                    if (std::abs(x-o.x)<=std::int64_t(size.x)+o.rx+r.spacing &&
                        std::abs(y-o.y)<=std::int64_t(size.y)+o.ry+r.spacing) return false;
                label.x = int(x);
                label.y = int(y);
                label.radiusX = size.x;
                label.radiusY = size.y;
                placed.push_back(label);
                reserved.push_back({label.x,label.y,size.x,size.y});
                return true;
            };
            if (placeNear({label.anchorX, label.anchorY}, limit, r.step, place) || !r.combineOverflow)
                continue;
            const auto previous = std::find_if(placed.begin(), placed.end(), [&](const Label& other) {
                return other.kind == label.kind;
            });
            if (previous != placed.end()) combine(*previous, label.count);
        }
        return placed;
    }

private:
    template<class Place>
    static bool placeNear(PixelPoint anchor, int limit, int step, Place place) {
        for (std::int64_t radius = 0; radius <= limit; radius += step) {
            for (auto y = -radius; y <= radius; y += step) {
                // Interior rows visit only the two sides of the square.
                const auto stride = std::abs(y) == radius ? step : radius * 2;
                for (auto x = -radius; x <= radius; x += stride) {
                    if (place(anchor.x + x, anchor.y + y)) return true;
                }
            }
        }
        return false;
    }
};

template<class Pixel>
struct MapStroke { Pixel color; unsigned dash{}; PixelPoint offset{}; };

// An oriented symbol is a list of strokes in (forward, right) pixels.
// Round the rotated offsets before adding the integer centre. Use equal
// endpoints for a dot. The angle in radians follows increasing world Y.
template<class Pixel>
struct SymbolStroke { PixelPoint a,b; Pixel color; };
template<class Pixel,class Lines>
void drawMapSymbol(const PixelCanvas<Pixel>& canvas,PixelPoint centre,double angle,const Lines& lines) {
    if (!std::isfinite(angle)) throw std::invalid_argument("Invalid symbol angle");
    const double dx=std::cos(angle),dy=-std::sin(angle);
    const auto offset=[&](PixelPoint d) {
        const auto x=centre.x+std::llround(d.x*dx-d.y*dy);
        const auto y=centre.y+std::llround(d.x*dy+d.y*dx);
        if (x<INT_MIN || x>INT_MAX || y<INT_MIN || y>INT_MAX)
            throw std::out_of_range("Map symbol outside pixel coordinates");
        return PixelPoint{int(x),int(y)};
    };
    for (const SymbolStroke<Pixel>& line:lines) canvas.stroke(offset(line.a),offset(line.b),line.color);
}

// Owned, ordered map edges and optional extent points. Rebuild when source
// geometry changes. Each fit yields an independent transformation. Project
// and draw only after completing all geometry edits. No borrowed level data.
class VectorMap {
    struct Edge { Point a,b; std::size_t style; };
    std::vector<Edge> edges_;
    Point min_{},max_{};
    bool populated_{};
public:
    void include(Point p) {
        if (!finite(p)) throw std::invalid_argument("Invalid map point");
        if (!populated_) { min_=max_=p; populated_=true; }
        min_={std::min(min_.x,p.x),std::min(min_.y,p.y)};
        max_={std::max(max_.x,p.x),std::max(max_.y,p.y)};
    }
    void segment(Point a,Point b,std::size_t style) {
        if (!finite(a) || !finite(b)) throw std::invalid_argument("Invalid map segment");
        edges_.push_back({a,b,style});
        include(a); include(b);
    }
    // Close the contour in source order. Decode returns optional world
    // coordinates. An absent vertex breaks both incident edges.
    template<class Path,class Decode>
    void outline(const Path& path,std::size_t style,Decode decode) {
        if (path.size()<2) return;
        std::optional<Point> first,previous;
        bool start=true;
        for (const auto& vertex:path) {
            const std::optional<Point> p=decode(vertex);
            if (p) {
                if (previous) segment(*previous,*p,style);
                else include(*p);
            }
            if (start) { first=p; start=false; }
            previous=p;
        }
        if (first && previous) segment(*previous,*first,style);
    }

    // All screen quantities are in pixels. An extra point (e.g. the player)
    // expands only this fit. Return empty on missing bounds or invalid fit.
    template<class Real=double>
    std::optional<MapProjection<Real>> fit(IndexedRect view,Real margin,MapFit mode=MapFit::pixelCenters,
                                           std::optional<Point> extra={}) const {
        static_assert(std::is_floating_point_v<Real>);
        if (!populated_ || view.width<=0 || view.height<=0 || !(margin>=0) ||
            std::int64_t(view.x)+view.width-1>INT_MAX || std::int64_t(view.y)+view.height-1>INT_MAX ||
            (extra && !finite(*extra))) return {};
        const Real x0=Real(extra?std::min(min_.x,extra->x):min_.x);
        const Real y0=Real(extra?std::min(min_.y,extra->y):min_.y);
        const Real x1=Real(extra?std::max(max_.x,extra->x):max_.x);
        const Real y1=Real(extra?std::max(max_.y,extra->y):max_.y);
        const Real w=x1-x0,h=y1-y0;
        const Real scale=std::min((view.width-2*margin)/std::max(w,Real(1)),
                                  (view.height-2*margin)/std::max(h,Real(1)));
        if (!(scale>0) || !std::isfinite(scale) || !std::isfinite(w) || !std::isfinite(h)) return {};
        if (mode==MapFit::continuous)
            return MapProjection<Real>{view,view.x+(view.width-w*scale)*Real(.5),
                view.y+(view.height-h*scale)*Real(.5),x0,y1,scale};
        if (!std::isfinite(x0+x1) || !std::isfinite(y0+y1)) return {};
        return MapProjection<Real>{view,view.x+(view.width-1)*Real(.5),view.y+(view.height-1)*Real(.5),
                                   (x0+x1)*Real(.5),(y0+y1)*Real(.5),scale};
    }
    // Ordered continuous strokes for an external backend. Return false to stop.
    template<class Real,class Draw>
    bool visit(const MapProjection<Real>& projection,Draw draw) const {
        for (const auto& edge:edges_)
            if (!draw(projection.project(edge.a),projection.project(edge.b),edge.style)) return false;
        return true;
    }
    // Draw with one or more passes per edge style. The target clips strokes
    // and dashes. A missing style throws, retaining earlier complete strokes.
    template<class Pixel,class Pens>
    void draw(const MapProjection<>& projection,const PixelCanvas<Pixel>& target,const Pens& pens) const {
        for (const auto& edge:edges_) {
            const auto a=projection.at(edge.a),b=projection.at(edge.b);
            for (const auto& pen:pens.at(edge.style))
                target.stroke(shift(a,pen.offset),shift(b,pen.offset),pen.color,pen.dash);
        }
    }
private:
    static bool finite(Point p) { return std::isfinite(p.x) && std::isfinite(p.y); }
    static PixelPoint shift(PixelPoint p,PixelPoint d) {
        const auto x=std::int64_t(p.x)+d.x,y=std::int64_t(p.y)+d.y;
        if (x<INT_MIN || x>INT_MAX || y<INT_MIN || y>INT_MAX)
            throw std::out_of_range("Map stroke outside pixel coordinates");
        return {int(x),int(y)};
    }
};
}
