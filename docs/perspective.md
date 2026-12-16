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
