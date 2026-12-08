#pragma once
#include "vortex/effects/contact.h"
#include "vortex/core/geometry/segment.h"
#include <limits>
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
}
