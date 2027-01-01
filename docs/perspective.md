# Perspective surfaces and optional level sessions

## Camera, topology and coverage

Include `vortex/core/geometry/spatial.h` for right-handed XYZ vectors, planes, rays, directed triangles and even-odd decomposition. Positive Z points up. Use finite doubles in one consistent world unit. Rays preserve the parameterization of their direction. A parallel or backwards plane hit returns no point. The triangle intersection is front-facing and returns depth plus the weights of B and C. Give `trapezoids` validated, closed, noncrossing planar contours. Each CCW result lasts through the callback. A collapsed end is legal. Failure to pair edges returns false, so build into a temporary batch before publishing. Retain the output for subsequent elevation edits. These operations have no shared mutable state.

`Vortex::CPU` provides `vortex/render/first_person/perspective.h` for views with pitch. Classic column, indexed and regional entry points keep their existing coverage policies. The new pass consumes already resolved surfaces. The caller chooses materials, visible sides, numeric IDs and moving geometry. Supply convex coplanar quads, CCW from the visible side, with normalized repeating UVs. Reversing the winding exposes the opposite face. Tag zero is neutral. Opaque samples use RGBA8888. A zero mask entry cuts out a texel. Keep the matching catalog with both batches. Invalid image sizes or masks throw on append.

```cpp
#include <vortex/render/first_person/perspective.h>

bool draw(vortex::perspective::Frame& frame,
          const vortex::perspective::Catalog& images,
          const vortex::perspective::Batch& fixed,
          const vortex::perspective::Batch& moving) {
    using namespace vortex::perspective;
    const Camera view({0,0,32}, 0, -.2, 960, 540, 480);
    std::vector<Hit> hits;
    trace(fixed, images, view.ray({480.5,270.5}), hits);
    std::stable_sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) {
        return a.orderDepth < b.orderDepth;
    });
    const auto tag = hits.empty() ? 0u : fixed[hits.front().index].tag;
    return frame.render(view, images, fixed, moving, {tag,0});
}
```

Yaw and pitch use radians. The focal length and canvas size use the same pixel units. Screen Y grows down. Camera rays have forward projection one. Hit depth matches projected Z. Near clipping starts at 0.025 world units. Trace appends results in submission order. To pick the nearest instance across batches, retain each batch identity and stable-sort by `orderDepth` first. Both renderers clip before perspective division, use perspective-correct attributes and test per-pixel depth. Sampling and hit rejection share the binary opacity policy. Exact silhouette ties and texel boundaries can differ between CPU double precision and GPU float raster rules.

When parallel sprites share a plane, call `ParallelLayers::assign(batch, first, normal)` on their contiguous suffix after orienting them. Supply the horizontal unit normal to the sprite planes. Caller-owned scratch is reused. Within a group at the same projected distance, the earlier instance wins. A bounded reverse-depth bias of 2⁻¹⁸ per layer (up to 255) separates coincident raster samples. Adjacent projected surfaces closer than the bias can trade priority. Alpha, projection, stored positions and geometric hit distances stay unchanged. Ray queries use the same order key. Keep the instance revision current when layers change.

Reuse one Frame per simultaneous render. It owns color, reciprocal depth and triangle scratch. Supply a persistent `first_person::RenderWorkers` for independent row ranges. Calls finish before returning. Do not mutate borrowed inputs or concurrently submit to the same worker pool. Check the return value for invalid dimensions or projection, and use positive integral dimensions up to 16384.

## GPU

Include `vortex/gpu/perspective.h` and link `Vortex::GPU`. A `gpu::Perspective` belongs to one device thread. Keep the SDL GPU device alive for its entire lifetime. Each render takes separate serials for catalog, static geometry and moving geometry. Change the corresponding serial whenever data changes. Keep serials stable for camera and tint changes. The device caches uploads and draws six vertices per instance, with a reverse depth attachment. The returned RGBA target is borrowed. Release external SDL texture wrappers before resizing or destroying it. Submission is asynchronous. A false result exposes an SDL diagnostic. No picking readback is necessary. Shader creation uses the existing Metal and HLSL build paths. Only Metal has been exercised in the local VE-019 run.

## ARCH-022 execution extension

`vortex/world/trial.h` defines a process-local exchange for optional sessions. The default `LevelSource::prepare` returns an empty executable path. A supporting provider validates *all* changes against fresh, read-only media before returning its trusted executable path. It may translate source material slots to native slots. Exceptions reject the request. Rebuild source bindings and hosts together because the virtual interface changed.

The host owns a unique session directory. Write `input` using `Trial::write` before launch. The child constructs `TrialSession` with that directory. A VortexTrial1 header holds the quoted UTF-8 media path, zero-based level and change count. Each record contains kind, snapshot index, slot and four finite doubles in the classic locale. Read rejects trailing tokens, malformed values, invalid kinds and counts over one million. Coordinates and angles follow the source's native world units and handedness. A session is transient and carries no resource payloads.

| Change | Index and slot | Values |
| --- | --- | --- |
| start | Entity and optional launch override | X, Y, heading in radians |
| entity | Entity | X, Y, heading in radians |
| endpoint | Boundary, 0 for A or 1 for B | X, Y |
| surface | Boundary or cell and material ordinal | First value selects cell addressing when nonzero |
| cell | Cell and channel | Channel value |
| door | Dynamic and 0 for drive, 1 for phase only | Fraction, lock flag, phase enum |
| floor, ceiling, parameter | Reserved for provider support | Reject unsupported requests |

The child checks `running` on its main loop, pumps events while the host's pause flag exists, rebases its clock on resume and exits on stop. Record readiness only after successful presentation. A capture flag requests a single frame. Preferences and saves belong to the temporary session. The host owns cleanup and child lifetime. Game-specific behavior, state construction and admissible edits remain with providers.

## Ownership and checks

ARCH-013 and ARCH-014 review verdict **COMPLIANT**. Core owns intersections and decomposition. CPU owns projection, coverage, sampling and workers. GPU owns commands and storage. World supplies source and session contracts. Consumers build semantic surfaces and run native logic. No engine dependency on an editing UI, game loader or document format was added. Keep first-person compatibility tests alongside `vortex_perspective` for clipping, holes, masks, trace, serial/parallel results and session round trips. Downstream tests exercise the installed package, presentation, native session lifetimes and unsupported edits.

## Directed liquid and persistent overlays

The public entry points are `vortex/effects/impact_response.h` and
`vortex/render/first_person/decals/perspective_paint.h`. Effects owns simulation
and accumulation. CPU and GPU Perspective consume the same world quads, UVs,
catalog words and illumination. A host owns collision queries, event timing,
materials, wall identities and any short sprite sequence. These are optional
extensions inside the existing modules under ARCH-013 and ARCH-022. Neither
a document format nor a gameplay policy is part of the interface.

```cpp
namespace fx = vortex::effects;
auto response = fx::directedSplash(0.25, 0, 8);
fx::Limits limits{384, 360, true, 8192};
limits.paint.tileWorld = 24;
fx::System liquid(limits);
fx::Spray event{{10,20,24}, {1,0,.16}, .42, .09, 1, 19};
fx::emitSpray(liquid, event, response.contact);
// Only when the host reaches its separate release event
response.burst(liquid, {10,20,24}, {1,0}, 0, 27);
```

The factory returns editable value data. Supply a positive finite length scale,
first material index and nonempty contiguous variant count. Scale distances,
speed, gravity, jitter and mark sizes together. Set the paint cell size to
96 times the same scale. The host chooses strength and radiality in [0,1],
a positive count gain (capped at 3), materials and seed. The burst axis
points from the observer to the event. Fallback angles are radians.
`emitSpray` returns the requested and admitted counts. `burst` returns the
number admitted. `emitImpact` and `SplashProfile::hit` retain the historical
damage adapter for source compatibility.

For a continuous source, keep one `EmissionClock` per emitter. Call
`clock.emit(pool, pattern, particlesPerSecond, seconds)` once per fixed tick.
The rate replaces the burst count. The clock retains only the fractional
remainder and seed sequence. Capacity rejects whole particles immediately.
Pause by skipping calls. Reset the clock and clear the pool on restart.
Use `ParticleScene::emissionBatch` for direct access to a scene's emitter.
A disabled scene drops its marks and particles and retains the visual bank.

`System::step` and `ParticleScene::step` take a `ContactProfile` for the
whole pool. The default removes on first contact. Choose `rest` for a
stationary fragment until expiry, or `bounce` to reflect normal velocity,
retain a fraction of tangential velocity and sweep the residual time.
Each sweep tests a chord. Use smaller ticks for strongly curved trajectories.
A saturated contact budget discards residual travel and ages the full tick.
Rest is in world coordinates. Only marks track moving surfaces. Disable
paint for sparks or override the mark shape for a specific material.

An optional distinct secondary pool admits the configured burst along the
contact normal under its own capacity. No recursive step occurs. Advance
that pool on its own clock. Borrow it for the call only, inside its own
emission batch if it belongs to a scene. Collision callbacks must leave
both pools untouched. See `tests/vortex/particle_profiles.cpp` for examples.

Run update at a fixed interval. Return the actual impact normal for incidence.
On a rotating wall also return a stable attachment ID, restPoint in length
units, and restNormal in that local frame. Zero retains the world basis for
translation-only clients. Resolve surfaces after movement and emission,
including frames with no simulation ticks. The resolver supplies the world
pose of each tile centre. Extrapolate past finite edges before cropping.
Assign distinct surface IDs to unrelated surfaces and stacked heights.

After populating a Catalog, call PaintAtlas::reset with its maximum tile count
and an owned copy of the material vector. Advance the normal image revision
at setup. Each reserved tile needs 4 KiB in the catalog. Keep one atlas per
catalog, prepare on the simulation owner thread, then publish to the renderer
once per frame. Finish readers before changing data again. Reset using a
freshly populated catalog when replacing materials. The live mark count must
fit the reservation. Invalid capacities throw. Append after opaque receivers
and masked geometry. A stable PaintClip tests texels for irregular boundaries.
A live PaintCrop intersects the visible rectangle with the tile UV domain.
For example a sliding panel can hide a section without stretching the image
or changing a single texel. Both callbacks borrow their context during append.

The renderer culls back faces and offscreen tiles before conversion. Coverage
times material opacity supplies straight alpha. The eight-step ramp matches
the raycast material. CPU and GPU shade RGB before compositing. A zero alpha
sample still discards. Accepted samples depth-write. This path is intended
for thin overlays on an already drawn receiver. It does not sort transparent
volumes. Ray queries still treat nonzero coverage as a hit. Unreserved
catalogs keep the original binary policy and GPU pipeline. Only changed
ranges are transferred on sequential revisions. A missed revision, failed
upload or image replacement forces a complete refresh on the next draw.

See the installed room example, `gore_v8_regressions.cpp` for scaled trajectories,
texel equivalence, local axes, live cropping and resource reuse, and
`perspective.cpp` in the tests for coverage and the common triangle edge.

## Precision and candidate selection

Set `perspective::Catalog::fixedTexel12` to round fractional texel coordinates to 12 bits before repeat-nearest selection. This applies to CPU rendering, picking and the GPU fragment pass. A rounded endpoint wraps to zero. The default retains continuous coordinates. Recompile consumers and libraries together after changing SDK headers. This convention stabilizes exact texel boundaries across processors. Edge coverage and interpolation at grazing angles can still differ.

Large projected triangles use conservative row bounds on the CPU. The final barycentric and depth tests are unchanged. `first_person::GridVisibility` in `raycast/grid_visibility.h` enumerates conservative candidates for rectangular cells from a single eye. Emit the blocking surfaces from the visited side. The predicate must allow every boundary with any opening. Do not reuse the candidate set for displaced origins or indirect visibility. The CPU test compares candidates with independent rays. For a discrete projection, `raycast/stepped_grid.h` offers a caller-bounded, truncating fixed-point traversal and wrapped column intervals. Choose the grid rules at the call site.

For finite segment tests in a grid, `vortex/effects/grid_ray.h` offers `effects::GridCast`. It accepts a synchronous lookup of open vertical ranges. Submit actor cylinders and the desired masks to resolve the nearest hit, with solid contact winning ties. Coordinates use positive Z up. State and query lifetimes are independent of any render batches. See `tests/vortex/grid_ray.cpp` for a standalone example.
