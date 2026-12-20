# Spatial lighting

Vortex Core owns source data, clocks and transforms in `vortex/core/graphics/light.h`. Render owns visibility, coefficients and publication in `vortex/render/lighting.h`. Both work without SDL. The Perspective CPU and GPU backends consume the same published map. There is no dependency on a tool, level format, asset pack or gameplay policy.

## Minimal external consumer

Install the SDK, use `find_package(Vortex CONFIG REQUIRED COMPONENTS Core CPU)` and link `Vortex::CPU`. Rebuild all providers and hosts against the same headers and libraries. The source interface gained an optional virtual capability so mixing old provider binaries with these headers is unsafe. See [the standalone exposure client](../examples/inspect/exposure.cpp), [differential tests](../tests/vortex/lighting.cpp) and [Perspective](perspective.md).

```cpp
#include <vortex/render/lighting.h>
#include <vortex/render/first_person/render_workers.h>

struct LitView {
    vortex::first_person::RenderWorkers workers;
    vortex::lighting::Field field;
    vortex::lighting::Settings settings;
    std::vector<vortex::lighting::Light> lamps;

    void prepare(const vortex::perspective::Batch& world,
                 const vortex::perspective::Batch& moving,
                 const vortex::perspective::Catalog& atlas,
                 const std::vector<vortex::lighting::Surface>& byTag,
                 std::uint64_t fixedRevision, std::uint64_t sceneRevision,
                 double elapsed) {
        settings.fixedRevision = fixedRevision;
        field.update(world, moving, atlas, byTag, sceneRevision, lamps,
                     elapsed, settings, &workers);
    }

    vortex::perspective::Tint tint() const {
        vortex::perspective::Tint t{};
        t.lighting = &field.map();
        return t;
    }
};
```

Give each source a unique nonzero ID. Reserve bit 63 for generated material emitters. Set position, radius and color, then call prepare before drawing. Pass the tint to `perspective::Frame::render` or `gpu::Perspective::render` with the exact same fixed and moving batch order. Pass an empty tint for the traditional path. The field owns the map. Finish reading before the next update. Keep a field per independently changing scene, serialize update and draw, and serialize other work on the same worker pool. No scene pointers are retained by a completed update. Reset or destroy the GPU perspective when replacing the whole owning session.

## Space and time

World space is right-handed with Z up. Yaw and pitch are radians. The direction is (cos yaw cos pitch, sin yaw cos pitch, sin pitch). Geometry separates emitter dimensions, beam aperture, reach and energy. For distance d inside radius R the base gain is (1 − d/R) raised to falloff times global attenuation. The cutoff is hard at R. Omni uses this radial response. Directional uses positive cosine times a mixture of broad and powered lobes. Cone and beam use an elliptical tangent-space aperture, inner fraction and smooth transition. Beam adds a powered central lobe. Rectangle uses a closest-point approximation on its local emitting rectangle. Shadow softness uses four deterministic offset rays. These are surface lights without volumetric scattering or indirect bounces.

A light starts at birth in seconds. Zero lifetime means indefinite. Delay, duration, frequency, phase in cycles and repetition map absolute time to normalized track time. Empty tracks multiply by one. The four tracks modulate intensity, R, G and B independently. Interpolation options are hold, linear, smoothstep and cubic Hermite with slopes per normalized cycle. A seeded integer hash of the time bin provides optional deterministic variation. Evaluate once per emitter per update. The caller supplies the clock and can synchronize multiple lights. Evaluate the current local-to-world transform before updating for moving sources. The host chooses how to bind stable references and how to interpret triggers.

Colors and gains use display-referred RGB in [0,1] to preserve classic texture contrast. Start from the level ambient or an optional surface override and combine self light and each incident contribution per channel with `base + (1 - base) * clamp(gain,0,1)`. The result is bounded, deterministic in ID order and does not brighten a fully lit channel. Apply the result once to visible RGB, after alpha rejection and before editor highlighting. Emission creates a separate source at each prepared emitting quad. Self light only affects the emitting material. A receive-disabled material stays at its original brightness. Ambient white gives the unattenuated appearance. For full darkness set ambient and self light to zero. This artistic model is not radiometric. It does not remap palettes.

## Occlusion and invalidation

Use finite CCW quads with the visible winding of each face. Submit both windings for a double-sided surface. The shared triangle intersection tests XYZ, ignores back faces and endpoints and interpolates actual face UVs. The same catalog as visible rendering supplies repeated RGBA including masks. A successful Perspective trace also returns the original sampled material in `Hit::rgba`, without illumination or selection tint. Clear texels pass light, opaque texels multiply the running transmission by the material's RGB filter (black by default). Transparent layers compose in sequence. Single quad diagonal hits are applied once. Cast-disabled surfaces do not block. Camera-facing objects receive a center sample and do not cast view-dependent shadows. Openings, steps, caps, partial walls and moving leaves only occlude where the submitted geometry exists.

Increment scene revision on any change to positions, winding, moving leaves, masks, atlas or per-tag policy. Increment fixed revision if the static subset, its tags, policies or mask data changed. Omit the fixed revision if the caller cannot make this guarantee. The split median trees can then retain the entire static index across moving updates. The per-emitter cache associates a receiver geometry fingerprint with relevant blocker geometry, opacity pattern, mask UVs and filter. RGB-only texture changes leave visibility reusable. Moving a source re-evaluates its affected patches. Moving geometry also triggers conservative candidate tests. A receiver can cover a larger area than the directly visible shadow. Energy, time tracks and level ambient never require new occlusion calculations on a settled map. Spacing, falloff and spread currently invalidate spatial coefficients.

The synchronous update groups probe rows over RenderWorkers, then combines affected receivers. It never schedules asynchronous publication. With a nonzero work allowance, omitted patches are reconsidered from current inputs next call. Old results cannot arrive after a newer edit. A patch is indivisible, so the first patch can exceed the allowance. Pending mode marks incomplete receivers orange. Other diagnostics expose incident color, isolation and visibility weighted by spatial gain. Statistics count scheduled samples including area taps, cache reuse, fresh patches, remaining patches, coefficient/map bytes and published byte ranges. They do not measure actual triangle hits, heap overhead, driver allocation or presentation.

Probes use the requested world spacing with at most 1025 samples on either quad axis. Use tiled receivers for very large surfaces. Thin patterns below the spacing may alias or blur. Compare against direct `transmission` queries and choose denser spacing when needed. Storage is proportional to the affected receiver patches for each emitter. The default 128 MiB limit applies separately to coefficient storage and the packed map. Dead entries are retired on rebuild. A request over budget throws, invalidates the partial calculation and permits retry with a different spacing or budget. No persistent light cache or offline bake step is required.

The packed map holds a two-word offset and extent per face followed by RGBA gain words. The CPU and the GPU fragment shader bilinearly sample the map in receiver coordinates independent of UV repetition. A second resident storage buffer receives dirty ranges. Topology changes that repack the map, skipped revisions and buffer growth use full uploads. The GPU rasterizes the scene. The Metal and HLSL paths share the projection pass and the existing SDL shader generation machinery. Readback is only used by capture tests.

## Legacy and indexed integration

The ordinary ray and regional renderers retain `SceneLighting`, `CellLight` and `IndexedLightField`. To feed an intensity-only client call `Field::slice` after update with the matching atlas, a Z plane, sample pitch in world units, unit conversion and optional Y reflection. Bind the resulting owned byte grid to `View::lightField` or adapt it to the host's supported shade selectors. The planar snapshot uses the current sources and 3D blockers, global ambient and luma coefficients 0.2126, 0.7152 and 0.0722. It omits surface-specific response and vertical variation at the destination. The grid outside the computed extent uses ambient. A slice larger than 16,777,216 cells is rejected. Never apply both a converted exposure and the full RGB map to the same scene. Composite HUD and presentation overlays afterward.

`world::LevelSource::lighting()` describes the implementation and optional native conversion. Pitch zero advertises no conversion. Display units are native renderer units per provider unit. The optional selector channel identifies a native grid field. A trial may carry an `Exposure1` trailer containing width, height, pitch, XY origin, outside byte and row-major bytes. Absence preserves original behavior. An adapter that cannot consume it must decline that mode. New providers can adopt the public API without engine changes.

Build with `VORTEX_BUILD_RENDER_BENCHMARK=ON` to run `vortex_lighting_benchmark`. Timing covers preparation only. Report cold separately from 101 steady updates per case. Use `ctest -R vortex_lighting` for the portable reference comparison and failure recovery.

### Dynamic receivers and visibility reuse

A caller that retains the immutable batch can supply Settings::fixedRevision and advance the scene revision for new moving batches. Field compares the ordered mask identities of moving occluders. Each identity includes orientation, transmission and, for cutouts, texture coverage and UVs. Moving billboards receive light at their centre and contribute no mask.

For each changed mask, the field accumulates a conservative box covering both its previous and current bounds. An unchanged light outside this box with a matching receiver and completed sample array can reuse the contribution without another blocker traversal or sort. A new light, moved light, new face, pending work, changed sampling or a new static batch takes the normal dependency path. A changed order can enlarge the box. It cannot narrow the affected set. This optimization does not change atlas sampling, visibility tests, probe spacing or shading.

The differential test in tests/vortex/lighting.cpp compares moving receivers, door panels, changed transmission, changed light positions and fixed revision changes against independent full field construction. No consumer must enable a new mode.
