# Variable-height regional scenes

## Design and ownership

The regional RGB route originally projected one floor and one ceiling and used
the nearest opaque wall distance as a whole-column sprite gate. This gate
cannot describe a sill and lintel with visible space between them. The
indexed grid has specialized tabulated coordinates and game-supplied phases.
Reusing its traversal for continuous XY faces would change those semantics.

Core owns vertical interval intersection and exposed ranges. Render owns
directed material selection, ray preparation, projected band coverage,
row projection and depth. The existing regional layer can opt in to absolute
elevations. Keep the uniform fast path for callers without elevations.
Both backends share pixel-center projection and the ordered run visitor for
partial and binary masked walls. CPU workers use per-pixel depth. GPU
continues to rasterize wall instances, plane intervals and sprite layers in
the standard D32 pass. Elevation changes the existing plane uniforms.
No new backend, shader format, module or dependency is required.

Hosts own topology, material choices, movement thresholds and document
persistence. Neither scene preparation nor traversal implies a gameplay
step rule. Geometry describes a single space per bounded XY face.

## Public inputs and units

- [VerticalRange](../include/vortex/core/geometry/vertical_range.h) describes one finite floor and ceiling in world units. Both must be in [−1048576, 1048576], with a strictly positive difference. A solid retains its two numbers for later editing and has zero clearance. The result of `verticalOpening(a,b,obstructed)` has bottom `max(a.floor,b.floor)` and top `min(a.ceiling,b.ceiling)`. Test `clearance()` before using it. Touching or disjoint intervals, solids and explicit obstructions have no passage. An intersection can be empty even though both inputs are valid.
- [BoundarySide and VerticalBand](../include/vortex/render/first_person/walls/vertical_bands.h) use directed XY edges. Walking from A to B defines left and right. Each side has its own optional physical finish. Material zero is usable. Supply both physical values for a conventional two-sided wall. On reversal swap the complete sides. Applications retain stable IDs, bind 16-bit materials and decide whether to prepare collinear fragments as one continuous surface.
- `first_person::appendBoundary` appends zero, one or two camera-facing intervals. Use nondegenerate finite endpoints and the current camera origin. A physical side covers its full space. Otherwise a solid on the far side closes that space with its solid finish. A higher far floor supplies the lower band, a lower far ceiling supplies the upper band. Clip both to the near space. Coplanar open neighbors add nothing. Disjoint heights cover the near interval once. A solid on the near side has no interior to render. Change only the ray directions for rotation. Reprepare on translation, origin, geometry or finish changes.
- In [RegionLayer](../include/vortex/render/first_person/planes/plane_regions.h), set `elevations` to an array of ranges in exactly the geometry and material order. The projection's eye height and all sprite Z values are now absolute. The reference wall and sprite sizes must remain positive. Skip sprites in filled volumes at the call site. The host resolves point ownership, including on edges, before supplying instances.
- For elevated scenes supply vertical geometry through `MaskedWallLayer::bands` and the usual `SceneStyle::wallMaterial`. Use an empty conventional prepared scene, no ray grid or decals and an empty conventional cutout list. Mark individual bands masked only with a texture and matching row-major binary mask. The mask callback and its context remain application-owned. Callbacks used with workers must support concurrent reads. The regional entry points reject mixed routes and invalid ranges or counts.
- All arrays, points of reference, callbacks and immutable texels must remain alive through synchronous preparation and rendering. Mutation must be serialized with the call. Follow the normal GPU atlas/bank lifetime and invalidation rules between calls. Use distinct buffers per concurrent CPU render. Use one device submission owner for each GPU renderer.

A [standalone C++17 example and test](../tests/vortex/vertical_regions.cpp) constructs two adjacent rooms, submits both wall bands, checks the opening, tests sprite occlusion and compares scalar and worker output. It can be copied into an external CMake project linked to the installed `Vortex::CPU` target. A minimal boundary setup looks like this.

```cpp
#include <vortex/render/first_person/walls/vertical_bands.h>

std::vector<vortex::first_person::VerticalBand> bands;
vortex::first_person::BoundarySide hall{{0,64}};
vortex::first_person::BoundarySide step{{16,48},4,5};
vortex::first_person::appendBoundary(bands, {64,-32}, {64,32}, {0,0}, hall, step);
```

## Visibility and performance

[visitMasked](../src/vortex/render/first_person/walls/masked_walls.h) orders ray contacts near to far, retaining submission order on exact ties. Project each band's endpoints relative to the eye. Use the same pixel-center edges for the mask and rasterization. Only covered pixels consume visibility. The CPU stores the nearest visible depth for each sample in `RenderBuffers::depth`. In an elevated scene `wallDepthColumns` alone cannot answer an occlusion query.

[ElevationRows](../src/vortex/render/first_person/planes/elevation_rows.h) partitions the region indices once per worker range by distinct visible floor and ceiling elevations. Each row uses the standard projection and interval solver restricted to that group. Horizontal planes face into their room. The horizon has no finite intersection. Row and run scratch retain capacity within the work range. CPU planes update samples nearer than existing depth. Sprites then see the combined depth. The public single-thread and RenderWorkers regional routes share this implementation.

[SceneRenderer](../src/vortex/gpu/scene_renderer.cpp) batches plane spans by tile and absolute eye distance. Existing plane uniforms express that separation on either side of the horizon. Wall instances use clipped runs. The device performs shading, texture sampling, depth testing and composition. [Sprites](../src/vortex/gpu/sprites.cpp) lazily creates a second state for the same shaders with strict GREATER against the reversed D32 scene depth. The regular rank path stays available when switching back. State destruction releases both pipelines. Normal rendering requires no readback. The residency test downloads the result only for verification. The existing MSL and HLSL programs, buffer layouts, build-time DXIL and SPIR-V routes and atlas invalidation contract are unchanged.

Without elevations the conventional scene, column traversal, regular plane grouping, indexed grid, masked surfaces and original sprite comparison remain available. Added trailing fields preserve source-level aggregate initialization. Rebuild consumers against matching headers and libraries. No cross-version binary compatibility is promised. Distinct height counts and wall intersections affect cost. This model covers one flat space per XY face. It does not describe slopes or multiple stacked rooms.

## Validation and architecture review

Run `ctest --test-dir <build> -R 'vertical_regions|scene_residency|installed_room'` after a clean install. The GPU residency case compares every channel in 28 small elevated frames, using two projections, seven neighbor spaces and a binary grille toggle with flipped sprites. A skipped device test supplies no hardware evidence. Large textured scenes can differ at texel boundaries due to device precision. Inspect the distribution and maximum error separately, keeping exact fixture comparisons intact.

The ARCH-013/014 ownership self-review is **COMPLIANT** for the extended path. Core intersects ranges, Render prepares and visits projected spans, the CPU worker pool and GPU scene own execution and resource lifetime, and the host supplies side incidence, material choices and traversal policy. The installed client uses the public CPU API and the external level editor uses both installed regional APIs. Existing game entry points retain their input contracts. The architecture contract and dependency graph are unchanged. Device validation remains specific to the tested platform.
