#pragma once

#include "vortex/render/first_person/walls/moving_surfaces.h"
#include "vortex/render/first_person/walls/wall_raster.h"

#include <algorithm>
#include <cmath>

namespace vortex::wall_detail {
inline double wrap(double coordinate) {
    return coordinate-std::floor(coordinate);
}

// Clip each column to the oriented footprint before visiting horizontal
// samples. Depth is the same camera-plane parameter as a wall intersection.
template<class Projection,class Emit>
void capContacts(const first_person::MovingSurfaces& moving,const Projection& p,
                 Point ray,double limit,Emit emit) {
    for (const auto& cap : moving.caps) {
        const double rise = p.eyeHeight-cap.z;
        if (cap.top ? rise <= 0 : rise >= 0) continue;
        double near = .01, far = limit;
        const auto dot = [](Point a,Point b) { return a.x*b.x+a.y*b.y; };
        const auto clip = [&](Point axis,double size) {
            const double speed = dot(ray,axis), start = dot(cap.start,axis);
            if (!speed) return start <= 0 && start+size >= 0;
            const double a = start/speed, b = (start+size)/speed;
            near = std::max(near,std::min(a,b));
            far = std::min(far,std::max(a,b));
            return far > near;
        };
        if (!clip(cap.axis,cap.length) || !clip(cap.normal,cap.thickness)) continue;
        const auto row = [&](double depth) {
            return int(coverageEdge(.5*p.height+rise*p.focal/depth,p.height));
        };
        const auto a = row(near), b = row(far);
        for (int y = std::min(a,b); y < std::max(a,b); ++y) {
            const double delta = y+.5-.5*p.height;
            if (delta == 0) continue;
            const double depth = rise*p.focal/delta;
            if (!(depth >= .01 && depth < limit)) continue;
            const Point offset{ray.x*depth-cap.start.x,ray.y*depth-cap.start.y};
            const double u = cap.u+cap.du*dot(offset,cap.axis)/cap.length;
            const double v = cap.v+cap.dv*dot(offset,cap.normal)/cap.thickness;
            emit(y,depth,cap.finish,wrap(u),wrap(v));
        }
    }
}
}
