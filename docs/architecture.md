# Architecture and ownership

Vortex provides portable Core primitives, CPU and optional GPU rendering, audio mixing and SDL backends for input, audio output and framebuffer presentation. The application owns game rules, original asset interpretation, window and main loop.

From a source checkout, [check local instruction links](../tools/check_instruction_links.py) with `python3 tools/check_instruction_links.py .` and any other project roots under review. This checks local files and headings. Determine architectural compliance by following production calls under ARCH-013.

The [installed C++17 room](../examples/room/main.cpp) exercises linked openings, occupied grid cells, actor poses, lights, projectiles, HUD and audio. The [ARCH-021 matrix](arch-021.md) traces public systems to production calls and distinguishes current tests from [ARCH-020](arch-020.md). Run `python3 tools/check_room.py` for the portable suite, add `--sdl` for synthetic devices or use `--metal --frames /tmp/vortex-room` on macOS for device readback and the first-person sequence.

The [ARCH-022 review](arch-022.md) traces world queries, rendering, material publication, PCM and platform services to their production clients. The optional level catalog uses Core values and normal host libraries. Native runtime storage remains authoritative.

The [portable walking and scene guide](arch-023-56.md) covers body profiles, door poses, contact identity, immutable plane views and per-view device ownership.

## Libraries

| Target | Main entry points | Requires SDL3? |
|:--|:--|:--|
| `Vortex::Core` | Header-only math, geometry, simulation, timing and graphics mechanisms | No |
| `Vortex::PresentationSDL` | Draw a CPU framebuffer into an application-owned SDL renderer | Yes, optional |
| `Vortex::CPU` | `vortex::first_person::render`, `visitWallColumns`; lower-level raycasting, plane, wall and sprite APIs | No |
| `Vortex::GPU` | `vortex::gpu::Device`, SDL GPU command recording and presentation | Yes, optional |
| `Vortex::Audio` | `vortex::audio::Mixer` and optional [FmSynth](audio.md#optional-fm-synthesis) | No |
| `Vortex::AudioSDL` | `vortex::audio::Player` | Yes; also links `Vortex::Audio` |
| `Vortex::InputSDL` | `vortex::input::SDLInput` | Yes |

Core is an interface target. The compiled libraries are static targets and publish their headers from `include/vortex/`. The SDL3 backends use the SDL3 package, and the audio backend also links the mixer.

### Simulation and indexed presentation

Core executes [opening groups](../include/vortex/core/geometry/opening_groups.h) and publishes [moving collision geometry](../include/vortex/core/geometry/opening_geometry.h). Games provide link data, travel conventions and access policy. [Grid contact](../include/vortex/core/geometry/grid_contact.h) and [region navigation](../include/vortex/world/navigation.h) own ordered geometric queries. [Projectile motion](../include/vortex/effects/projectile_motion.h) advances directed integer flights or stable slots with continuous ray contacts. Input priorities and impact outcomes come from the caller.

[Frame sequences](../include/vortex/core/frame_sequence.h) execute native phase transitions, elapsed-time playback and ordered timed tracks. [Spatial lighting](../include/vortex/core/graphics/indexed_light_grid.h) applies bounded emitters to a pitched index plane or queries a sector's first contributing emitter. Tables, colors, thresholds and resulting game events belong to the caller. The portable [simulation tests](../tests/vortex/simulation_mechanisms.cpp) exercise these APIs without either game or SDL.

## Stepped views, frame layers and event state

[SteppedColumn](../include/vortex/render/first_person/raycast/stepped_column.h) advances
a discrete grid ray and clips four bands per cell. Supply a distance metric and
signed height numerators, then convert the visible bands to material spans.
[ColumnBillboards](../include/vortex/render/first_person/sprites/column_billboard.h)
clips masked images against the resulting openings. Both paths use the same
column-major RGBA data from `appendTextureColumns`. A `SpanBatch` can go to
`RenderWorkers::composeVerticalSpans` or [ColumnTarget](../include/vortex/gpu/column_target.h).
The latter owns the offscreen target, material upload and readback. The caller
keeps the device alive until the target is destroyed.

For perspective scenes, [GridOrder](../include/vortex/render/first_person/raycast/grid_order.h)
keeps a deterministic submission order within a caller-selected block.
`PaintAtlas::appendWindows` emits multiple crops of the same simulation layers
in one revision. Supply each crop in normalized tile coordinates and retain
the same stain identity while changing the visible region.

[FrameLayers](../include/vortex/platform/frame_layers.h) wraps a borrowed GPU
color texture and an owned alpha overlay. Drop the wrappers before replacing the
producer texture or releasing its renderer. Use `OutputExtent` to replay the
draw queue on a GPU resize. Callbacks may run twice and must leave game state
unchanged. The host presents the final frame.

[EventState](../include/vortex/input/event_state.h) records routed SDL events
at the simulation cursor. It complements window focus and capture in `SDLInput`.
Device polling is explicit because it can observe later events in the same
batch. The host chooses the active device and bindings.

The independent C++17 clients in [stepped_column.cpp](../tests/vortex/stepped_column.cpp),
[column_target.cpp](../tests/vortex/column_target.cpp) and
[event_state.cpp](../tests/vortex/event_state.cpp) exercise these paths with
synthetic inputs. They link against CPU, GPU with optional PresentationSDL,
and InputSDL respectively. Define `TEST_FRAME_LAYERS` with SDL 3.4 or newer
to include the shared-renderer test.

## Rendering data flow

```text
Application
  camera, dimensions, projection
  wall segments and material identifiers
  textures, floor/ceiling materials and sprite instances
             |
             v
  PreparedRayScene (+ optional StaticRayGrid)
             |
             v
  first_person::render(View, SceneStyle, framebuffer, buffers)
             |
     rays -> walls -> planes -> ordered sprite layers
             |
       optional FisheyeEffect (color only)
             |
             v
     CPU framebuffer (0xRRGGBBFF)
             |
             v
  Application presents the pixels to the screen
```

`View` holds camera and projection values and a reference to the prepared scene. `SceneStyle` provides borrowed material and sprite data plus optional callbacks. The application owns the output pixels and `RenderBuffers`, and may reuse the buffers across frames.

The renderer prepares or consumes geometry; it does **not** read map files, select animations, implement collisions or control SDL windows. The caller resolves game-specific wall textures through a `WallMaterial` callback. Optional `Timing` callbacks report the named renderer stages to a caller-provided profiler.

## Audio data flow

```text
Application decodes/creates mono floating-point PCM samples
             |
             v
       vector<audio::Sample>
             |
        +----+----+
        |         |
        v         v
  audio::Mixer   audio::Player (SDL3)
  render()       open(), play(), pause(), ...
        |         |
        v         v
  caller-owned   SDL3 audio stream/device
  PCM buffer
```

The same sample model and `PlayOptions` are used by both routes. Decoding an original game's sound format and deciding *when* to play a sound remain outside Vortex. The mixer has no dependency on SDL3. The SDL3 player owns a mixer and handles audio output.

## State, validity and lifetime

- **Prepared surfaces:** `prepareRaySurface()` takes an origin, endpoints and material metadata. Prepare surfaces again when the relevant geometry, camera origin or surface state changes. `PreparedRayScene::dynamicSurfaces` are already filtered by the caller.
- **Spatial index:** `StaticRayGrid` indexes wall segments in their enumeration order. That order must match `PreparedRayScene::walls`. Rebuild the index when static geometry changes; the grid is optional and small scenes can use the ordinary scan.
- **Borrowed rendering resources:** `View::scene`, `SceneStyle::planes`, sprite banks, sprite instance arrays, optional fisheye and callback contexts must remain valid during rendering. `WallSample::texture` must refer to valid data if non-null.
- **Buffers:** The pixel vector and `RenderBuffers` are provided by the application. Reusing the scratch buffers avoids treating them as transient scene assets. Depth/coverage arrays are expressed in framebuffer coordinates.
- **Audio sample storage:** `Mixer::setSamples()` replaces the bank, clears voices and resets statistics. Keep `Mixer` calls coordinated with whatever thread produces or consumes PCM; the base mixer API does not declare its own synchronization.
- **SDL3 audio:** `Player` documents that lifecycle/control calls are serialized by the caller; SDL synchronizes its producer callback with control calls while the stream is open.
- **SDL3 input:** `SDLInput` borrows one window and owns its relative capture. Use it on the SDL main thread and destroy it before destroying the window. The application polls SDL events and forwards them even when a modal UI owns presses, so releases and focus changes still reach input. After dispatch, the application supplies the desired capture state and reads input on ready frames. The supplied scancodes select which held keys to suppress across capture transitions. The host maps input to actions and determines when to invalidate a context.

## What remains in the host game

| Host application responsibility | Vortex responsibility |
|:--|:--|
| Read and interpret original game resources | Render textures and geometry already supplied |
| World updates, movement policy, door access and enemy decisions | Sweep, slide, query contacts and search positioned links |
| HUD layout, inventory, menu actions, cinematic sequences and presentation timing | Compose images and scene layers, upload and scale framebuffer textures |
| Decode compressed or proprietary sound data | Mix decoded PCM and optionally send it to SDL3 |
| Game event and sound-trigger logic | Voice playback and looping operations |
| Event polling, dispatch, modal ownership and game bindings | Focus, relative mouse capture and keyboard and mouse state for the supplied window |

Vortex originated in [Extremis RE](https://github.com/xXNukem/Extremis-RE), but the public libraries do not require that game's assets or application code. Their current use case is a raycasting-based first-person game; there is no claim of a general-purpose polygonal 3D renderer, scripting system or physics engine.

## Multicore renderer ownership

`first_person::RenderWorkers` is an optional, persistent worker pool inside `Vortex::CPU`. It reuses threads across frames and executes suitable render phases on disjoint color/depth regions. Small or order-sensitive tasks can remain on the caller, and the render call joins its work before returning. Ordered layers and observing callbacks preserve the caller-visible synchronization contract. No gameplay logic or SDL window ownership enters the CPU renderer. See [rendering](rendering.md).

For the extracted device backend and host ownership contract, see [SDL3 input](input.md).

The optional [GPU wall pass](gpu-walls.md) consumes projected ray hits from CPU and records instanced rasterization into a host-owned render pass.

The [GPU plane pass](gpu-planes.md) records floor and ceiling together after walls in the same render pass. Materials select rectangles in a caller-owned resident atlas.

CPU and GPU sprite passes share the public [sprite sampling helpers](../include/vortex/render/first_person/sprites/sprite_sampling.h). Use `coverageEdge` on both projected edges, then pass each covered pixel and the unclipped axis to `sourceTexel`. The `vortex_sprite_sampling` test covers fractional positions, clipping and scaling.

[GPU sprite rendering](gpu-sprites.md) follows the wall and plane draws. The host supplies all mutually occluding billboards in composition order, sharing the existing camera, projection, color and D32 attachments.

[GPU materials](gpu-materials.md) supplies a resident atlas shared by the wall and plane passes. The sprite pass owns the atlas with its transparency mask.

GPU particles reuse the ordered sprite batch. The GPU module owns persistent paint storage and decal composition. The effects module owns simulation, contacts, surface attachment and accumulated source texels. See [GPU surface effects](gpu-effects.md).

[GPU postprocessing](gpu-fisheye.md) follows all world layers, including particles. Postprocess selects the world color target and composites into the caller's output on the same command buffer. The caller retains the depth attachment and the subsequent HUD pass.

The optional GPU target also supports mixed SDL presentation and embedding consumer shaders for both source-tree and installed-package users. See [GPU foundation](gpu-foundation.md#mixed-sdl-presentation-and-consumer-shaders).

## Consumer compatibility (ARCH-001)

The installed package exports Core, CPU (including Effects), GPU, Audio, AudioSDL, PresentationSDL and InputSDL independently according to the build options. GPU uses the public CPU projection and sampling interfaces. RenderWorkers owns the persistent CPU pool. Neither the portable mixer nor CPU rendering links the SDL device backends. Effects receive collision and moving-surface queries from the host. Proprietary format decoding, movement decisions, lighting policy and scene lifetime belong to each game. Core owns reusable movement and contact mechanisms.

Wrath of Earth uses ordered grid traversal, prepared spans and pixel-center sampling at physical resolution. Extremis uses the first-person scene and material APIs. Changes to a shared capability belong in its owning module and should be exercised through both consumers. The optional CPU benchmark configures SceneStyle by field name so adding a defaulted member cannot redirect an existing argument.

On macOS, Debug and Release at 655b300 with the local sprite sampling changes each passed all 16 engine tests. The Release Metal demo passed its wall, plane, sprite, material, effect and fisheye verifiers. These use the tolerances of each verifier. Extremis 297c948 passed 44 tests in each configuration against separate installations of the local engine. Its level 23 arrival readbacks matched the bundled 5ec4fe7 build byte for byte within each backend. Reproduce with VORTEX_ENABLE_GPU=ON, install the engine, configure Extremis with EXTREMIS_USE_INSTALLED_VORTEX=ON and point CMAKE_PREFIX_PATH at that installation.

### ARCH-005 integration

Installed CPU and Audio components can be requested without finding SDL, even from a full build. GPU brings CPU and SDL; AudioSDL brings Audio and SDL; InputSDL brings SDL. Omitting COMPONENTS imports all installed libraries.

Core segment.h provides interpolation, nearest fraction and nearest point for camera clearance, collision queries and moving endpoints. texture.h provides bounds-checked RGB image placement. Render supplies rgbaPixel and distanceShade to flat and textured wall consumers. Original indexed shade tables and animation sequences remain in the games.

AudioSDL OutputStream accepts a mono float producer. It owns SDL initialization, callback blocks, device gain and pause. Player uses this same output with the portable mixer. Cinematic consumers synchronize their cue batches with the stream and retain control over voice order and clipping.

Core also exposes sweepCircleSegment for first circle contact against a resolved segment. Extremis supplies each current door face alongside static walls and configures skin and contact budgets. Core resolves overlap and sliding. The vortex_core_geometry test covers contact time and normal, segment projection and RGB placement.

### ARCH-007 implementation

Use Core raySegmentDistance for a bounded inclusive contact, and intersectPreparedRay for render hits with positive depth. In Render, composeHorizontalSpan advances HorizontalUV modulo 2^32 and writes covered pixels into a caller-owned row. Separate workers may compose disjoint rows. GPU prepared spans use the same UV type. WallAttenuation defaults to ambient 0.2 and half-distance 700. For capped sprites, pass the view's spriteReferenceHeight to the sprite Projection on GPU; CPU scene composition does this internally.

World decal data lives in effects/decal.h. Scene rendering includes this data contract independently of the effect simulator. particle_visuals remains the adapter that builds renderable sprite instances. AudioSDL OutputStream::openQueue opens paused, enqueue copies mono floats, replace clears and queues under one lock, and resume reports device errors. Both output modes share device ownership and cleanup.

Tabulated grid rendering uses `tableColumns`, `projectGridColumns` and `visitProjectedCells`. The cell visitor selects contacts and materials. `renderGridPlanes` traverses row pairs with the supplied distance table and emits phased intervals or composes an indexed CPU target. The target and worker contexts are borrowed through return. Retain a `GridPlaneScratch` per renderer. See [tabulated projection](../include/vortex/render/first_person/raycast/tabulated_projection.h) and [grid planes](../include/vortex/render/first_person/planes/grid_planes.h).

For 64-square index planes, pass the logical viewport, scale, fixed camera basis, primary depth and placements to `prepareIndexedBillboards`, then use `prepareIndexedSpriteSpans`. Physical coverage is half-open. Translations remain alive through span preparation. CPU uses `composeIndexedSpriteColumns`. GPU can bind the spans to a palette block. For a column-major face with two sliding halves, pass source-space displacement and the center-column coverage convention to `appendSplitIndexedColumn64`. It appends to the same ordered span storage. See [indexed billboards](../include/vortex/render/first_person/sprites/indexed_billboards.h).

`PreparedSpanScene` consumes a logical catalog of indexed tiles and contiguous sample blocks. `replaceMaterials` copies source data and rebuilds residency after palette, translation or image edits. Between `beginFrame` and `submit`, fill horizontal rows and append vertical spans in per-column draw order. Join row writers before submission. The renderer owns the device resources and borrows the device and destination. Destroy it before the device. For grayscale index spans, `submitIndexed` resolves a borrowed palette into the destination and retains its own intermediate target until resize or destruction. The [GPU residency tests](../tests/vortex/scene_residency.cpp) check its full output across resubmission and resize. See [prepared span scene](../include/vortex/gpu/prepared_span_scene.h).

Standalone public-API fixtures in `tests/vortex/grid_planes.cpp` and `sprite_sampling.cpp` cover fixed crossings, native and physical phase, masks and primary-depth ties. `scene_residency.cpp` feeds the prepared grid and billboard output to a GPU scene and checks CPU composition and Metal readback against literal pixel values. The test also replaces the catalog, attempts an invalid replacement and retries a corrected frame. `copy_pass.cpp` exercises cancellation after a failed transfer.

The optional GPU SceneRenderer accepts a prepared first-person view and ordered sprite layers. A bank size change, replacement or explicit version invalidation refreshes its atlas. Materials and semantic layer selection belong to the caller. Prepared-span consumers can use SpanBatch and IndexedMaterial with the individual passes. PresentationSDL draws packed CPU frames independently of GPU. Core provides header-only geometry, framebuffer operations and rational ticks. Positioned-link navigation accepts ordered accessible edges and a branch-specific arrival position.

GPU material replacement publishes a fully initialized candidate. SceneRenderer keys sprite residency by the set of versioned banks and traverses layers in caller order. Missing plane tiles use the corresponding packed background color, with the centre row of an odd viewport assigned to the ceiling. Core supports clipped indexed-to-indexed blits with a truncated 16.16 sampling step. PresentationSDL can optionally preserve blend mode and restore a snapshot on a replacement renderer.

See the [ARCH-013 production ownership record](arch-013-ownership.md) for indexed composition, HUD mapping, device state and documented compatibility exceptions.

For flat first-person previews on an SDL renderer, include `vortex/platform/sdl_flat_view.h` and link CPU and PresentationSDL. The optional helper composes a split background and projected columns under SDL's inclusive line rules. The ordinary CPU wall raster keeps its half-open pixel-centre coverage.

Core indexed blits support horizontal source-column compression. Set a positive forward column scale to map each source column to a truncated floating-point destination offset. Writes are ordered and keyed samples preserve earlier pixels. Destination clipping preserves the original phase. Omitting the scale keeps inverse sampling.

Core's `restoreOutsideRect` restores packed pixels outside a clipped, half-open rectangle from a background with its own row pitch. Use `blitNearest` for a shifted RGBA region. Callers own the images and select the regions.

GPU code records a single-color render pass with `recordRenderPass`. Its callback runs only after a successful begin and the helper closes the pass. The command-buffer owner handles failure according to whether it has acquired a swapchain texture. Callers that need to propagate a postprocessing error use `tryComposite`.

GPU uploads, device copies and readbacks use `recordCopyPass` on a borrowed command buffer. The callback receives a valid copy pass and the helper ends it before returning. Command-buffer owners retain responsibility for cancellation, fences and publishing resource revisions after success. Core's `rotateTexelLine` cyclically shifts a strided line by one texel and can move independent index and color planes together.
