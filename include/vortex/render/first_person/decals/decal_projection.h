#pragma once
#include "vortex/render/first_person/scene_renderer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>

namespace vortex::decals::projection {
constexpr double nearClip=1.0;
inline bool finite(double v) { return std::isfinite(v); }
inline bool finite(effects::Vec3 p) { return finite(p.x) && finite(p.y) && finite(p.z); }

struct Axes { effects::Vec3 u{}, v{}; };
inline Axes axes(const effects::Decal& decal)
{
    const double c = std::cos(decal.rotation), s = std::sin(decal.rotation);
    if (decal.surface == effects::Surface::Wall) {
        const double len = std::hypot(decal.normal.x,decal.normal.y);
        if (len < 1e-8) return {};
        const effects::Vec3 h{-decal.normal.y/len,decal.normal.x/len,0};
        return {{h.x*c,h.y*c,s},{-h.x*s,-h.y*s,c}};
    }
    return {{c,s,0},{-s,c,0}};
}

struct Box { int x0=0,x1=0,y0=0,y1=0; };
struct Vertex { double x=0,y=0,z=0; };

inline Vertex corner(const effects::Decal& d, Axes a, double su, double sv)
{
    return {d.point.x + su*d.width*.5*a.u.x + sv*d.height*.5*a.v.x,
            d.point.y + su*d.width*.5*a.u.y + sv*d.height*.5*a.v.y,
            d.point.z + su*d.width*.5*a.u.z + sv*d.height*.5*a.v.z};
}

inline double forwardDepth(Vertex v, const first_person::View& view)
{
    const auto& p = view.projection;
    return (v.x-view.camera.x)*p.forwardX + (v.y-view.camera.y)*p.forwardY;
}

inline std::optional<Box> bounds(const effects::Decal& decal, Axes a, const first_person::View& view)
{
    const auto& p = view.projection;
    double u0=-1,u1=1,v0=-1,v1=1;
    if (decal.stain) {
        constexpr double N=effects::StainLayer::resolution;
        const auto& layer=*decal.stain;
        if (layer.left>=layer.right || layer.top>=layer.bottom) return {};
        // Expand in the projection type before clipping the one-texel margin.
        u0 = -1 + 2 * std::max(0.0, double(layer.left) - 1) / N;
        u1 = -1 + 2 * std::min(N, double(layer.right) + 1) / N;
        v0 = -1 + 2 * std::max(0.0, double(layer.top) - 1) / N;
        v1 = -1 + 2 * std::min(N, double(layer.bottom) + 1) / N;
    }
    const std::array<Vertex,4> v{{corner(decal,a,u0,v0),corner(decal,a,u1,v0),
                                  corner(decal,a,u1,v1),corner(decal,a,u0,v1)}};
    std::array<double,4> depth{};
    for (unsigned i=0;i<4;++i) depth[i]=forwardDepth(v[i],view);
    double x0=std::numeric_limits<double>::infinity(),x1=-x0;
    double y0=x0,y1=x1;
    const auto add = [&](Vertex point, double z) {
        if (!finite(z) || z<nearClip) return;
        const double side=(point.x-view.camera.x)*p.forwardY-
                          (point.y-view.camera.y)*p.forwardX;
        const double x=p.width*.5 + side*p.focal/z;
        const double verticalFocal=decal.surface==effects::Surface::Wall ? p.focal : view.planeAndSpriteFocal;
        const double y=p.height*.5 + (p.eyeHeight-point.z)*verticalFocal/z;
        x0=std::min(x0,x);x1=std::max(x1,x);
        y0=std::min(y0,y);y1=std::max(y1,y);
    };
    for (unsigned i=0;i<4;++i) {
        if (depth[i]>=nearClip) add(v[i],depth[i]);
        const unsigned j=(i+1)&3;
        if ((depth[i]<nearClip) == (depth[j]<nearClip)) continue;
        const double t=(nearClip-depth[i])/(depth[j]-depth[i]);
        add({v[i].x+t*(v[j].x-v[i].x),v[i].y+t*(v[j].y-v[i].y),
             v[i].z+t*(v[j].z-v[i].z)},nearClip);
    }
    if (!finite(x0) || x0>=p.width || x1<0 || y0>=p.height || y1<0) return {};
    const Box box{int(std::clamp(std::floor(x0)-1.0,0.0,double(p.width))),
                  int(std::clamp(std::ceil(x1)+2.0,0.0,double(p.width))),
                  int(std::clamp(std::floor(y0)-1.0,0.0,double(p.height))),
                  int(std::clamp(std::ceil(y1)+2.0,0.0,double(p.height)))};
    if (box.x0>=box.x1 || box.y0>=box.y1) return {};
    return box;
}
struct ProjectedSurface { Axes basis; Box box; };

inline std::optional<ProjectedSurface> projectSurface(const effects::Decal& decal,
    const first_person::View& view,std::size_t materialCount) {
    if (!decal.visible || decal.material>=materialCount || !finite(decal.point) ||
        !finite(decal.normal) || !finite(decal.rotation) ||
        !(decal.width>0 && decal.width<=1e6 && decal.height>0 && decal.height<=1e6)) return {};
    const auto& camera=view.camera;
    switch (decal.surface) {
    case effects::Surface::Wall:
        if (std::abs(decal.normal.z)>.1 || std::hypot(decal.normal.x,decal.normal.y)<.8 ||
            (camera.x-decal.point.x)*decal.normal.x+(camera.y-decal.point.y)*decal.normal.y<=0) return {};
        break;
    case effects::Surface::Floor:
        if (std::abs(decal.point.z)>1) return {};
        break;
    case effects::Surface::Ceiling:
        if (std::abs(decal.point.z-view.wallHeight)>1) return {};
        break;
    default: return {};
    }
    const auto& p=view.projection;
    const auto depth=(decal.point.x-camera.x)*p.forwardX+(decal.point.y-camera.y)*p.forwardY;
    const auto radius=(decal.width+decal.height)*.5*(std::abs(p.forwardX)+std::abs(p.forwardY));
    if (depth+radius<nearClip) return {};
    const auto basis=axes(decal);
    const auto box=bounds(decal,basis,view);
    if (!box) return {};
    return ProjectedSurface{basis,*box};
}

}
