#pragma once

#include "vortex/core/graphics/cell_light.h"
#include "vortex/render/first_person/camera_pose.h"
#include "vortex/render/first_person/planes/plane_material.h"

#include <cmath>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace vortex::first_person { class RayLighting; }

namespace vortex::planes {
struct Projection {
    int width, height;
    double focal;
    double eyeHeight;
    double ceilingHeight;
    // Borrow immutable inputs through return. The field, if supplied,
    // overrides the single light. Neither changes material residency.
    const CellLight* light=nullptr;
    const IndexedLightField* lightField=nullptr;
    // Optional incident RGB for standard full-height scenes. Borrow through draw.
    const first_person::RayLighting* radiance = nullptr;
    SceneLighting lighting() const { return {light,lightField}; }
};
struct Row {
    double x, y;
    double stepX, stepY;
    double depth;
    bool ceiling;
};

// Visit half-open, constant-gain spans in [begin,end) on a projected row.
// Each axis is monotone, so a change of light region can be found with a
// binary search at actual pixel centres. This is shared by the CPU raster
// and the GPU batch, including next-representable samples at a light edge.
// The visitor receives (first,past,gain) synchronously in increasing x order.
template<class Visit>
void visitLightSpans(const Row& row,int begin,int end,SceneLighting lighting,Visit visit) {
    if (begin>=end) return;
    if (!lighting) { visit(begin,end,255u);return; }
    const auto x=[&](int i){ return std::fma(double(i),row.stepX,row.x); };
    const auto y=[&](int i){ return std::fma(double(i),row.stepY,row.y); };
    const auto region=[&](int i){ return lighting.region(x(i),y(i)); };
    const auto last=region(end-1);
    int first=begin;
    auto gain=lighting.sample(x(begin),y(begin));
    for (;;) {
        const auto current=region(begin);
        if (current==last) break;
        int lo=begin+1,hi=end-1;
        while (lo<hi) {
            const int mid=lo+(hi-lo)/2;
            if (region(mid)==current) lo=mid+1;
            else hi=mid;
        }
        begin=lo;
        const auto next=lighting.sample(x(begin),y(begin));
        if (gain!=next) {
            visit(first,begin,gain);
            first=begin;
            gain=next;
        }
    }
    visit(first,end,gain);
}

// World position of first pixel center and constant step across one horizontal row.
std::optional<Row> projectRow(const CameraPose& camera, const Projection& projection, int y);
// VORTEX_HIDDEN_PLANE_CULLING_V1: skip spans already covered by opaque wall columns.
// Each pair is [first covered Y, one-past-last covered Y] for one X.
// nullptr retains the historical, unmasked rendering behavior.
// A nonpositive or non-finite repeat period leaves the framebuffer untouched.
void render(std::vector<std::uint32_t>& pixels, const CameraPose& camera,
            const Projection& projection, const PlaneBank& materials, double repeatPeriod,
            const std::vector<std::pair<int,int>>* wallCoverage = nullptr);
} // namespace vortex::planes
