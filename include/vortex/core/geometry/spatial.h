#pragma once
#include "vortex/core/geometry/slide.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <vector>

namespace vortex::spatial {
// Right-handed world coordinates, positive Z up. Value operations on finite
// inputs. A ray parameter has the units of its caller's direction basis.
struct Vector {
    double x{}, y{}, z{};
    Point xy() const { return {x,y}; }
    Vector operator+(Vector b) const { return {x+b.x,y+b.y,z+b.z}; }
    Vector operator-(Vector b) const { return {x-b.x,y-b.y,z-b.z}; }
    Vector operator*(double k) const { return {x*k,y*k,z*k}; }
};
inline Vector at(Point p,double z) { return {p.x,p.y,z}; }
inline double dot(Vector a,Vector b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
inline Vector cross(Vector a,Vector b) {
    return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};
}
inline double length(Vector a) { return std::sqrt(dot(a,a)); }
inline Vector unit(Vector a) { const auto k=length(a); return k>0 ? a*(1/k) : Vector{}; }
struct Ray {
    Vector origin,direction;
    Vector point(double t) const { return origin+direction*t; }
    std::optional<Vector> plane(Vector onPlane,Vector normal) const {
        const double denominator=dot(direction,normal);
        if (std::abs(denominator)<1e-10) return {};
        const double t=dot(onPlane-origin,normal)/denominator;
        if (!(t>=0)) return {};
        return point(t);
    }
};
struct Intersection { double t,u,v; };
// Directed triangle, CCW from the visible side. Ignore coplanar rays and
// degeneracies. u,v weight corners B and C respectively.
inline std::optional<Intersection> intersect(Ray ray,Vector a,Vector b,Vector c) {
    const auto e=b-a,f=c-a,p=cross(ray.direction,f);
    const auto d=dot(e,p);
    if (!(d>0)) return {};
    const auto r=ray.origin-a;
    const auto u=dot(r,p)/d;
    if (u < -1e-10 || u>1.0000000001) return {};
    const auto q=cross(r,e);
    const auto v=dot(ray.direction,q)/d;
    if (v < -1e-10 || u+v>1.0000000001) return {};
    const auto t=dot(f,q)/d;
    if (!(t>=0)) return {};
    return Intersection{t,u,v};
}

// Decompose closed planar rings (including holes) using even-odd coverage.
// Supply certified noncrossing edges. Horizontal edges have zero slab area.
// Callback receives temporary CCW trapezoids, possibly triangular at one end.
// Reentrant with independent callbacks. Returns false on an unpaired edge.
template<class Emit>
bool trapezoids(const std::vector<Segment>& edges,Emit emit) {
    std::vector<double> levels;
    std::vector<const Segment*> candidates,active;
    for (const auto& edge:edges) {
        if (edge.a.y==edge.b.y) continue;
        candidates.push_back(&edge);
        levels.push_back(edge.a.y);
        levels.push_back(edge.b.y);
    }
    const auto low=[](const Segment* e){return std::min(e->a.y,e->b.y);};
    const auto high=[](const Segment* e){return std::max(e->a.y,e->b.y);};
    const auto x=[](const Segment* e,double y) {
        if (y==e->a.y) return e->a.x;
        if (y==e->b.y) return e->b.x;
        return e->a.x+(y-e->a.y)/(e->b.y-e->a.y)*(e->b.x-e->a.x);
    };
    std::sort(levels.begin(),levels.end());
    std::sort(candidates.begin(),candidates.end(),[&](auto a,auto b){return low(a)>low(b);});
    for (std::size_t i=1;i<levels.size();++i) {
        const double a=levels[i-1],b=levels[i];
        if (a==b) continue;
        active.erase(std::remove_if(active.begin(),active.end(),[&](auto e){return high(e)<=a;}),active.end());
        while (!candidates.empty() && low(candidates.back())<=a) {
            active.push_back(candidates.back());
            candidates.pop_back();
        }
        if (active.size()%2) return false;
        const double middle=a+(b-a)*.5;
        std::sort(active.begin(),active.end(),[&](auto p,auto q){return x(p,middle)<x(q,middle);});
        for (std::size_t j=0;j<active.size();j+=2) {
            const auto l=active[j],r=active[j+1];
            emit(std::array<Point,4>{{{x(l,a),a},{x(r,a),a},{x(r,b),b},{x(l,b),b}}});
        }
    }
    return true;
}
}
