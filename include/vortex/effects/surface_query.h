#pragma once
#include "vortex/effects/contact.h"
#include "vortex/core/geometry/segment.h"
#include <limits>
#include "vortex/core/geometry/opening_geometry.h"
namespace vortex::effects {
// Segment parameter is inclusive at both endpoints. For equal times the
// accumulator retains the first submitted contact. Inputs are borrowed by value.
struct SurfaceHit { double time; Vec3 point, normal; };
struct NearestImpact {
    double time=std::numeric_limits<double>::infinity();
    Impact impact{};
    void consider(double t,Impact next) {
        if(t>=0 && t<=1 && t<time) {time=t;impact=next;}
    }
};
inline std::optional<SurfaceHit> horizontalContact(Vec3 from,Vec3 to,double z,double normalZ) {
    const double dz=to.z-from.z;
    if(std::abs(dz)<1e-12) return {};
    const double t=(z-from.z)/dz;
    if(t<0 || t>1) return {};
    return SurfaceHit{t,{from.x+(to.x-from.x)*t,from.y+(to.y-from.y)*t,z},{0,0,normalZ}};
}
// One-sided faces accept the negative side of the directed edge. Two-sided
// normals oppose travel. Heights are inclusive.
inline std::optional<SurfaceHit> verticalContact(Vec3 from,Vec3 to,Point a,Point b,
        double low,double high,bool oneSided,double sideTolerance=1e-8) {
    const Point d{to.x-from.x,to.y-from.y}, edge{b.x-a.x,b.y-a.y};
    const double length=std::hypot(edge.x,edge.y);
    if(length<1e-9 || (oneSided && cross(edge,{from.x-a.x,from.y-a.y})>=-sideTolerance)) return {};
    const auto t=raySegmentDistance(a,b,{from.x,from.y},d,1);
    if(!t) return {};
    const double z=from.z+(to.z-from.z)*(*t);
    if(z<low || z>high) return {};
    Vec3 n{-edge.y/length,edge.x/length,0};
    if(oneSided || n.x*d.x+n.y*d.y>0) {n.x=-n.x;n.y=-n.y;}
    return SurfaceHit{*t,{from.x+d.x*(*t),from.y+d.y*(*t),z},n};
}
// Translate a rest point along an edge. Negate fraction for the inverse.
inline Vec3 translateAlong(Vec3 point,Point a,Point b,double fraction) {
    return {point.x+(b.x-a.x)*fraction,point.y+(b.y-a.y)*fraction,point.z};
}
struct LeafTravel { double coverage,displacement; };
// Query the first impact in floor, ceiling, fixed-wall, moving-leaf order.
// Heights and displacement are world units and fractions of the closed edge,
// respectively. Coverage and attachment IDs come from the same borrowed
// snapshot as rendering. The containment query applies only to plane hits.
template<class Groups,class Contains,class Travel,class Id>
std::optional<Impact> traceOpeningWorld(Vec3 from,Vec3 to,double floor,double ceiling,
        const std::vector<Segment>& walls,const Groups* groups,Contains contains,Travel travel,Id id) {
    NearestImpact best;
    const auto plane=[&](double z,Surface kind,double normal) {
        const auto h=horizontalContact(from,to,z,normal);
        if (h && contains(Point{h->point.x,h->point.y}))
            best.consider(h->time,{h->point,h->normal,0,kind});
    };
    if (from.z>floor && to.z<=floor) plane(floor,Surface::Floor,1);
    if (from.z<ceiling && to.z>=ceiling) plane(ceiling,Surface::Ceiling,-1);
    const double dx=to.x-from.x,dy=to.y-from.y;
    if (dx*dx+dy*dy>1e-16) {
        for (std::size_t i=0;i<walls.size();++i) {
            const auto h=verticalContact(from,to,walls[i].a,walls[i].b,floor,ceiling,false);
            if (h) best.consider(h->time,{h->point,h->normal,static_cast<std::uint32_t>(i),Surface::Wall});
        }
        if (groups) for (std::size_t i=0;i<groups->size();++i) {
            const auto& group=(*groups)[i];
            const auto pose=travel(group);
            if (!pose) continue;
            std::size_t leaf=0;
            visitOpeningLeaves(group,pose->coverage,[&](const auto& closed,Segment edge,double) {
                const auto key=id(i,leaf++);
                if (!key) return;
                const auto h=verticalContact(from,to,edge.a,edge.b,floor,ceiling,true);
                if (h) best.consider(h->time,{h->point,h->normal,*key,Surface::Wall,true,
                    translateAlong(h->point,closed.a,closed.b,-pose->displacement)});
            });
        }
    }
    return best.time<=1 ? std::optional{best.impact} : std::nullopt;
}
// A mark is stored in the closed edge's rest frame. It reappears when the
// moving leaf brings it out from behind the jamb. The face normal is directed.
inline std::optional<SurfacePose> openingMarkPose(Vec3 rest,Segment edge,LeafTravel travel) {
    const double ex=edge.b.x-edge.a.x,ey=edge.b.y-edge.a.y;
    const double squared=ex*ex+ey*ey;
    if (squared<1e-12) return {};
    const auto point=translateAlong(rest,edge.a,edge.b,travel.displacement);
    const double along=((point.x-edge.a.x)*ex+(point.y-edge.a.y)*ey)/squared;
    const bool visible=travel.coverage>0 && along>=travel.displacement-1e-6 && along<=1.+1e-6;
    const double length=std::sqrt(squared);
    return SurfacePose{point,{ey/length,-ex/length,0},visible};
}

}
