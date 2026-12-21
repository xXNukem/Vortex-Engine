# First-person rendering

For an elevated regional scene use absolute eye Z and wall bands. See [variable-height regional scenes](variable-heights.md) for the public inputs, lifetime and tests.

The high-level interface is [`vortex/render/first_person/scene_renderer.h`](../include/vortex/render/first_person/scene_renderer.h). Its main entry point combines prepared ray intersections, wall rasterization, optional textured planes, ordered sprite layers and an optional fisheye post-process.

## Coordinates and pixel data

- `vortex::Point` stores two `double` coordinates (`x`, `y`). `vortex::CameraPose` stores `x`, `y` and `angle`: angle `0` faces `+X`, and positive angles rotate towards `+Y`.
- `first_person::ColumnProjection` provides `width`, `height`, a unit forward vector (`forwardX`, `forwardY`), a camera-plane scale (`plane`), `focal` and `eyeHeight`. `columnRay()` returns an **unnormalized** ray for a screen column. The projection and camera pose must describe the same view.
- Wall segment material identifiers are `uint16_t` values supplied by the game, not built-in material classes. `RayHit::segmentPosition` lies in `[0, 1]`; `textureSpan` identifies the active material-U fraction.
- A `Texture` has positive dimensions and row-major `Rgb` pixels. `validTexture(texture)` checks the dimensions against its pixel count.
- Output pixels are 32-bit packed values in `0xRRGGBBFF` order. `packOpaqueRgb(r, g, b)` produces this format. The sample and tests use an opaque `0xFF` low byte.

The host application selects framebuffer dimensions and how those pixels are displayed or scaled. The CPU renderer does not create a window or an SDL texture.

## Minimal scene

The following is a standalone C++17 example. It creates one wall, shades it with a flat color and renders into an application-owned framebuffer. The shapes and API calls follow the independent CPU consumer in `tests/vortex/cpu_scene.cpp`.

```cpp
#include "vortex/render/first_person/scene_renderer.h"

#include <cstdint>
#include <vector>

int main()
{
    constexpr int width = 320;
    constexpr int height = 200;
    constexpr double focal = 200.0;
    constexpr double eyeHeight = 12.0;

    const vortex::CameraPose camera{}; // Origin, facing +X.
    const vortex::Point origin{camera.x, camera.y};

    vortex::PreparedRayScene scene;
    scene.walls.push_back(vortex::prepareRaySurface(
        {48.0, -32.0}, {48.0, 32.0}, origin, 1, 1.0));

    namespace fp = vortex::first_person;
    const fp::ColumnProjection projection{
        width, height, 1.0, 0.0, width / (2.0 * focal), focal, eyeHeight};
    const fp::View view{camera, projection, 24.0, focal, scene};

    fp::SceneStyle style;
    style.ceilingColor = 0x102030ff;
    style.floorColor = 0x304010ff;
    style.wallMaterial = [](const void*, const vortex::RayHit&) {
        return fp::WallSample{nullptr, 0, {200, 60, 40}};
    };

    std::vector<std::uint32_t> pixels(width * height);
    fp::RenderBuffers buffers;
    if (!fp::render(view, style, pixels, buffers)) return 1;

    // The application now presents `pixels` using its chosen platform API.
    return 0;
}
```

`fp::render()` returns a success flag. `View::wallHeight` and `planeAndSpriteFocal` are explicit so applications can retain their chosen projection and rounding conventions. The example deliberately uses the unindexed raycasting path (`View::grid == nullptr`).

## Multicore rendering

Create one `first_person::RenderWorkers` from
[`render_workers.h`](../include/vortex/render/first_person/render_workers.h)
and reuse it between frames:

```cpp
vortex::first_person::RenderWorkers workers{4};
// For each frame:
workers.render(view, style, pixels, buffers);
```

The thread count includes the calling thread. Passing one runs on the calling
thread. Passing zero selects the reported hardware concurrency, bounded to one
through eight threads. Calls on a worker instance must be serialized. Each call
returns after all workers finish using its inputs and buffers.

The wall material resolver may be called concurrently and in any column order.
Its returned textures must stay valid and immutable throughout the wall pass.
Keep any mutable callback context synchronized. Use `first_person::render()`
for ordered wall callbacks and `Timing`.

Layer observers run on the calling thread before and after each active sprite
layer. The previous work has joined before the callback, and sprite preparation
starts after the callback returns. A caller can use these boundaries to inspect
the frame or update textures and indices for the next layer. Keep the inputs
to a layer stable while it runs.

Rays and walls use disjoint column ranges. Depth expansion and textured planes
use row ranges. Fisheye builds its lookup by rows and warps into disjoint
regions of its existing destination buffer. Indexed casts share the grid
geometry and keep temporary intersection data per thread in the parallel pass.

Sprite preparation projects and clips in input order, applies the S02
opaque-rectangle and wall-column gates, and builds shared horizontal sampling
runs. Large batches rasterize into disjoint row bands of color and depth, with
each band visiting sprites in input order. Subdividing large bands keeps the
working set of color and depth rows in cache. Small batches use the calling
thread. A wall impact first resolves the wall slope against live depth after
preceding sprites finish. It can then rasterize its own rows in parallel.
Batches and layers join before the next one starts. All stages use the same
rasterization code as the serial entry point.

The release benchmark accepts a thread count as its fourth argument. An
explicit count compares frame and layer output without the ordered wall trace.
The CSV reports elapsed render time and process CPU time separately.

```sh
vortex_render_benchmark time 31 mixed 4
vortex_render_benchmark write mixed.bin mixed 1
vortex_render_benchmark verify mixed.bin mixed 4
```

## Supplying a scene

1. Collect the wall segments and the game-defined `uint16_t` material IDs.
2. For the current camera origin, build `PreparedRayScene::walls` using `prepareRaySurface(start, end, origin, material, textureSpan)`.
3. If the scene has visible dynamic surfaces, supply pre-filtered `PreparedRayScene::dynamicSurfaces`. The raycast API distinguishes static walls and dynamic surfaces, and will not let a dynamic hit replace a nearer static hit.
4. Optionally create a `StaticRayGrid` from static wall endpoints and give its pointer to `View`. The grid's segment order must exactly match `scene.walls`.
5. Supply `SceneStyle`: a wall-material callback, optional plane textures, optional sprite layers and optional fisheye processing.
6. Call `render()` using the caller-owned framebuffer and reusable `RenderBuffers`.

The wall callback is `WallSample (*)(const void*, const RayHit&)`. Its returned `WallSample` contains either a texture pointer and texture column, or a flat `Rgb` color. `SceneStyle::wallContext` is passed through to the callback.

For example, the supplied CPU test selects a texture column using `hit.segmentPosition`:

```cpp
style.wallContext = &wallTexture;
style.wallMaterial = [](const void* context, const vortex::RayHit& hit) {
    const auto* texture = static_cast<const vortex::Texture*>(context);
    const int x = std::min(texture->width - 1,
                           int(hit.segmentPosition * texture->width));
    return vortex::first_person::WallSample{texture, x, {}};
};
```

The last snippet needs `<algorithm>` and a valid `vortex::Texture wallTexture` that outlives the render call. Dynamic materials may use `RayHit::textureSpan` as required by the caller's mapping rules.

### Optional spatial index

```cpp
vortex::StaticRayGrid grid([&](auto addSegment) {
    for (const auto& segment : segments)
        addSegment(segment.start, segment.end);
});

if (grid.valid()) {
    // Include &grid as the last member of first_person::View.
}
```

Here `segments` must enumerate the exact endpoints of `scene.walls`, in the same order. `StaticRayGrid::minimumWalls` is `64`; the API allows a `force` argument for diagnostics/small scenes. Its documented indexed profile supports coordinates within `[-262144, 262144]` and segment component lengths up to `131070`; other scenes fall back to a scan. Rebuild on geometry changes. For lower-level indexed casts, compute `grid.backtrack(camera)` for the matching origin/index.

## Floors and ceilings

Without plane textures, the renderer can fill flat background colors from `SceneStyle::ceilingColor` and `floorColor`. For textured planes, pass a `vortex::PlaneBank` and a valid positive world-space repeat period:

```cpp
vortex::PlaneBank planes{
    {128, 128, std::vector<vortex::Rgb>(128 * 128, {32, 144, 32})},
    {128, 128, std::vector<vortex::Rgb>(128 * 128, {16, 32, 144})}
};
style.planes = &planes;
style.planeRepeat = 640.0;
```

`PlaneBank` contains `floor` and `ceiling` textures. The plane renderer projects horizontal rows; its optional wall-coverage mask avoids drawing plane pixels hidden by opaque walls. A nonpositive or non-finite repeat period leaves the planes untouched. `RenderBuffers::wallCoverage` is populated when planes are provided.

### Plane region queries

Include [plane_regions.h](../include/vortex/render/first_person/planes/plane_regions.h) and link
`Vortex::CPU`. These optional XY queries determine spatial ownership before visibility.
They have no effect on existing drawing calls, wall coverage, motion or material selection.

```cpp
using namespace vortex::planes;
RegionSet regions;
RegionIssue issue;
std::vector<RegionInterval> spans;
if (regions.replace({{{-1, 0}, {1, 0}, {1, 2}, {-1, 2}},
                     {{1, 0}, {4, 0}, {4, 2}, {1, 2}}}, &issue)) {
    const auto owner = regions.locate({1, 1}); // 0, on the shared edge
    const Row row{-2, 1, 1, 0, 1, false};
    if (regionIntervals(regions, row, 9, spans)) {
        // [1,4) belongs to region 0 and [4,7) to region 1.
    }
}
```

**Simple contours with `replace`.** Supply simple convex or concave rings of at least three ordered vertices in
world units, in either winding. Omit the closing copy of the first vertex. Consecutive
collinear edges must advance. Rings may touch at vertices or share complete edges with
interiors on opposite sides. Split both sides at every junction before submission.
Holes, self-contact, overlaps, nesting and implicit subdivisions are unsupported.

`replace` copies vertices and prepares bounds in input order. An empty list clears the set.
On failure the previous snapshot survives. The first detected error reports a reason and
available zero-based region and edge indices, with edge i starting at vertex i. Invalid
coordinates report their vertex index in the edge field. Success clears the diagnostic.
Allocation exceptions propagate. Indices refer to one snapshot. Synchronize replacement
and destruction with readers. Concurrent queries need separate output vectors.

**Selected faces with `replaceFaces`.** Include
[`planar_faces.h`](../include/vortex/core/geometry/planar_faces.h). Pass the unchanged
[Core subdivision and faces](planar-subdivision.md) from the same extraction. The
[installed example](../examples/room/cases.cpp) also exercises this route.

```cpp
vortex::PlanarSubdivision graph;
vortex::PlanarFaces faces;
vortex::planes::FaceRegionIssue error;
if (vortex::buildPlanarSubdivision(points, segments, graph) &&
    vortex::extractPlanarFaces(graph, faces) &&
    regions.replaceFaces(graph, faces, order, &error)) {
    // Material pair i and locate() result i refer to faces.faces[order[i]].
}
```

Supply unique bounded face indices in a `std::vector<std::size_t>`. Exterior index zero
is invalid. An empty selection clears the snapshot and leaves the regional background.
Each selected face includes its outer and inner boundaries and excludes the strict
interiors of its holes. Select enclosed faces separately to fill them. Contacts at
vertices are valid. Bridges have no area. Membership and the row sweep combine rings
within each face, with one material pair and one plane phase regardless of hole count.
The first published face wins boundary ties. The same row spans are independent of
the graphics backend. GPU regional composition remains pending.

Preparation owns copies of selected coordinates and bounds. Release the Core inputs
after return. Materials remain separate loans as described below. Keep the same
snapshot across camera and material changes. Use the same synchronization as for
`replace`. On failure the previous snapshot survives. `FaceRegionIssue` reports
`invalidFace`, `duplicateFace`, `invalidGeometry`, `invalidBoundary`, `invalidIncidence`,
`capacity` or `allocation` with local face and edge indices when available. Success
clears it. The optional fifth argument limits selected directed edge uses, including
both uses of a shared edge when both faces are selected. It defaults to `size_t` max.

Checks cover canonical coordinates and indices, directed uses, closure, winding,
side incidence and nesting witnesses. They cannot authenticate the input pair or
certify manually edited geometry. Supply Core outputs without mutation. Preparation
does not repeat intersections or extraction. Structural checks are linear in the
published geometry. Additional containment checks compare inner boundaries to
their outer ring and clockwise boundary witnesses to other selected face bounds,
scanning candidate rings in the worst case.

**Coordinates.** [Core contour predicates](../include/vortex/core/geometry/contour.h)
use IEEE binary64 with round-to-nearest and gradual underflow. Disable fast math.
Use zero or magnitudes from 2^-240 through 2^240 for each vertex coordinate.
Outside this range finite nonzero coordinates report `numericRange`. These bounds leave
room to scale both factors by 2^240 and retain the exact product residuals for ambiguous
orientation tests, including a subnormal query coordinate. Points on a boundary belong
to the earliest region in publication order. Exterior and nonfinite queries return `std::nullopt`.

**Rows.** Pass a successful `projectRow` result and a positive physical width. Use finite
origin and step components, a nonzero step vector and finite positive depth. Both endpoint
centers must have magnitude at most 2^240 per axis. Each center uses
`std::fma(double(column), step, origin)` on both axes, as in `visitLightSpans`.
The operation replaces the caller's output with increasing, disjoint half-open column
ranges, omitting exterior samples. An empty result is valid. Invalid inputs return
`false` with empty output. Keep the vector to reuse its capacity.

Simple contour preparation checks edge pairs and can take quadratic time. Row queries discard disjoint
boxes, subdivide edge crossings in column space and sweep the sorted changes of parity
and boundary ownership. Ambiguous near-collinear runs may require checking individual
centers against that edge. There is no framebuffer allocation or full polygon search
per column. See [geometry cases](../tests/vortex/plane_regions.cpp) and the
[installed client](../examples/room/cases.cpp).

### Rendering bounded planes on the CPU

Include `plane_regions.h` and [render_workers.h](../include/vortex/render/first_person/render_workers.h).
Given the prepared `regions` above, a valid `view` and a `Texture tile`, bind one pair per region
in input order. The first pair below shares one image across both sides. The second uses a
solid ceiling. The two calls illustrate alternative ways to draw the same frame.

```cpp
namespace fp = vortex::first_person;
const std::vector<vortex::planes::RegionMaterials> materials{
    {{&tile}, {&tile}}, {{&tile}, {nullptr, {80, 90, 110}}}};
const vortex::planes::RegionLayer layer{regions, materials};
fp::SceneStyle style;
style.planeRepeat = 64;
style.floorColor = 0x303030ff;
style.ceilingColor = 0x202838ff;
fp::RenderBuffers buffers;
std::vector<std::uint32_t> pixels;
fp::RenderWorkers workers;
const bool serialOK = fp::renderWithRegions(view, style, layer, pixels, buffers);
const bool poolOK = workers.renderWithRegions(view, style, layer, pixels, buffers);
```

Keep the set, table and images alive and immutable until the synchronous call returns.
Reuse the pool and buffers across frames. Serialize calls on one pool. Independent views
can share immutable inputs with separate outputs and scratch buffers. Material changes
between calls require no geometry replacement. A null texture uses the surface's RGB
fallback. A non-null texture must satisfy `validTexture`, even outside the view.

Leave `style.planes` null. Use a positive finite `planeRepeat` shared by all surfaces.
The floor is at Z = 0 and the ceiling at `view.wallHeight`, with the eye strictly between
them. Use positive finite projection scales and a unit forward vector as supplied by
`standardProjection`. The plane pass intersects region intervals with opaque wall
coverage and lighting runs, retaining the global sampler's absolute world phase.
The center rule above applies even when rounding puts a sample just outside an edge.
Exterior centers and the odd-height horizon keep their respective background colors
until covered by other layers. An empty set and empty table draw no plane surfaces.

Planes leave depth untouched. Wall decals, masked walls, sprites and fisheye follow in
that order. Visible floor or ceiling decals with a bound material are rejected because
the decal pass does not clip them to regions. The global entries retain their original
plane and decal behavior.

Invalid bindings, incompatible layers and invalid view parameters detected at entry
return `false` before updating the outputs. A projected row outside the supported
coordinate range, a bad visible cutout or a failed postprocess can fail after writing.
Discard the failed frame and reuse the buffers on retry. Worker ranges finish before
return or exception propagation. The sequential entry accepts the usual optional
`Timing` argument and includes interval generation in `Stage::Planes`.
See [regional scenes](../tests/vortex/region_scene.cpp) and
[masked wall composition](../tests/vortex/masked_walls.cpp).

## Sprite layers and occlusion

A sprite bank contains `sprites::Image` entries with a texture, image anchors and per-pixel `indices`. The index **0** is transparent, regardless of the stored RGB value. Each `sprites::Instance` supplies a world position, vertical placement (`z`, `height`), image index and optional horizontal/vertical flips.

Example based on the CPU consumer:

```cpp
const vortex::sprites::Bank spriteBank{{
    {{2, 2, std::vector<vortex::Rgb>(4, {255, 224, 0})},
     1, 1, {0, 1, 1, 1}}
}};
const std::vector<vortex::sprites::Instance> objects{
    {24.0, 0.0, 12.0, 12.0, 0}
};
const vortex::first_person::SpriteLayer layers[] = {
    {&spriteBank, &objects}
};
style.layers = layers;
style.layerCount = 1;
```

Layers are rendered in the order supplied. `RenderBuffers::depth` is populated when sprite layers exist; the rasterizer depth-tests opaque wall and sprite pixels. `sprites::Instance::wallImpact` and `overlaySpriteAtEqualDepth` provide special handling for surface effects at wall depth. These are opt-in flags, not defaults for normal sprites.

The CPU test verifies transparency, a sprite hidden behind a wall, and equal-depth behaviour across two layers. For layer-by-layer diagnostics, `SceneStyle::observeLayer` receives a callback before and after each active sprite layer.

## Fisheye processing

```cpp
vortex::FisheyeEffect fisheye{{1.0, 0.20}};
style.fisheye = &fisheye;
```

`FisheyeEffect::Settings` contains physical `pixelAspect` (pixel width divided by pixel height; greater than zero) and radial `strength` in `[0, 1]`. Strength `0` preserves pixels. Its lookup table is rebuilt only when the dimensions change. In the high-level renderer the effect is applied **after** the sprite layers and changes **color pixels only**, not the geometry or depth buffers.

## Lower-level interfaces

Applications needing finer control can use the individual APIs:

| Header | Operations |
|:--|:--|
| [`raycast_geometry.h`](../include/vortex/render/first_person/raycast/raycast_geometry.h) | `prepareRaySurface`, `intersectPreparedRay`, `castPreparedSceneRay`, `castDynamicSurfaces` |
| [`static_ray_grid.h`](../include/vortex/render/first_person/raycast/static_ray_grid.h) | Indexed static-wall queries |
| [`wall_raster.h`](../include/vortex/render/first_person/walls/wall_raster.h) | Wall projection, shading and column rasterization |
| [`plane_renderer.h`](../include/vortex/render/first_person/planes/plane_renderer.h) | Plane row projection and rasterization |
| [`plane_regions.h`](../include/vortex/render/first_person/planes/plane_regions.h) | Validated XY contours, point ownership and projected row intervals |
| [`plane_material.h`](../include/vortex/render/first_person/planes/plane_material.h) | Plane texture selection and world-to-texel mapping |
| [`sprite_renderer.h`](../include/vortex/render/first_person/sprites/sprite_renderer.h) | Sprite projection and depth-tested rasterization |
| [`fisheye_effect.h`](../include/vortex/render/first_person/postprocess/fisheye_effect.h) | Reusable radial post-processing |

`first_person::visitWallColumns()` exposes per-column `RayHit` and `ProjectedColumn` results via a visitor callback. `first_person::Timing` can collect duration samples for `Rays`, `Walls`, `Planes` and `Sprites`, using caller-supplied `now` and `sample` callbacks. The API does not choose a clock or units for you.

**Source of truth:** [`tests/vortex/cpu_scene.cpp`](../tests/vortex/cpu_scene.cpp) exercises the full render path with a room perimeter, inner geometry, textured planes, sprite occlusion and the fisheye effect.

### Ordered cell queries

Construct a `vortex::GridRayTraversal` with square-cell grid bounds and a
caller-supplied origin and direction. Each successful `next(interval)`
returns an in-bounds cell with positive ray length. The half-open interval
starts at `enter` and ends at `leave`, in units of the supplied direction.
For an origin inside a cell, the first entry face mask is zero. At an
exact corner both face bits are set and the next cell is diagonal. The
final interval reports the exit face at the edge of the map.

A consumer may test any number of surfaces with `intersectPreparedRay`,
retain hits within the current interval, or stop requesting cells.
`RenderWorkers::visitGridRays` uses the existing pool and synchronously
visits independent cursors by input index. Keep input rays immutable
and give each index its own result storage. Traversal state fits on the
stack. See `first_person/raycast/grid_traversal.h` for numeric limits.

### Ordered vertical spans

RenderWorkers::composeVerticalSpans composites caller-supplied RGBA atlas
samples over a populated framebuffer. Each column references an ordered
range of VerticalSpan values. Later writes cover earlier ones. Independent
write bounds and signed rational sample coordinates preserve phase through
clipping. The addition uses the existing CPU worker pool without per-pass
scratch allocations. The default scene renderer and GPU pipeline keep their
existing entry points. Scalar descriptors and flat array offsets also permit
a future backend to upload the same batch.

## Publishing mutable graphics and drawing an interface

Publish changes between rendering jobs. Use sprites::Bank::editImage to acquire an image for an exclusive edit. Release that reference before rendering or publishing further edits. For paired mask and RGB edits, copyImageRegion and rotateImageColumn validate both planes and publish the edit. Copies get distinct bank identities and assignment advances the destination revision. The standard GPU compositor keeps its atlas across frames and layer reordering. Changed pixels and coverage update the affected image rectangles. A changed bank set, dimensions or slot layout requires replacement. ParticleVisuals::configure prepares all variants before publishing the replacement.

TextureBank::applyPatches validates a batch of RGB patches with borrowed source textures from outside the destination bank. An unchanged texel causes no revision change. Supply a texture's stamp when creating its SurfaceMaterial. Materials::synchronize compares catalog generation, source slot and content revision for each binding. Successfully uploaded rectangles retain their stamps after a later failure. Explicit update invalidates that rectangle's stamp. Rebuild the material catalog when changing its layout. Fixed-layout plane textures and explicit overrides may remain immutable for the life of a scene.

RenderBuffers owns CPU preparation for one view, including the colors derived from each StainLayer and its palette. Separate buffers and worker pools can read one published simulation layer concurrently. Finish simulation edits before either view starts rendering. A layer's dirty bounds, mask and revision belong to simulation. The renderer reclaims preparation for expired layer owners. Render and GPU share decal axes, projection and clipped bounds.

OverlayLayout describes physical world dimensions, the logical overlay width, world rows and total rows. The caller selects integral or fractional centering, per-row corner widths, panel edge colors and palettes. OverlayCoordinates caches the physical intervals, samples and panel indices of an unchanged layout for both backends. composeOverlay compares a complete logical color image with world-center samples and writes a separate physical destination. GPU OverlayPass consumes a resident RGBA8 world target and a distinct RGBA8 output on its device thread. In its logical overlay, zero preserves the world and an optional marker selects a palette entry by quantized channel sum. Channel tables apply to the composite. Layout and layer data are borrowed for one call. The pass retains capacity and committed data between frames, cancels rejected recordings and retries uncommitted changes on the next draw. Submit the application presentation after draw succeeds.

An optional `OverlayInset` places a separate world texture at a physical pixel origin with integer nearest-neighbor magnification. Core and GPU share the layout and logical color layer. Zero reveals the world, opaque colors retain their full coverage, and the uncovered background is black. The GPU inset path accepts a physical output and direct colors.

Core's `IncrementalLine(dx, dy)` retains the error of a directed integer line across calls. Each call to `advance(move)` visits the major axis first and passes the axis and signed unit step to the callback. Returning false stops that step at the rejected axis. The caller owns coordinates, collision rules and lifetime. Assigning a new line resets the error for a new direction.

Core's `visitIntegerLine` emits Bresenham pixel coordinates synchronously for indexed or packed destinations. The caller selects the vertical endpoint convention and clips emitted coordinates. The `vortex_integer_line` and `vortex_scene_residency` tests cover endpoint rules and inset composition.

## Variable lenses on indexed grids

The low-level CPU and GPU grid renderers share the camera, lighting and span preparation. Clients keep the source tables immutable until the synchronous render and its workers complete. Existing aggregate initializers retain the original mapping.

- [Tabulated projection](../include/vortex/render/first_person/raycast/tabulated_projection.h) offers `perspectiveFocal(referenceWidth, horizontalDegrees)` and `perspectiveOffsets(width, focalPixels, quarterTurn)`. Choose a positive reference width and an angle strictly between 0 and 180 degrees. The focal length rounds to the nearest positive representable integer or throws. The output width must be even and at least four. The quarter turn is in 1–16384 units. The caller owns the signed offsets and may insert authored central rays before calling `tableColumns`. Both builders are stateless. See [grid_planes](../tests/vortex/grid_planes.cpp).
- [GridPlaneView](../include/vortex/render/first_person/planes/grid_planes.h) accepts optional borrowed integer vectors. Supply one column offset for every group, including the last partial group, and one row index per native half-row, top first. Positive `panoramaPeriod` wraps the column after adding the origin. Zero disables wrapping. With no maps, groups and rows advance sequentially. Both paths use the same fixed-point UVs. Keep the final coordinates within the supplied panorama and signed 16.16 range. Short maps are rejected before worker dispatch.
- [IndexedLighting](../include/vortex/core/graphics/indexed_lighting.h) returns a copy from `withDepthScale(numerator,denominator)`. Both factors must be positive. The ratio converts projected sizes to the selector's reference units, rounded to the nearest unsigned depth with saturation. Existing translation and field lifetimes apply. See [light_field](../tests/vortex/light_field.cpp).
- [SegmentView](../include/vortex/render/first_person/raycast/projected_segment.h) accepts signed clipping slopes up to eight in magnitude, logical widths through 12288 and scale through 24. Endpoints, clipping and depth still use the same fixed-point arithmetic. See [projected_segment](../tests/vortex/projected_segment.cpp).
- [OverlayInset](../include/vortex/core/graphics/overlay_layout.h) can skip `cropTop` source rows before integer magnification. This places an off-centre horizon without moving the logical overlay. Supply the entire source texture, retain at least one row and fit the remaining rectangle in the destination. Leave the crop at zero for a disabled inset. The GPU call runs on the device thread under the existing OverlayPass ownership rules. See the CPU and GPU comparisons in [scene_residency](../tests/vortex/scene_residency.cpp).

## Indexed plane batches and panorama residency

A visitor can opt into `GridPlanePolicy::skyColumns` to receive one signed
16.16 panorama U per physical column. Supply an exclusive output vector for
the duration of the synchronous call. The table is complete before worker
callbacks start. They may read it concurrently. Use it at the destination x
with the interval's V. Intervals can cross panorama groups in this mode.
A null pointer retains group boundaries and inline UVs. CPU targets use their
own scratch table and reject simultaneous visitor output. Coverage, native
sample pairing, lighting and keyed transparency still determine pixel values.

`IndexedGridScene` uses this path through `PreparedSpanScene`. A separate
fragment storage buffer carries an enable word followed by the column map.
The command owner compares it independently of rows, columns and atlas
contents. Only a successful submit commits the resident copy. Standalone
horizontal spans record the disabled flag on each upload so a cancelled
command can be retried. Rebuild shaders and clients together because the
binding layout and C++ object sizes changed. See grid_planes and
scene_residency for parity, changes of mapping and fallback coverage.
The general scene renderer clears the entire attachment before a partial
floor blit to preserve the background outside the Vulkan blit region.

`StepClock::tickFraction()` reads the fractional oscillator phase on the owner
thread without consuming pending ticks. A consumer chooses its interpolation
policy and step size. Existing clients can ignore this accessor. Installed
room tests exercise the public headers. Downstream applications should
rebuild against the same headers and libraries.
### Paired strips

Use `vortex/render/first_person/walls/paired_strip.h` from Vortex::CPU
for a fixed 90 degree view with paired horizontal samples. Given a visible
segment, `projectPairedStrip` returns the screen column and an optional
source pair. Resolve the two pixels by column parity. A partially mapped
material can use just the column and preserve its own subinterval.
`samplePairedStrip` also handles screen-space strips with varying
endpoint heights. Both operations are pure value queries. The installed
room exercises both in gridCase. Existing wall profiles are unchanged.

Each signed 16.16 basis component must be within [-65536,65536] and
the basis must be nonzero. Supply a unit direction for a true camera.
Coincident source endpoints are degenerate. Reversed coverage means
that the first projected pair exceeds the last after quantization. A
radial or subpixel segment resolving to a single pair retains that
pair under inclusive coverage. See the [projection cases](../tests/vortex/projected_segment.cpp).

### Centered wall rows

Select `WallRows::Centered` through `View::wallRows` to use paired projection
with a symmetric sampling rule. When the wall is taller than an even viewport,
the eye is at half wall height relative to its base and both profile offsets are
zero, `View::project` preserves the integer height including odd values and sets
`ProjectedColumn::centerOut`. For even texture heights each half starts on
its innermost source row. Exact boundary ties use the inner row. Odd textures
use the usual pixel centres on that projection. Other poses and dimensions use
the existing paired convention. Continuous remains the default.

Use `projectedTextureRow(y, column, rows)` for a covered screen row and positive
texture height. CPU shading, masks and GPU preparation use this same value
query. No references are retained. The projection and query can run in parallel.
The new trailing field defaults to false. Rebuild consumers of the public
headers together with the libraries. See [row tests](../tests/vortex/masked_walls.cpp).

### Inclusive edges of paired surfaces

Set `View::pairedEdges` for opaque walls whose `wallRows` callback supplies
paired or centered profiles and distinct type IDs per face. The default is off.
The callback follows the same borrowed, thread-safe contract as `wallBase`.
Its results must be deterministic and valid at any hit, including an adjacent
ray. Width must be 4..32768 in multiples of four with a 90 degree horizontal
field of view. Unsupported spans and continuous profiles keep the central ray.

For a finite central hit, compare the same lane of each adjacent pixel pair
at the destination pair, first on the left then on the right. Only strictly
greater raw integer height wins. Exact ties leave the current winner. An
overlap must fall inside both projected intervals, including endpoints.
This local rule cannot reveal a face missing from all three rays. Isolated
subpixel features, unhit columns and ties by authoring order are outside its
scope. It has no effect on masked layers or direct geometry queries.

The traversal holds five consecutive raw hits on the stack, including the
intervening lanes needed on the next step. A worker reads two columns beyond
its assigned range where available. Selected hits never feed back into this
window. Serial, worker and GPU preparation use the same traversal through
`visitWallColumns` or its internal implementation. There is no shared scratch
buffer or retained reference.

The selected hit preserves the source distance, segment fraction, texture
span and world position. It approximates depth at the destination with that
of the source ray. The additional `RayHit::sampleColumn` is the destination
column on replacement, or -1 otherwise. For paired materials pass it to
`projectPairedStripAt` together with the original projection arguments.
`View::project` handles row selection. Rebuild consumers of these aggregate
headers. See the [edge oracle](../tests/vortex/ray_world.cpp).

### Fixed origin for fully visible strips

A positive `WallRows::centerUnclippedFrom` requests a fixed centre at
`floor(viewportHeight / 2)` for Paired and Centered columns whose even
row count reaches the threshold. Compute clipping from the original raw
height and shifted bounds first. A clipped strip keeps its previous
placement, including the Centered sampling path for oversized walls.
Zero (the default) and negative values keep the translated centre.
The policy is a per-hit value with no retained data. It shares the same
threading and lifetime as `wallRows`. Depth, ties, texture coordinates
and continuous projection are unchanged. Recompile callers of WallRows
with matching headers and libraries. See
[paired projection tests](../tests/vortex/masked_walls.cpp).

### Extended paired edges

With both `View::pairedEdges` and `View::extendedPairEdges` enabled, consider
two adjacent pairs per side. Among distinct surfaces of equal projected
height prefer the source on the right. A hit from the same surface ID does
not replace the previously selected hit or change its depth. Only a
valid projected pair can replace a finite physical hit, including one just
outside its own quantized span. Empty rays stay empty. Continuous and
unsupported spans retain their physical intersections.

`WallRows::spanPosition` may independently replace the hit fraction in
paired projection and edge tests, for example when several subsegments
use a shared projected span. An invalid override (including the negative
default) keeps the hit fraction. It has no effect on physical ray data.
As in the single-pair mode, depth and segment coordinates refer to the
chosen source ray. Each job reads up to four additional columns on either
side, with at most nine raw hits on its stack. No hit is propagated.
Both flags default to false. Recompile callers with matching headers.
See the [extended edge case](../tests/vortex/ray_world.cpp).

### Integer opening margins

For a cutout with symmetric integer margins, select `WallRows::Opening` in
`View::wallRows`. This is useful with `MaskedWallLayer::outsideOpening`.
For a positive projected height H rounded down, the margin on each side
is floor((viewport height − H) / 2). The vertical displacement is the floor
of (eye height above wall base − half the wall height) × H / wall height.
Apply the displacement to both boundaries before clipping. An odd difference
leaves one extra row in the opening. A subpixel height produces an empty
opening even on an odd viewport. The ray depth and depth test are unchanged.
This mode ignores the paired strip parameters. See
[mask tests](../tests/vortex/masked_walls.cpp).

## Ordered indexed edits

[IndexedPatches](../include/vortex/core/graphics/indexed_patches.h) publishes ordered rectangular edits for immutable, equally sized indexed tiles. Keep the base, dimensions and translation policy fixed until `clear()`. Sources always read the base, including self-copies. On a changed edit sequence the host receives a borrowed candidate plus a slot for a single change or an empty optional for multiple changes. Equal pixels skip publication. If the callback throws, the previous CPU state remains available for retry. The callback owns any device rollback. Serialize writes with users of the edited catalog and upload the selected current catalog when creating a backend. See [publication tests](../tests/vortex/indexed_patches.cpp).

## Regional coverage and backdrops

A regional `planes::Surface` may carry a byte opacity array with one entry per texel or explicitly omit coverage. Zero reveals the background. Nonzero draws the texel. The texture and optional mask stay alive throughout the call. Both regional paths use `visitCoverage` with the same world-space sampling for binary holes. The opaque path directly emits a span. The optional `RegionLayer::backdrop` selects a validated rectangle in a resident texture. The caller computes any heading offset. CPU fills independent rows and GPU blits the atlas crop before regional composition. The GPU path does not require frame readback.

For large published region sets a private index partitions edges into bounded Y ranges. Long edges are held once. Each query visits an overlapping edge once and preserves the existing ordered contact and parity rules. A subset of regions at a distinct elevation still uses its explicit selection. For horizontal and vertical edges a candidate column is certified against adjacent fused multiply-add samples. Binary search handles repeated or extreme values. The acceleration data is immutable after publication. Worker scratch remains private to each range. The dense masked-wall path also rejects candidates outside each block of 32 columns. Small scenes retain direct iteration.

The plane-region suite compares indexed rows against individual point location across shared edges and both scan directions. The vertical-region suite covers masks, absent surfaces and backdrops. Validate the installed room and actual hardware backend as well as portable tests when changing this path.

## Moving leaves

Use [MovingSurfaces](mechanisms.md#interchange-and-rendering) to submit
sampled door faces and caps through the depth-aware wall layer. A moving
leaf is excluded from static opaque walls. Reuse prepared static geometry
across motion. The existing surface and sprite paths share its depth.

## Views with pitch

See [Perspective surfaces](perspective.md) for oriented quads, cutouts, per-pixel depth, matching ray queries, worker reuse and separate GPU geometry and catalog revisions. This path is optional. Existing scenes continue to use their selected first-person coverage and projection policies.

## Spatial lighting

[Lighting](lighting.md) documents the optional Perspective lightmap, thread and update contract, CPU and GPU composition, mask sampling, diagnostics and the intensity slice for the original ray paths. The original lighting and palette controls remain available independently. Do not bind a map prepared for different geometry.

The [indexed RGB path](lighting.md#rgb-on-indexed-receivers) adds an optional receiver callback to the shared grid preparation. Use the indexed resolve for its packed gains. This retains the host projection, palette, keying and authored depth tables.
