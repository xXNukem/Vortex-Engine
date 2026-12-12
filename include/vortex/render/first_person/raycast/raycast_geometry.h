#pragma once

#include "vortex/core/geometry/opening_geometry.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace vortex {
struct SegmentHit {
    double distance, position;
};

struct RayHit {
    double distance; // Ray parameter; perpendicular depth for camera-plane rays.
    std::uint16_t type; // Opaque material ID supplied by the caller.
    double segmentPosition = 0; // Fraction from vertex A to B, clamped to [0, 1].
    double textureSpan = 1.0; // Active fraction of material U; 1 for static walls.
};

constexpr double rayParallelTolerance = 1e-9;
constexpr double rayEndpointTolerance = 1e-9;
constexpr double rayTieTolerance = 1e-9;

// VORTEX_RAYCAST_PRECOMPUTE_V1: prepare once for each origin and surface state,
// then reuse for all rays from that origin.
struct PreparedRaySurface {
    Point delta;
    Point edge;
    double numerator;
    std::uint16_t material;
    double textureSpan;
    bool facesCamera;
};

struct PreparedRayScene {
    std::vector<PreparedRaySurface> walls;
    // Already filtered by the caller. A dynamic hit can only override a
    // strictly farther static or dynamic hit.
    std::vector<PreparedRaySurface> dynamicSurfaces;
};

PreparedRaySurface prepareRaySurface(Point a, Point b, Point camera,
                                     std::uint16_t material, double textureSpan);

// Append one-sided moving faces using the same geometry as opening contacts.
// The decoder returns a visible fraction per group; face materials are IDs.
template<class Groups,class Coverage>
void prepareOpeningSurfaces(PreparedRayScene& scene,Point camera,const Groups& groups,Coverage coverage) {
    for (const auto& group:groups)
        visitOpeningLeaves(group,coverage(group),[&](const auto& face,Segment line,double span) {
            const Point edge{line.b.x-line.a.x,line.b.y-line.a.y};
            if (cross(edge,{camera.x-line.a.x,camera.y-line.a.y})<0)
                scene.dynamicSurfaces.push_back(prepareRaySurface(line.a,line.b,camera,face.material,span));
        });
}

std::optional<SegmentHit> intersectPreparedRay(const PreparedRaySurface& surface,
                                               Point direction);

void considerWallHit(RayHit& hit, bool& hitFacesCamera, const PreparedRaySurface& wall,
                     const SegmentHit& intersection);

RayHit castDynamicSurfaces(const PreparedRayScene& scene, Point direction, RayHit hit);

RayHit castPreparedSceneRay(const PreparedRayScene& scene, Point direction);

} // namespace vortex
