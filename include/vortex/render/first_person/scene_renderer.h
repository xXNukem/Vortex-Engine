#pragma once

#include "vortex/core/graphics/cell_light.h"
#include "vortex/effects/decal.h"
#include "vortex/render/first_person/camera_pose.h"
#include "vortex/render/first_person/decals/decal_material.h"
#include "vortex/render/first_person/planes/plane_material.h"
#include "vortex/render/first_person/postprocess/fisheye_effect.h"
#include "vortex/render/first_person/raycast/static_ray_grid.h"
#include "vortex/render/first_person/sprites/sprite_types.h"
#include "vortex/render/first_person/walls/paired_strip.h"
#include "vortex/render/first_person/walls/wall_raster.h"
#include "vortex/render/first_person/walls/vertical_bands.h"
#include "vortex/render/first_person/walls/moving_surfaces.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <utility>
#include <vector>

namespace vortex::first_person { class RayLighting; }

namespace vortex::first_person {

struct RegionLayer;

struct ColumnProjection {
    int width, height;
    double forwardX, forwardY;
    double plane, focal, eyeHeight;
};

struct StandardProjection {
    ColumnProjection columns;
    double planeAndSpriteFocal;
};

// Horizontal FOV in radians. A positive reference width expands the visible
// horizontal interval. Plane and sprite focal length has its own reference.
inline StandardProjection standardProjection(int width,int height,double angle,double eyeHeight,
        double fov,int referenceWidth=0,int focalWidth=0) {
    const double tangent=std::tan(fov*.5);
    const double plane=tangent*double(width)/(referenceWidth>0 ? referenceWidth : width);
    return {{width,height,std::cos(angle),std::sin(angle),plane,width/(2*plane),eyeHeight},
            (focalWidth>0 ? focalWidth : width)/(2*tangent)};
}

// Kept inline for both the renderer and clients that query individual columns.
constexpr Point columnRay(const ColumnProjection& projection, int column)
{
    const double offset = (2 * (column + 0.5) / projection.width - 1) * projection.plane;
    return {projection.forwardX + projection.forwardY * offset,
            projection.forwardY - projection.forwardX * offset};
}

enum class Stage { Rays, Walls, Planes, Sprites };
// If supplied, both callbacks must remain valid through render and must
// not throw. Samples are reported at scope exit, including during unwinding.
struct Timing {
    void* context = nullptr;
    std::uint64_t (*now)() = nullptr;
    void (*sample)(void*, Stage, std::uint64_t) = nullptr;
};

// Prepared surfaces use the camera origin. The optional grid indexes scene.walls
// in the same order. Forward is unit length and rays are left unnormalized.
struct View {
    CameraPose camera;
    ColumnProjection projection;
    double wallHeight;
    // Kept explicit for callers with independently rounded plane/sprite focal lengths.
    double planeAndSpriteFocal;
    const PreparedRayScene& scene;
    StaticRayGrid* grid = nullptr;
    WallAttenuation wallAttenuation{};
    double spriteReferenceHeight = 150; // Positive logical height for sprite size caps.
    // Borrow immutable inputs through return. The field, if supplied,
    // overrides the single light. Neither changes material residency.
    const CellLight* light=nullptr;
    const IndexedLightField* lightField=nullptr;
    // Optional base elevation for opaque and masked wall hits, in world units.
    // Borrow through render. Callbacks must be deterministic, thread-safe and
    // non-throwing. Planes, decals and sprites retain their own coordinates.
    // Missing or non-finite elevations use zero. See tests/vortex/masked_walls.cpp.
    const void* wallBaseContext = nullptr;
    double (*wallBase)(const void*, const RayHit&) = nullptr;

    // Optional per-hit coverage policy for the same surfaces. Shares the
    // context, lifetime and threading contract of wallBase. Default Continuous.
    WallRows (*wallRows)(const void*, const RayHit&) = nullptr;

    // Opt into inclusive pair edges for opaque profiles with distinct type
    // IDs per segment. At a 90 degree field of view, an adjacent pair's
    // same-lane hit wins only at greater projected integer height. Use
    // RayHit::sampleColumn for material sampling. Same lifetime as wallRows.
    // Ties retain the current hit. Masks and direct queries are unchanged.
    // See tests/vortex/ray_world.cpp for the one-pair limit.
    bool pairedEdges = false;
    // With pairedEdges, also consider the second adjacent pair on each
    // side and prefer the rightmost source on equal integer heights.
    // A valid projected pair may replace an out-of-span physical hit.
    bool extendedPairEdges = false;
    // Optional incident RGB for standard full-height scenes. Borrow through draw.
    const first_person::RayLighting* radiance = nullptr;

    ProjectedColumn project(const RayHit& hit) const {
        const double base = wallBase ? wallBase(wallBaseContext, hit) : 0.;
        const double eye = std::isfinite(base) ? projection.eyeHeight - base : projection.eyeHeight;
        if (wallRows) {
            auto rows = wallRows(wallBaseContext, hit);
            rows.sampleColumn = hit.sampleColumn;
            if (rows.mode == WallRows::Paired || rows.mode == WallRows::Centered ||
                rows.mode == WallRows::Opening)
                return projectPairedWall(projection.width, projection.height, projection.focal,
                                         eye, wallHeight, hit.distance, hit.segmentPosition, rows);
        }
        return projectWall(projection.height, projection.focal, eye, wallHeight, hit.distance);
    }

    SceneLighting lighting() const { return {light,lightField}; }
};

// Use the selected segment, including dynamic leaves and grid hits. A ray
// parallel to an axis retains its exact camera coordinate on the other axis.
inline double wallLightGain(const View& view,int column,const RayHit& hit) {
    const auto lighting=view.lighting();
    if (!lighting) return 1.;
    const auto ray=columnRay(view.projection,column);
    const auto coordinate=[&](double world,double start,double direction) {
        if (direction==0.) return start;
        return std::isfinite(world) ? world : std::fma(hit.distance,direction,start);
    };
    return lighting.sample(coordinate(hit.world.x,view.camera.x,ray.x),
                           coordinate(hit.world.y,view.camera.y,ray.y))/255.;
}

// Depth-only compatibility query. Recover the segment only for an actual
// hit at this depth. Rendering already has the hit and never recasts.
inline double wallLightGain(const View& view,int column,double depth) {
    if (!view.lighting()) return 1.;
    const auto hit=castPreparedSceneRay(view.scene,columnRay(view.projection,column));
    return wallLightGain(view,column,hit.distance==depth ? hit : RayHit{depth,0});
}

using ColumnVisitor = bool (*)(void*, int, const RayHit&, const ProjectedColumn&);
bool visitWallColumns(const View& view, ColumnVisitor visitor, void* context,
                      Timing timing = {});

struct WallSample {
    const Texture* texture = nullptr;
    int textureX = 0;
    Rgb color{};
};
using WallMaterial = WallSample (*)(const void*, const RayHit&);

struct SpriteLayer {
    const sprites::Bank* bank;
    const std::vector<sprites::Instance>* objects;
    bool selfLit = false; // Preserve authored colours under ray lighting.
};

// Optional full-height cutouts. Prepare these surfaces at View::camera, outside
// the opaque scene/grid. The regular wall resolver supplies the texture and U.
// mask(context, material) returns a row-major byte per texel (zero is a hole).
// Borrow immutable surfaces, textures and masks through render. Callbacks must
// be deterministic and safe for concurrent calls. See tests/vortex/masked_walls.cpp.
struct MaskedWallLayer {
    const std::vector<PreparedRaySurface>& surfaces;
    const std::vector<std::uint8_t>* (*mask)(const void*, std::uint16_t);
    const void* context = nullptr;
    // Optional absolute-height opaque or masked runs for regional elevations.
    // The mask callback is needed only for bands marked masked.
    const std::vector<VerticalBand>* bands = nullptr;
    // For surfaces only, treat the projected interval as an opening and sample visible rows
    // outside it using a texture stretched over the full viewport height.
    // Order, mask ownership and depth comparisons are unchanged.
    bool outsideOpening = false;
    const MovingSurfaces* moving = nullptr; // Borrowed, both uniform and elevated scenes.
};

struct SceneStyle {
    WallMaterial wallMaterial = nullptr;
    const void* wallContext = nullptr;
    std::uint32_t ceilingColor = 0, floorColor = 0;
    const PlaneBank* planes = nullptr;
    double planeRepeat = 0;
    const SpriteLayer* layers = nullptr;
    std::size_t layerCount = 0;
    // Optional, caller-owned world-space decals and per-game materials.
    const std::vector<effects::Decal>* decals = nullptr;
    const decals::Material* decalMaterials = nullptr;
    std::size_t decalMaterialCount = 0;
    FisheyeEffect* fisheye = nullptr;
    // Optional observation before and after each active sprite layer.
    void (*observeLayer)(void*, std::size_t, bool after, const std::vector<std::uint32_t>&) = nullptr;
    void* layerContext = nullptr;
    // Composited over opaque scenery and before sprites. Invalid visible samples
    // fail the frame. Discard its outputs and retry with corrected inputs.
    const MaskedWallLayer* maskedWalls = nullptr;
};

// Optional CPU layer diagnostics. Bind before each draw. The caller keeps
// the capture alive until render returns. Snapshot the unmodified frame
// immediately before the selected sprite layer, then measure changed pixels
// before postprocessing. An absent layer leaves both results empty. Serial
// and worker rendering publish on the calling thread.
struct LayerCapture {
    std::vector<std::uint32_t> before;
    std::size_t changed{};

    void bind(SceneStyle&,std::size_t layer);
    // Compare equally sized frames, throwing invalid_argument on mismatch.
    static std::size_t differences(const std::vector<std::uint32_t>&,const std::vector<std::uint32_t>&);
    // Number of projected bounds intersecting the viewport before occlusion.
    static std::size_t projected(const View&,const SpriteLayer&);
private:
    std::size_t layer_{};
};

// Derived color and coverage belong to one rendering context. A weak key
// distinguishes layer lifetimes even when an allocator reuses its address.
struct PreparedStain {
    static constexpr int resolution=effects::StainLayer::resolution;
    std::array<std::uint32_t,resolution*resolution> packed{};
    std::array<std::uint8_t,resolution> inkFirst{},inkLast{};
    bool inkBoundsReady=false;
    std::uint64_t revision=0, paletteSignature=0;
};
using StainCache=std::map<std::weak_ptr<const effects::StainLayer>,std::map<const effects::StainLayer*,PreparedStain>,std::owner_less<>>;
// Winning wall sample, shared by the opaque receiver and its paint.
struct WallLightColumn {
    unsigned face{};
    double u{}, top{}, inverseHeight{};
};
struct RenderBuffers {
    // Sprites and masked walls request pixel depth. Planes or decals request coverage.
    // Column depths and coverage describe opaque walls only. Coordinates are physical.
    std::vector<double> depth;
    std::vector<std::pair<int, int>> wallCoverage;
    std::vector<double> wallDepthColumns;
    StainCache stains;
    std::vector<WallLightColumn> wallLight;
};

// Pixels must contain exactly width * height entries.
void fillBackground(std::vector<std::uint32_t>& pixels, int width, int height,
                    std::uint32_t ceiling, std::uint32_t floor);

// The caller owns the framebuffer and reusable scratch buffers. Fisheye, when
// enabled, warps color only after the ordered sprite layers have been drawn.
bool render(const View& view, const SceneStyle& style, std::vector<std::uint32_t>& pixels,
            RenderBuffers& buffers, Timing timing = {});

// Shared input checks before either backend starts regional scene preparation.
bool validRegionalInputs(const View&, const SceneStyle&, const RegionLayer&);

// Borrow regions and textures read-only through return. Set style.planes to null
// and planeRepeat to a positive finite world period. Exterior keeps background.
// Active floor/ceiling decals are unsupported. On false discard frame and scratch
// contents before retrying. See docs/rendering.md and tests/vortex/region_scene.cpp.
bool renderWithRegions(const View& view, const SceneStyle& style, const RegionLayer& regions,
                       std::vector<std::uint32_t>& pixels, RenderBuffers& buffers, Timing timing = {});

} // namespace vortex::first_person
