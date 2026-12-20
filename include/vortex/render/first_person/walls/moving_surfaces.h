#pragma once

#include "vortex/render/first_person/walls/vertical_bands.h"
#include "vortex/world/mechanism.h"

#include "vortex/render/first_person/walls/leaf_faces.h"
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
    // Transfer full opaque untransformed faces to the dynamic ray pass.
    // Remaining intervals preserve order for the masked composition pass.
    void promote(std::vector<PreparedRaySurface>& opaque,double floor,double ceiling) {
        const auto eligible=[&](const VerticalBand& f) {
            if (f.masked || f.bottom!=floor || f.top!=ceiling || f.u!=0 || f.du!=1 || f.v!=0 || f.dv!=1)
                return false;
            opaque.push_back(f.surface);
            return true;
        };
        faces.erase(std::remove_if(faces.begin(),faces.end(),eligible),faces.end());
    }
    void append(const world::Pose& pose,Point origin,const LeafMaterials& materials) {
    const LeafUV uv{materials.repeatU,materials.repeatV,materials.offsetU,materials.offsetV,materials.mirror};
    visitLeafFaces(pose,uv,[&](const LeafWall& f) {
        const auto m=f.side==LeafSide::front ? materials.front :
                     f.side==LeafSide::back ? materials.back : materials.side;
        const auto ray=vortex::prepareRaySurface(f.a,f.b,origin,m.material,1);
        if (ray.facesCamera) faces.push_back({ray,f.bottom,f.top,m.masked,f.u,f.du,f.v,f.dv});
    },[&](const LeafCap& f) {
        const bool top=f.side==LeafSide::top;
        const auto start=f.ring[3];
        caps.push_back({{start.x-origin.x,start.y-origin.y},{f.normal.y,-f.normal.x},f.normal,
            f.length,f.thickness,f.z,top?materials.top:materials.bottom,f.u,f.du,f.v,f.dv,top});
    });
    }
};
}
