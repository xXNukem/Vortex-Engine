#pragma once

#include "region_scratch.h"
#include "vortex/render/first_person/planes/plane_renderer.h"

#include <map>
#include <cstddef>
#include <vector>

namespace vortex::planes {
// One projection per distinct visible elevation. Clip using the same ordered
// region intervals as uniform scenes. Scratch is private to the worker range.
class ElevationRows {
public:
    ElevationRows(const RegionLayer& layer, double eye) : layer_(layer), eye_(eye) {
        if (!layer.elevations) return;
        for (std::size_t i = 0; i < layer.elevations->size(); ++i) {
            const auto space = (*layer.elevations)[i];
            if (space.solid) continue;
            if (space.floor < eye) floors_[space.floor].push_back(i);
            if (space.ceiling > eye) ceilings_[space.ceiling].push_back(i);
        }
    }

    template<class Emit>
    bool visit(const CameraPose& camera, Projection p, int y, Emit emit) {
        if (p.height % 2 && y == p.height/2) return true;
        const bool ceiling = y < p.height/2;
        for (const auto& group : ceiling ? ceilings_ : floors_) {
            const double z = group.first;
            if (ceiling) p.ceilingHeight = z;
            else p.eyeHeight = eye_ - z;
            const auto row = projectRow(camera,p,y);
            if (!row || !scratch_.intervals(layer_.geometry,*row,p.width,intervals_,&group.second)) return false;
            for (const auto& span : intervals_) emit(*row,span,z);
        }
        return true;
    }
private:
    const RegionLayer& layer_;
    double eye_;
    std::map<double,std::vector<std::size_t>> floors_, ceilings_;
    RegionScratch scratch_;
    std::vector<RegionInterval> intervals_;
};
}
