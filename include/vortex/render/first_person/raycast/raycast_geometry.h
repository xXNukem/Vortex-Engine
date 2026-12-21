#pragma once

#include "vortex/core/geometry/opening_geometry.h"

#include <cstddef>
#include <cstdint>
#include <limits>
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
    // Point on the selected world segment. A manual hit without world
    // geometry uses the camera ray when shading.
    Point world{std::numeric_limits<double>::quiet_NaN(),std::numeric_limits<double>::quiet_NaN()};
    // Paired edge rendering can reuse the same lane of an adjacent pair.
    // In that case this is the destination column. All fields above still
    // describe the source ray and segment. Direct ray queries leave -1.
    int sampleColumn = -1;
    // Ordinal in the prepared scene (static followed by dynamic), no borrowed pointers.
    std::uint32_t surfaceIndex = UINT32_MAX;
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
    // Keep both authored anchors. Recovering a vertex from relative
    // displacements can move it across a half-open cell boundary.
    Point start{std::numeric_limits<double>::quiet_NaN(),std::numeric_limits<double>::quiet_NaN()};
    Point finish{std::numeric_limits<double>::quiet_NaN(),std::numeric_limits<double>::quiet_NaN()};
};

struct PreparedRayScene {
    std::vector<PreparedRaySurface> walls;
    // Already filtered by the caller. A dynamic hit can only override a
    // strictly farther static or dynamic hit.
    std::vector<PreparedRaySurface> dynamicSurfaces;
};

PreparedRaySurface prepareRaySurface(Point a, Point b, Point camera,
                                     std::uint16_t material, double textureSpan);

// Build the camera-relative scan in the order supplied by enumerate.
// The synchronous source calls emit(start,end,material) per static segment.
// Clear previous dynamic faces before adding the current openings.
template<class Enumerate>
void prepareStaticSurfaces(PreparedRayScene& scene,Point camera,Enumerate enumerate,std::size_t hint=0) {
    scene.walls.reserve(hint);
    scene.walls.clear();
    scene.dynamicSurfaces.clear();
    enumerate([&](Point a,Point b,std::uint16_t material) {
        scene.walls.push_back(prepareRaySurface(a,b,camera,material,1));
    });
}

// Append one-sided moving faces using the same geometry as opening contacts.
// The decoder returns a visible fraction per group; face materials are IDs.
template<class Groups,class Coverage>
void prepareOpeningSurfaces(PreparedRayScene& scene,Point camera,const Groups& groups,Coverage coverage) {
    for (const auto& group:groups)
        visitOpeningLeaves(group,coverage(group),[&](const auto& face,Segment line,double span) {
            const auto surface = prepareRaySurface(line.a, line.b, camera, face.material, span);
            if (surface.facesCamera) scene.dynamicSurfaces.push_back(surface);
        });
}

std::optional<SegmentHit> intersectPreparedRay(const PreparedRaySurface& surface,
                                               Point direction);

void considerWallHit(RayHit& hit, bool& hitFacesCamera, const PreparedRaySurface& wall,
                     const SegmentHit& intersection);

RayHit castDynamicSurfaces(const PreparedRayScene& scene, Point direction, RayHit hit);

RayHit castPreparedSceneRay(const PreparedRayScene& scene, Point direction);

} // namespace vortex
