# Spatial lighting

Vortex Core owns source data, clocks and transforms in `vortex/core/graphics/light.h`. Render owns visibility, coefficients and publication in `vortex/render/lighting.h`. Both work without SDL. The Perspective CPU and GPU backends consume the same published map. There is no dependency on a tool, level format, asset pack or gameplay policy.

## Segment bounds on Windows

For a visibility segment use component-wise minima and maxima of its two endpoints. The interpolation probe includes the existing endpoint tolerance. A zero-length extent is valid. An underestimated bound discards occluders before the intersection test.

Point queries stop traversing both static and moving obstacles once all three transmission channels reach exactly zero. Further multiplicative attenuation cannot change this result. A partially transmissive or masked surface still permits the next intersection. Field updates and dependency collection always visit the complete set of candidates.

With MSVC 19.52 x64 at /O2 the inlined expansion of a one-point box could read a stack slot before its first store. In the [ray lighting test](../tests/vortex/ray_lighting.cpp), direct sampling and sprite gain both traced (2,4,1) to (6,4,1). The latter obtained an upper Y below 4 and missed the post. Explicit endpoints give both queries the same bounds. The regression checks open and closed doors across 336 samples, including point, sprite, vertical and geometry queries with serial and parallel preparation. Sampling, attenuation, publication and the public interface are unchanged.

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

With a stable layout, a lower bound from the emitter aperture to each receiver rejects unreachable patches before allocating coefficients. Compact layouts retain their original receiver set. The field gathers front-facing blockers in source range once per emitter, sorts them in face order and intersects that list with each receiver path. The probe segment box skips disjoint triangles after checking the interpolation guard. The guard can still cover a wider area than the centre ray.

If only shadow geometry changes in a settled incremental layout, unmoved sources in the affected region recheck their existing contribution keys in place. Receiver offsets, contribution order and unchanged sample arrays remain valid. Changed receiver geometry, changed source reach, pending work and work budgets keep their normal collection paths. The [ray tests](../tests/vortex/ray_lighting.cpp) compare moving cutouts with a fresh field while one source changes energy and a second orbits them. These are private changes to Render. The public contract and ABI remain unchanged.

The synchronous update groups probe rows over RenderWorkers, then combines affected receivers. It never schedules asynchronous publication. With a nonzero work allowance, omitted patches are reconsidered from current inputs next call. Old results cannot arrive after a newer edit. A patch is indivisible, so the first patch can exceed the allowance. Pending mode marks incomplete receivers orange. Other diagnostics expose incident color, isolation and visibility weighted by spatial gain. Statistics count scheduled samples including area taps, cache reuse, fresh patches, remaining patches, coefficient/map bytes and published byte ranges. They do not measure actual triangle hits, heap overhead, driver allocation or presentation.

Probes use the requested world spacing with at most 1025 samples on either quad axis. Use tiled receivers for very large surfaces. Thin patterns below the spacing may alias or blur. Compare against direct `transmission` queries and choose denser spacing when needed. Storage is proportional to the affected receiver patches for each emitter. The default 128 MiB limit applies separately to coefficient storage and the packed map. Dead entries are retired on rebuild. A request over budget throws, invalidates the partial calculation and permits retry with a different spacing or budget. No persistent light cache or offline bake step is required.

The packed map holds a two-word offset and extent per face followed by RGBA gain words. The CPU and the GPU fragment shader bilinearly sample the map in receiver coordinates independent of UV repetition. A second resident storage buffer receives dirty ranges. Topology changes that repack the map, skipped revisions and buffer growth use full uploads. The GPU rasterizes the scene. The Metal and HLSL paths share the projection pass and the existing SDL shader generation machinery. Readback is only used by capture tests.

## Full-height ray scenes

Use [RayLighting](../include/vortex/render/first_person/ray_lighting.h) with opaque segments and a single floor and ceiling. This option uses the same `lighting::Field`, `Light` and `Map` as Perspective. Rebuild consumers against ABI 4. In particular, `View`, sprite, projection and GPU pass layouts have changed. The default `View::radiance` is null.

```cpp
// Construct once for the lifetime of the static world, in its own units.
vortex::first_person::RayLighting lights(view.scene, view.wallHeight, tileSize, spacing);

// Update after preparing the view and before dispatching either renderer.
lights.update(view.scene, sources, seconds, workers);
view.radiance = &lights;
```

The [adapter](../src/vortex/render/first_person/ray_lighting.cpp) builds two opposite receivers per segment and tiles the XY bounds of the static geometry. Z runs from zero to wall height. The atlas has floor and ceiling pairs first, then fixed wall pairs, optional fixed occluders, moving wall pairs and optional shadow-only sprite quads. The winning `RayHit::surfaceIndex` and fractional segment position select the receiver in indexed and linear ray queries. Maintain fixed order and coordinates. Reconstruct the adapter on replacement of the static world. Moving segments follow the current prepared endpoints. A change to either endpoint invalidates affected dependencies even when the light list is unchanged. Set the optional final argument of `update` only if geometry and evaluated energy of every source are unchanged, including animation and lifetime. Finish all reads before updating again.

`Settings::stableLayout` reserves probes on all receivers to keep incremental updates local without a diffuse environment. The grid is limited to 262144 tiles and the field cache has its own byte budget. Choose a tile pitch and spacing suitable for world scale. `Surface::guardXY` is for axis-aligned XY receivers crossed by opaque vertical segments. It rejects a sample when its bilinear footprint crosses the partition inside the tile. This conservative guard can darken a narrow border. Generic perspective materials keep the default disabled. Points use the field visibility trace directly.

The four-argument constructor uses the additive RGB response of `SpanLight`. For exposure and optional extra geometry, pass a fifth argument.

```cpp
vortex::first_person::RayLighting::Options options;
options.ambient = vortex::lighting::Color{.25f, .25f, .25f};
options.occluders.push_back({{3, 3.8}, {3, 4.2}});
vortex::first_person::RayLighting lit(view.scene, view.wallHeight, tileSize, spacing, options);
```

A supplied ambient colour selects the existing exposure curve, including when all three channels are zero. The field combines this incident floor and local contributions. Gain 128 reproduces the base channel and 64 halves it. Call `resolve` for the configured response. The static `apply` keeps additive semantics for raw RGB. Both renderers preserve self-lit instances. The shared [GPU response](../src/vortex/gpu/light_response.inc) is also used by the indexed overlay. No extra storage binding is needed for exposure.

Call `RayLighting::setAmbient(color)` between draws, after all readers finish. The adapter copies the RGB value and rejects nonfinite channels or values outside [0,1] with `std::invalid_argument`. A changed value takes effect on the next `update` even with `sourcesUnchanged` set. It preserves the response selected at construction, the map identity and cached visibility. Repeating the current value leaves a clean map untouched.

The stationary segments in `Options::occluders` are finite, nondegenerate segments spanning the full height. They cast from both sides without receiving, contributing to the XY bounds, changing ray hits or taking part in collision. Use `wall()` to resolve moving faces. The [regression](../tests/vortex/ray_lighting.cpp) checks the shadow on a leaf, wall, floor, ceiling and billboard, a partial opening and zero new rays for power or hue changes. Retain the same source ID and geometry at zero energy to preserve visibility coefficients.

### Sprite masks and lit receivers

The ray adapter accepts world-aligned shadow casters independently of the visible layers. Rebuild consumers with ABI 5. The public image, instance and render state layouts changed.

```cpp
vortex::first_person::SpriteLayer casters[] = {{&bank, &instances}};
lit.setCasters(casters, 1);
lit.setPlaneEmission(true, 180);
lit.update(view.scene, sources, seconds, workers);
view.radiance = &lit;
```

Call `setCasters` before updating changed layers. It copies poses and opacity, with no retained borrow. Call `setCasters(nullptr, 0)` to clear. Each instance contributes two crossed, two-sided finite planes using the image anchor, dimensions, flips and `shadowYaw` in world radians. Occlusion follows the source mask independently of view rotation. These planes approximate a solid silhouette. They do not participate in camera hits, collision or colour reception. Wall impacts are excluded. Submit solid layers only. A nonempty `Image::shadowMask` overrides the visual indices for shadows and must have the same size, with zero for holes. This permits an animated overlay on a fixed support. Use bank revision APIs when updating image contents. Attach the same `lit.atlas()` to visibility queries on `lit.field()`.

The adapter caches opacity by bank identity, image slot and revision. A pure colour change leaves the caster geometry intact. The XY footprint guard applies to untextured partitions. Masked faces use the actual segment intersection and texture coverage, including near a plane probe. Moving shadow-only faces retain the single-word layout when receiver order is stable. The field checks the old and new mask boxes separately up to 128 boxes and uses their conservative union beyond that limit. Rectangular source reach accounts for each world-axis projection of the aperture plus the radius. Energy, hue and ambient changes can reuse spatial coefficients.

Ordinary lit sprites sample the field at 6%, 50% and 94% of the source height with world Z clamped to the scene. `SpanLight` interpolates the two spans by texture row. Both backends use the same prepared gains. The GPU appends the extra four words only for lit data. Set `SpriteLayer::selfLit` or `sprites::Instance::selfLit` for an entirely emissive image. Use `Instance::emissionPeak` for a bright subset. `setPlaneEmission(ceiling, peak)` controls a plane independently. Zero disables the threshold. A channel at or above the threshold preserves the base texel. These controls describe material response only. Supply a separate `Light` for energy delivered to nearby receivers.

Surface marks use the winning wall face and UV or the world plane XY, including in the staged CPU pass. Cache straight ink for lit persistent paint. Apply the same receiver gain before premultiplication and compositing. Changes in illumination leave the stored paint untouched. GPU `SurfaceEffects` binds the resident map to the lit paint variant. Its two rows of per-column data hold depth and receiver coordinates respectively. The receiver offset stays equal to the original depth count even when the previous view was cached. `SceneRenderer::paintStats()` exposes upload counters. The [GPU residency regression](../tests/vortex/scene_residency.cpp) checks that a stationary view with changed ambient sends no ink, palette or column data. Unlit material paths retain their existing cache format and shader. Wall coverage, depth, paint order, lens distortion and overlays retain their existing owners. Masked layers, regional planes and custom wall bases or row callbacks are rejected with ray radiance. Keep the adapter attached only to the matching prepared view. GPU wall, plane and paint variants are created on demand. A new identity or skipped revision sends a full map. Consecutive revisions patch changed word ranges with the same [resident buffer](../src/vortex/gpu/resident_buffer.h) used for Perspective. Publication follows successful submission.

[Ray lighting tests](../tests/vortex/ray_lighting.cpp) cover a sliding opening, a diagonal cutting a tile, unchanged and removed sources, cold reconstruction, serial and worker identity, self-lit sprites, interpolated gains, masked movement and transparency, persistent paint exposure, coverage and depth. The [installed example](../examples/room/cases.cpp) also consumes the public API.

## Intensity-only clients

The ordinary ray and regional renderers retain `SceneLighting`, `CellLight` and `IndexedLightField`. To feed an intensity-only client call `Field::slice` after update with the matching atlas, a Z plane, sample pitch in world units, unit conversion and optional Y reflection. Bind the resulting owned byte grid to `View::lightField` or adapt it to the host's supported shade selectors. The planar snapshot uses the current sources and 3D blockers, global ambient and luma coefficients 0.2126, 0.7152 and 0.0722. It omits surface-specific response and vertical variation at the destination. The grid outside the computed extent uses ambient. A slice larger than 16,777,216 cells is rejected. Never apply both a converted exposure and the full RGB map to the same scene. Composite HUD and presentation overlays afterward.

`world::LevelSource::lighting()` describes the implementation and optional native conversion. Pitch zero advertises no conversion. Display units are native renderer units per provider unit. The optional selector channel identifies a native grid field. A trial may carry an `Exposure1` trailer containing width, height, pitch, XY origin, outside byte and row-major bytes. Absence preserves original behavior. An adapter that cannot consume it must decline that mode. New providers can adopt the public API without engine changes.

Build with `VORTEX_BUILD_RENDER_BENCHMARK=ON` to run `vortex_lighting_benchmark`. Timing covers preparation only. Report cold separately from 101 steady updates per case. Use `ctest -R vortex_lighting` for the portable reference comparison and failure recovery.

### Dynamic receivers and visibility reuse

A caller that retains the immutable batch can supply Settings::fixedRevision and advance the scene revision for new moving batches. Field compares the ordered mask identities of moving occluders. Each identity includes orientation, transmission and, for cutouts, texture coverage and UVs. The generic perspective billboard policy receives light at the centre and contributes no mask. The ray adapter can submit separate finite masked faces as described above.

For each changed mask, the field accumulates a conservative box covering both its previous and current bounds. An unchanged light outside this box with a matching receiver and completed sample array can reuse the contribution without another blocker traversal or sort. A new light, moved light, new face, pending work, changed sampling or a new static batch takes the normal dependency path. A changed order can enlarge the box. It cannot narrow the affected set. This optimization does not change atlas sampling, visibility tests, probe spacing or shading.

The differential test in tests/vortex/lighting.cpp compares moving receivers, door panels, changed transmission, changed light positions and fixed revision changes against independent full field construction. No consumer must enable a new mode.

### RGB on indexed receivers

`IndexedLighting::withRadiance` accepts a borrowed [IndexedRadiance](../include/vortex/core/graphics/indexed_radiance.h) callback for the prepared grid path. Rebuild consumers against matching headers and libraries because the prepared span layouts gained two 32-bit words. Unset callbacks and unmarked zero gains retain ordinary indexed color. Encoded zero in the optional exposure response represents darkness. Existing depth tables, remaps, color keys and priority selectors stay in their owners.

1. Update a `lighting::Field` with the current geometry, masks, lights and revisions. Use the same lease and invalidation rules as for Perspective. Validate the receiver-to-face mapping when binding geometry. `Map::radiance(face,u,v)` takes an existing face index and finite normalized coordinates in corner order, clamped to the face, and returns incident RGB packed as 0xRRGGBB. A one-probe receiver is constant.
2. Connect the host's material orientation and placement IDs through the callback. Cell coordinates are zero-based. Floor, ceiling and actor coordinates increase with grid X and Y. Wall and band IDs are grid faces and their normalized coordinates follow displayed material columns and rows. Panel IDs are placement ordinals. Actor selector overrides still select their authored shade table before incident light. Return zero for unbound or excluded receivers. The callback and context must be safe for parallel reads and remain valid until preparation and drawing finish. Never update or release the field during a draw.
3. Bind this lighting to the trace supplied to `IndexedGridFrame::prepare`. The default plane traversal samples both ends of each covered cell interval. Native pairs retain a common texture sample. Exposure can vary across the pair. Wall projection samples the upper and lower intervals separately and can split them again at intermediate anchors. Masked subintervals retain their position in the gradient. Billboards can supply three vertical samples at their world anchor. The legacy callback still supports a constant value. Hardware and software use the same integer interpolation, rounded after weighting in 256ths. The approximation is linear between endpoints. Use the full Perspective map for fragment-level sampling.
4. Compose via `IndexedGridFrame::render` or `gpu::IndexedGridScene::render`. The CPU looks up a shared 64 KiB table. The indexed GPU passes carry the translated index in R and gains in GBA of the intermediate target. Alpha 255 means ordinary unlit data, so blue gain saturates at 254 on both paths. Sky fallback bypasses gains. The indexed overlay resolve decodes the palette before combining each byte c with its gain g using `c + ((g * (255-c) * min(c+8,64) + 8192) >> 14)`. This private encoding requires the indexed resolve. Ordinary RGBA passes leave gains at zero. Subsequent overlays see the final world color.

Preparation remains synchronous. Handle update exceptions before drawing and rebuild invalid inputs before retrying. Check GPU submission results and keep device owners alive through final resource destruction. No second atlas or light-grid upload is needed for this path. See the [independent indexed client](../examples/room/indexed_scene.h), [CPU cases](../examples/room/cases.cpp), [Metal readback](../examples/room/metal.cpp) and [mask and interpolation checks](../tests/vortex/light_field.cpp). Run `ctest -R 'vortex_light_field|vortex_installed_room'` in the engine build.

### Local environments and transient lights

The original field already supports point, directional, rectangular, cone and beam sources, animation tracks, absolute birth and lifetime, material emission, visibility masks, fixed batches, worker queues and the indexed radiance callback. The following additions are optional. Rebuild clients against matching headers and libraries. Source defaults preserve the earlier paths. These additions change public structure layouts.

- A caller owns an [Environment](../include/vortex/render/lighting.h) and passes its address in `Settings::environment` during `Field::update`. The field snapshots cells and connections. Supply a positive width, height, pitch and rise. Cells are row major from the minimum XYZ origin. Ambient, reflectance, exposure, occlusion and bounce are in [0,1]. Disabled cells contribute zero. Advance the environment revision when changing cell contents. Use a separate scene revision for masks and geometry. Keep both inputs immutable during an update.
- [DiffuseGrid](../src/vortex/render/light_environment.h) exchanges energy with four neighbours. Three offset rays cross each edge and sample actual alpha and material transmission. Incidence biases diffuse sky by receiver normal. Accessibility attenuates only local ambient. A single reflected term uses neighbour sky and ambient, bounded by reflectance and the bounce coefficient. There is no recursive feedback or indirect energy from point lights. This is a local approximation. Narrow slits can fall between taps. Incidence supplies a directional bias without infinite shadow rays. Local emitters still cast shadows.
- The field retains graph links across updates. A cell revision refreshes affected neighbours. A moving mask marks a conservative region including both poses. A stable layout with an environment, unchanged isolation and synchronous work allows detached or changed light patches to be updated separately. Energy changes reuse geometry. The field still enumerates input lights, face flags and changed grid cells. A changed receiver layout or fixed revision may rebuild the index. Environment storage scales with the number of cells, in addition to the reported patch cache.
- `Field::sample(point, atlas)` returns normalized RGB for a point without a surface normal, including the environment and direct light. Use the same immutable atlas as the last successful update. Queries iterate shapes, reject distant ones and trace local candidates. Use this for selected anchors. For dense receivers use `Map::radiance`. `Field::slice` includes local fill in its intensity conversion. `Field::visible` now respects cast and transmission. Public segment queries exclude endpoints. Surface probes include a different blocker touching the target to prevent a closed leaf bleeding through interpolation.
- `Settings::indirectOnly` and `occlusionOnly` isolate environment terms. `Mode::Visibility` displays unweighted visibility gain. `Color::rgb()` saturates and packs RGB bytes. Single-writer updates must complete before concurrent read-only sampling. The atlas and samplers remain caller-owned.
- [Pulses](../include/vortex/core/graphics/light.h) owns a vector of finite-lived `Light` values. Submit a valid light with nonzero lifetime, resubmit its ID to replace it, cancel by ID or retire at the same absolute seconds used for update. Retire compares against `Light::expired`. Birth, decay, colour and repetition still use `Light::energy`. Change radius or position through replacement. Storage grows with concurrency and retains capacity on retirement. Operations are linear in the active set. Serialize mutations and finish reading `lights()` before mutating again. Keep long-lived mobile sources with the owning entities.

A small host can exercise these features with no resources beyond the library.

```cpp
using namespace vortex::lighting;
Environment room;
room.width = room.height = 1;
room.sky = {.12f, .18f, .24f};
room.cells.push_back({{}, white, 1, true});
Settings settings;
settings.ambient = {};
settings.environment = &room;
Light light;
light.id = 7;
light.position = {.3, .5, .5};
light.lifetime = light.animation.duration = .25;
light.animation.repeat = Repeat::Once;
light.animation.tracks[0].keys = {{0, 1}, {1, 0}};
Pulses pulses;
pulses.submit(light);
vortex::perspective::Catalog atlas;
Field field;
for (double seconds : {0., .125, .25}) {
    pulses.retire(seconds);
    field.update({}, {}, atlas, {}, 1, pulses.lights(), seconds, settings);
    const auto gain = field.sample({.5, .5, .5}, atlas).rgb();
    (void)gain;
}
```

### Indexed receiver extensions

An optional byte per source texel in `IndexedMaterial::emission` protects selected indices from lookup-table dimming when a lit receiver opts in. Keep mask storage valid as long as the borrowed image. Preserve raw colour keys. The resident material atlas uses its second channel for the emissive variant. The ordinary indexed resolve always reads the first channel. RGB gain is still combined once at palette resolution. Rebuild the atlas after changing a mask.

`IndexedRadiance::billboard` returns top, middle and bottom gains and an optional row-major emission mask at the actor position. The anchor stays stable with camera yaw. `emitting` gates self-emission by receiver. `subdivisions` requests up to 64 partitions per axis for planes with internal blockers, preserving native paired samples. Keep functions read-only through frame completion. The prepared CPU and GPU passes share span boundaries and preserve the emission marker when splitting clipped columns.

`IndexedPiece::gain` carries a per-piece response into the overlay cache key. Source indices select reflectance even when a shade table resolves to black. A zero gain takes the original path. This operation is applied during preparation of the overlay shared by CPU and GPU.

[Field tests](../tests/vortex/lighting.cpp) cover transmission, centred leaves, origin changes, pulsed and moving lights, reference rebuilds and timing. The [installed client](../examples/room/indexed_scene.h) exercises environment sampling, replacement of masked materials, unlit fallback and pulse expiry through both renderers. Run the tests above together with `vortex_lighting`. No application-specific assets are required.

## Continuity at shared edges

### Existing field and new reconstruction

`Field::update` still evaluates finite receivers, caches geometric contributions and replaces energy separately. `Map::radiance` and Perspective share the same bilinear lookup. Perspective projects normalized receiver coordinates independently of repeating UVs. Probe spacing is a world length. An aligned subdivision preserving that lattice samples the same function. Different sample phases can change interpolation error inside a patch. An arbitrarily coarse receiver cannot reconstruct an unresolved peak.

Previously adjacent faces could weight the local environment differently at the same world location. A second error appeared when an inward epsilon moved a grazing visibility ray to a different side of a corner. The environment now reconstructs each quadrant from the centre, two edge midpoints and a common corner. Bidirectional clear links share values. Partial transmission carries filtered energy through the existing transport step. A blocked link cannot import the unfiltered centre across it. At a corner the participating centres are selected from the incident topology, including inset and L-shaped obstructions. Dependency updates include the neighbouring stencil. The diffuse estimate remains one bounded transfer. It is not a multi-bounce solver.

`alignJoints` indexes coincident vertices with equal normals during fixed geometry preparation. Where both tangents have incident geometry on both sides, the ray endpoint keeps its normal offset but loses the conflicting tangential bias. Perimeters retain an inward offset. This targets aligned orthogonal meshes. An intervening leaf, one-sided material, cutout or genuine change in normal can produce different values at adjacent samples. Never merge unrelated surfaces by position alone. `Field::throughput(from,to,atlas)` returns the per-channel trace response. `visible` accepts any transmitted energy. Require white throughput when transporting an unfiltered attachment point.

### Indexed exposure response

Use matching headers and library binaries. Producers may set the trailing `IndexedRadiance::exposure` option. In this response choose a base translation that accounts for distance once and supply incident RGB including local ambience. Source indices, keying, palette animation and texture sampling remain independent. A black sample is meaningful. `IndexedRadiance::encode` adds the modulation marker. An ordinary zero word remains the legacy bypass. Pass raw RGB from callbacks, encode a standalone `IndexedPiece` explicitly and leave nonparticipants at zero.

```cpp
vortex::IndexedRadiance receiver{};
receiver.context = &field;
receiver.exposure = true;
receiver.read = [](const void* ctx, vortex::Receiver, int, int, unsigned, double u, double v) {
    // One bound face with matching corner order for this example.
    return static_cast<const vortex::lighting::Field*>(ctx)->map().radiance(0, u, v);
};
receiver.subdivisions = [](const void*, int, int) { return 4u; };
auto lighting = base.withRadiance(receiver);
```

`subdivisions` was already optional. Request the number of intervals along a cell for the grid to split modern horizontal spans at the next U or V boundary. The local parameter is computed in fixed point and capped at 64 subdivisions. Legacy paired rows keep native texel coverage. Endpoints sample the first and last covered positions. The indexed span linearly interpolates those gains with eight fractional bits. This is a linear approximation to a bilinear field along an oblique line. On a wall use the fractional ray hit independent of the integer texel column. Quarter-height breakpoints are active with exposure on tall primary walls. Projected panels carry horizontal hit fractions. Emission runs keep the source palette index at unit gain. Clip the runs before mask access and process transparent ceilings even over emissive floors. Set `selfLit` for an actor that retains its authored translation.

For one palette channel `c` and gain `g`, CPU lookup and GPU resolve use the rounded sum of two terms (each rounded separately).

```text
base = c * min(g,128) / 128
extra = max(0,g-128) * (255-c) * min(c+10,64) / 8192
```

Gain 128 reproduces the base. The upper range lifts detail with a bounded shoulder. Blue reserves 255 for the packed path. The curve operates on palette code values, without linear-light display calibration. `SpanLight::apply` uses an immutable 64 KiB table per response. `IndexedGridScene` forwards the frame mode through indexed resolution. The optional overlay flag selects the same arithmetic in the GPU resolve. Existing submit signatures and the default response remain available. No extra scene-sized texture or readback is required. New public members require rebuilding clients.

`Catalog::appendSelection` optionally masks RGB without changing opacity. Supply either a null pointer for all, an empty vector for black, or one selection byte per texel. It copies into the catalog immediately. Keep externally supplied alpha separate. A mismatched nonempty selection throws before publishing. See [provider exchange](lighting-profiles.md) for snapshot ownership.

All callbacks are borrowed through the synchronous prepare and draw. Use immutable, parallel-readable data, finish readers before mutating a field, and maintain atlas and revision validity with the scene owner. Scratch, worker scheduling and dirty upload ranges remain with their current owners. A higher split count costs extra endpoint lookups and spans, especially on long receding floors. Camera motion alone does not rebuild fixed visibility.

### Reproduction

Run `ctest -R 'vortex_(continuity|lighting|grid_planes|tabulated_walls|installed_room|installed_inspect)'`. [Continuity tests](../tests/vortex/continuous_lighting.cpp) compare aligned wall and plane subdivisions from one quad to 64 by 64 at pitch 0.25, off-phase seams, moving lights, shadow barriers, openings, animated emission and mask selection. Pass an output CSV path to `vortex_continuity` for motion tracks. A frontal wall with a 1×1 texture compares actual CPU Perspective pixels against indexed gain spans over the same field. One code of tolerance accounts for quantized endpoints and interpolation. Full renderer colors need not match when material and palette responses differ. The installed room exercises both CPU and accelerated exposure with no external assets.
