#pragma once

#include "vortex/render/first_person/walls/vertical_bands.h"
#include "vortex/world/mechanism.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace vortex::first_person {
struct FaceMaterial {
    std::uint16_t material = 0;
    bool masked = false;
};

struct LeafMaterials {
    FaceMaterial front,back,side,top,bottom;
    double repeatU = 1, repeatV = 1, offsetU = 0, offsetV = 0;
    bool mirror = false;
};

// Caller-owned dynamic layer. Prepare for the same XY origin as the view,
// outside the static ray grid. Reuse between camera turns. Clear and append
// between renders only. See docs/mechanisms.md and vortex_mechanisms.
struct MovingSurfaces {
    struct Cap {
        Point start,axis,normal;
        double length, thickness, z;
        FaceMaterial finish;
        double u,du,v,dv;
        bool top;
    };
    std::vector<VerticalBand> faces;
    std::vector<Cap> caps;

    void clear() {
        faces.clear();
        caps.clear();
    }
    void append(const world::Pose& pose,Point origin,const LeafMaterials& materials) {
        const double sign = materials.mirror ? -1 : 1;
        const double du = sign*materials.repeatU;
        const double u = materials.offsetU + (materials.mirror ? 1 : 0);
        for (const auto& leaf : pose) {
            const auto face = [&](Point a,Point b,FaceMaterial m,double start,double span) {
                const auto ray = prepareRaySurface(a,b,origin,m.material,1);
                if (ray.facesCamera) faces.push_back({ray,leaf.bottom,leaf.top,m.masked,
                    u+du*start,du*span,materials.offsetV+materials.repeatV*leaf.v,materials.repeatV*leaf.height});
            };
            const auto ring = leaf.corners();
            face(ring[3],ring[2],materials.front,leaf.u,leaf.span);
            face(ring[1],ring[0],materials.back,1-leaf.u-leaf.span,leaf.span);
            if (!leaf.thickness) continue;
            face(ring[0],ring[3],materials.side,0,1);
            face(ring[2],ring[1],materials.side,0,1);
            const auto n = leaf.normal();
            const auto length = std::hypot(leaf.line.a.x-leaf.line.b.x,leaf.line.a.y-leaf.line.b.y);
            for (const auto top : {true,false})
                caps.push_back({{ring[3].x-origin.x,ring[3].y-origin.y},{n.y,-n.x},n,
                    length,leaf.thickness,top ? leaf.top : leaf.bottom,top ? materials.top : materials.bottom,
                    u+du*leaf.u,du*leaf.span,materials.offsetV,materials.repeatV,top});
        }
    }
};
}
