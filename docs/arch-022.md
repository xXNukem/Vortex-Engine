# ARCH-022 · Level inspection and shared execution

16 December 2026. Self-review under [VORTEX-ARCH-001](architecture-contract.md#arch-013--mandatory-ownership-review-before-and-after-implementation), [ARCH-020](arch-020.md), [ARCH-021](arch-021.md) and [CPP-QUALITY-001](cpp17.md). The owner map and dependency direction are unchanged. This record extends the earlier matrices.

## A public read contract

A host publishes a catalog through [LevelSource](../include/vortex/world/level.h) in `Vortex::Core`. Call [inspect](../include/vortex/world/level_validation.h) with a zero-based ordinal. The provider owns its file access and caches. Read serially on its owner thread. A successful result owns every array and string. It survives another read, source destruction and release of the original media. Concurrent readers can share a const result. On failure retain the previous snapshot. Validation runs before return and checks storage, products, transforms, channels, poses, elevations, links, material and image references, masks and progress. Native parsers remain responsible for their own input bounds and legal game states.

- Each `Id` indexes the named array in one snapshot. `none` denotes an absent binding. An ordinal or offset carries no identity across replacement. Properties are ordered name/value pairs of signed 64-bit integers, doubles or strings. Repeated names keep their order and native meaning.
- XY uses double world coordinates. Heading is in radians from +X towards +Y. Optional vertical ranges carry absolute world Z. A missing range leaves height unspecified. The host can declare scale and native axis conventions in properties.
- Grids are row-major with a world origin, positive square spacing and byte channels. Shapes use +Y down. Face order is north, west, south, east and diagonal. Secondary strips use the four cardinal slots. A grid may supply explicit segments instead of expanding implicit faces. `visitBoundaries` emits effective edges in source order without merging coincident directed faces. A cell index accompanies generated edges. Only explicit edges have persistent array indices within the result. The visitor borrows each edge through the call.
- Regions own local vertex arrays in world coordinates and ordered polygon index lists. Region and polygon routes reuse `navigation::PositionedLink`. Destinations index peer regions or polygons of the same region respectively. Entry and exit are world points. A directed boundary can reference a region and an adjacent region. Portal metadata describes connectivity. Motion, access and clearance can still prevent passage.
- Materials bind optional decoded images. RGB storage is row-major with an optional byte mask where zero is clear. A material may share another image. Entities carry a pose and optional region and material. Dynamic entries can refer to an explicit boundary or entity, carry normalized progress and describe native phases in properties. These are authored or initial states. Reading the catalog never advances the simulation.
- Keep the existing native sector, grid and surface representations for simulation, indexing, rendering and saves. No catalog creation, texture expansion or generic property lookup runs per frame. Read one level at a time to bound peak allocations. The client example computes a diagnostic FNV-1a digest of decoded pixels and masks. It does not serialize the world.

### Extending a host

The [independent example](../examples/inspect) has no native dependencies. Install the SDK following [integration](integration.md) and run from the engine root.

```sh
cmake -S examples/inspect -B build/inspect -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$prefix"
cmake --build build/inspect
ctest --test-dir build/inspect --output-on-failure
build/inspect/independent_inspector synthetic all
```

A [provider](../include/vortex/world/provider.h) defines `std::unique_ptr<vortex::world::LevelSource> open(const std::filesystem::path&)` in a namespace matching its target name. Borrow the path only for the call. Return an owned source or throw. Link each adapter with its own native reader. Client code includes public headers and a generated table of factory addresses. There is no global registry, runtime plug-in loader or private game include.

```cmake
find_package(Vortex CONFIG REQUIRED COMPONENTS Core)
vortex_add_level_provider(local_source source.cpp native_reader)
vortex_add_level_provider(other_source other.cpp other_reader)
vortex_add_level_inspector(level_catalog local_source other_source)
```

The same function accepts imported static targets with transitive dependencies supplied by the host. Build the client once and run `level_catalog local_source path all` or `level_catalog other_source path 0`. A single provider also accepts just the path and ordinal. Unknown providers, unreadable sources, invalid ordinals or broken references fail the operation. [The client](../cmake/inspect_level.cpp) is identical for all providers. A different UI may call the public factories directly. The host owns discovery, resource authorization and its UI.

## Ownership review

I, W and Z refer to In Extremis, Wrath of Earth and Zero Tolerance. Each row tracks the relevant production path. Earlier [ARCH-021](arch-021.md) entries continue to cover the unchanged mechanisms in I and W. The checks below concern the reference inputs and paths named.

| Finding and verdict | Public executor and actual adoption | Work removed or retained, with checks |
|---|---|---|
| World access · COMPLIANT | Core World `inspect`, `validate`, `visitBoundaries`. I `tools/level_source.cpp`, W `src/integration/level_source.cpp`, Z `src/world/level_source.cpp` | Replaces per-game knowledge in the client. The adapters reuse game_lab, LevelAssets and Floor/Art. Grid sequences, polygon links and native placement decisions stay local. `vortex_world_queries`, external synthetic read, each host's world and catalog cases. |
| Planar geometry and viewpoint · COMPLIANT | I `camera_start.cpp` uses `interiorViewpoint` and `longestSightline`. Z `Geometry` and its door publication use `visitCellBoundary`, `containsCellSample` and Core contact helpers. | Removed the interior search and heading loops, repeated edge emission and sample tests. I supplies order, portals, clearance and headings. Z owns type codes, ties selected by its grid and the Q8 transform. W uses native tabulated face order. `room_grid`, `vortex_world_queries`, frame comparisons, motion and travel. |
| Visibility and projection · COMPLIANT | I prepared RayWorld and overlay pipeline. W `LevelRenderer` uses IndexedGridFrame, LevelPanels and IndexedGridScene. Z `Art`, `Scene` and `Passages` use projected segments, paired strips, wall profiles and masked openings via RenderWorkers or the GPU scene. | Removed the need for a private renderer patch set. Depth, clipping, paired sampling, inverse masks, sprite sampling, atlas layout and lifetime belong to Render and GPU. Z selects source tables, clock, poses and palette. Regional bands retain their own vertical projection. `room_grid`, mask, sprite, residency, vertical-region, installed Metal and replay cases. |
| Animated materials · COMPLIANT | W `LevelRenderer::State::materials` calls `IndexedPatches::update`. W presentation and provider share `panel_slot`. I texture banks and Z wall cycles already use revisioned material publication. | Removed ordered copy, cache comparison and single-slot selection from W. A new base clears the cache. Immutable source rectangles, overlapping ordered destinations, no-op detection and retry after rejected publication are covered by `vortex_indexed_patches`, `room_grid`, CPU and Metal reference tests. Native digit and frame selection remain host decisions. |
| Entities, collision and motion · COMPLIANT | I sector and polygon navigation, openings and contacts. W ActorGrid, PlayerMotion, IndexedOpening and tabulated panels. Z Geometry, player and elevator call Core segments, cell samples, sliding openings and timeline primitives. | Retain access rules, damage, object state machines, lift dispatch, trajectory tables and interaction order. A route or portal is never treated as authority to move. `room_navigation`, `room_regions`, host door, motion, campaign, stair and lift checks. |
| PCM and synthesis · COMPLIANT | W `GameAudio::produce` uses `BlockStream` with Mixer. Z music and effects use `renderTimed`, `Opn2` and `Sn76489Noise`. I keeps ChannelPair and Mixer. AudioSDL owns the device. | Removed fixed-buffer rotation, gain/quantization traversal and repeated sample clock loops. W decides speech completion, slot reuse and cues. Z decodes the score and chooses registers. `vortex_block_stream`, OPN2 and noise tests, `room_audio`, original audio and music tests. |
| Presentation, menus and cinematics · COMPLIANT | W author art calls PresentationSDL `surfaceTexture` and `generatedTexture`. I original fonts, credits, movies and menus use GlyphTextures, GlyphRun, TextCanvas, clipping and overlay APIs. Z UI and cinematics use Core drawing and the SDL frame target. | Removed W surface scaling, pixel traversal and texture management. Renderer-local resources die before their renderer. Custom letter forms, ECG strokes, HUD art, palette selection and cutscene timelines are host content. `room_devices`, presentation, intro, startup, HUD, menu and cinematic cases. |
| Input, timing and parallelism · COMPLIANT | SDLInput and Core clocks feed I player and startup, W play input and sessions, Z app session and replay. RenderWorkers coordinates CPU jobs. GPU command submission and resident buffers stay in the backend. | Host retains focus policy, bindings, event responses and present timing. No provider enters a worker callback. `room_input`, `room_timing`, input and serial/parallel render tests. |
| Resource ownership and SDK · COMPLIANT | One canonical manifest, normal source builds for W and optionally I, installed targets for I, Z and the external reader. Z `tools/build.py` installs the shared checkout. | Removed private clone and patch application from Z. Existing archived patches are outside the build and package inputs. Game readers own byte order, bank selection, file paths and proprietary encoding. Installed client tests, source hashes and deliberately mismatched SDK rejection. |
| Native write-back and live editing · INSUFFICIENT EVIDENCE | Read contract only | A future authoring client needs stable native edit identities, format-specific validation, transaction and save support, then round-trip tests. This review covers no mutation of original media. |

These extensions use existing owners. No structural decision or change to the normative contract is needed. Hardware validation and historical fidelity are separate from this ownership review.

## Validation record

The working tree began at `ff82b85eeefd87801625bf3c86aae8f30bf57dd7` with local regional rendering work. Its initial manifest hash was `a6fad8c393498a5110328832539b0e3a5764004f6b260af2b58b4ea3f8be69c5`. The initial Z package used a separate patched checkout based on `96736e3` with manifest `e6fb72359c547816af2dbea7cc26413e8fc9d89468a15ebae9a56c9f487cae7d`. The I submodule at `814797f` and historical W declaration at `96736e3` predate these capabilities. Both remain unchanged. I and W baseline measurements used the pre-intervention canonical sources. Z used its existing package.

The final SDK fingerprint is `18888b9f7e178f81e7c01d24fedf8684a1db2c108eccea16459569ac464e624e`. All 229 manifest entries matched the checkout. CPU and Metal, the W source build, the installed clients, the portable build and the sanitizer build used this identity. The installed contract is the same normative file. A final Git revision is pending. An older HEAD alone cannot reproduce these local sources.

### Real catalog coverage

One external CMake client imported the three host provider archives and the synthetic provider with their transitive libraries. It compiled the installed inspector with the generated factory table. No editor or game headers were on its include path. Each real catalog returned every ordinal with valid references and nonempty images, geometry and entities. The CPU and GPU build reports matched, including image digests. This is a read test independent of the renderer. The host CTest entries pin the following first-level results for the tested media.

| Host | Levels | First level | Effective directed faces | Entities | Dynamic entries | Images | Texels |
|---|---:|---|---:|---:|---:|---:|---:|
| I | 30 | Zone 1, 15 regions, 302 vertices, 52 polygons, 100 routes | 295 | 37 | 15 | 120 | 447430 |
| W | 12 | Level 0, 128 × 128, 10 channels | 17833 | 1109 | 297 | 1388 | 5648513 |
| Z | 41 | Docking Bay 1, 32 × 32, 3 channels | 1290 | 169 | 106 | 18 | 122880 |
| Independent | 1 | Tidal station, one polygon | 1 | 1 | 1 | 1 | 2 |

The client checks the initial decoded world. It cannot certify unobserved script branches, future animation frames, native save equivalence or all historical behaviors. The CPU and Metal replay in Z reached tick 28527 on floor 40 with identical trace `13716274526530555429`. The separate floor is included in the catalog. There was no new comparison to original hardware.

### Tests and measurement

macOS 26.6.2 arm64, Apple M5, Apple Clang 21, C++17, SDL 3.4.22 and Metal. All counts are top-level CTest cases in isolated builds, with each host's reference data available.

| Project | Initial CPU | Initial GPU | Final CPU | Final GPU | ASan + UBSan CPU |
|---|---:|---:|---:|---:|---:|
| Engine | 48 | 53 | 54 | 59 | 54 |
| In Extremis | 76 | 79 | 79 | 83 | 80 |
| Wrath of Earth | 84 | 104 | 86 | 106 | 86 |
| Zero Tolerance | 29 | 31 | 31 | 33 | 31 |
| Editor compatibility | 7 | 9 | 7 | 9 | 7 |

The final rows passed. The independent single-provider and combined clients added two and five checks respectively in each Release configuration. A separate SDK without SDL, GPU or FM passed 45 engine and two inspector checks. The installed room with Metal and SDL passed 18 tests. A deliberately wrong SDK fingerprint was rejected. Static analysis used the repository clang-tidy configuration on affected translation units. W CPU-only tests and the upstream FM sources still emit unused-parameter warnings in a clean warning-enabled build.

The native W fullscreen switch failed while the session was locked, including a recheck of the old binary. With an active desktop the isolated switch and the complete 106-case suite passed. The first unoptimized sanitizer travel run exceeded 180 seconds. The final CPU sanitizer run used debug symbols, `-O1`, both sanitizers, frame pointers and no recovery. Nested external clients need the same sanitizer link flags as the instrumented archives. The full engine suite was repeated with these flags after an initial link failure. Windows, Linux, D3D12, Vulkan, GPU sanitizers and a separate independent architecture reviewer were unavailable for this run.

Each timing is the median of eight alternating paired Release runs, in milliseconds. Use the same input and backend before and after each change. These measurements do not establish a general speedup.

| Workload | CPU before | CPU after | Metal before | Metal after |
|---|---:|---:|---:|---:|
| Engine dense, 1280 × 720, four workers | 0.4436 | 0.4386 | — | — |
| I arrival, zone 23, 384 × 150 world, 1920 × 1200 output | 0.3634 | 0.3522 | 0.7016 | 0.7035 |
| W scene and HUD, 1712 × 960 | 2.3432 | 2.3458 | 0.9468 | 0.9465 |
| Z Reactor 2, 300 frames | 0.1969 | 0.1989 | 0.4866 | 0.4858 |

Use `vortex_render_benchmark time 90 dense 4` and the non-warmup median of total time. I uses the arrival benchmark with planes and fisheye, 60 frames and the median queue time excluding present. Metal submission varied with the window system. W uses `video_benchmark` with `--no-present`, including scene and HUD. Z uses the executable's frame timer with capture and muted audio. These timers cover different work. Per-backend before/after BMPs matched byte for byte in the three measured scenes. I's RGB cross-backend comparison also matched all 2304000 pixels. Measurements of the smallest engine scene varied by about 0.0014 ms. No consistent large slowdown was observed.

## External hosts and source presentation

The [level contract](../include/vortex/world/level.h) also serves separately built tools. A provider can implement `title(ordinal)` to enumerate levels without decoding each snapshot. Its descriptor identifies whether the original location is a directory or a file. The default title is a one-based level number. New attributes are appended with defaults. Rebuild consumers when the snapshot layout changes.

- `Presentation` declares native wall height, axis direction, initial entity, eye fraction, horizontal field of view in radians, plane repeat in world units and an optional backdrop material. A nonzero panorama period advances the left column with heading and phase. A full backdrop covers both halves. Use a valid rectangular crop and provide enough margin for the period.
- A material can declare a billboard role, pixel anchor and visible horizontal fraction for padded wall images. Aliases share decoded storage by image ordinal. Entities preserve absolute Z, heading, height and flips. A zero height delegates sizing to the consumer.
- Directed boundaries distinguish an opening from its current obstruction. A dynamic element can drive a primary boundary and further `fragments`, or reference an entity. Progress is descriptive. All state transitions stay with the owner of the simulation.
- `Grid::secondaryHeights` describes an absolute decorative interval independent of the primary cell shape. `visitSecondaryFaces` emits each exposed cardinal side with material and cell ordinal. Bit positions in `secondaryMask` follow `CellSide`. The exterior lies on the left in native coordinates. Reverse the facing when reflecting the coordinate space.
- Use `validate` before transferring image storage. A host retaining immutable metadata separately can call `validateLayout` with the original image count and validate the relocated resources through its own catalog.

### Binding a provider

Implement `open(const std::filesystem::path&)` in a namespace matching the target name. Link the provider against the public SDK and declare its static dependencies in link order. The [synthetic example](../examples/inspect/CMakeLists.txt) exercises the same path.

```cmake
vortex_add_level_provider(example_source source.cpp native_reader)
vortex_export_level_provider(example_source "Example" FILE native_reader Vortex::Core)
```

Include the generated `example_source-Release.cmake` in a trusted host build using the same installed package. The descriptor names local archives and appends the imported target to `VORTEX_LEVEL_PROVIDERS`. Run `vortex_bind_level_providers(host ${VORTEX_LEVEL_PROVIDERS})` and include `providers.h` from that target. The generated registry supplies a key, factory, display name and path type. The descriptors compare the source fingerprint when published by this SDK. Match target ABI, architecture, toolchain and configuration separately. Resource locations remain runtime inputs. No archive or original resource is embedded in the engine package.

ARCH-013 and ARCH-014 review for these additions is **COMPLIANT**. Core owns the portable declarations and validation. Providers own native I/O, interpretation and simulation policy. The host owns mutable representations, UI and persistence. Portable rendering stays with CPU and GPU. `vortex_world_queries` exercises grid exposure and invalid references. The example and external hosts test registration, independent lifetime and source substitution.

## Optional typed motion

A dynamic record can describe a [door](mechanisms.md) with its own closed
frame, travel, grouping and optional material frames. The original boundary,
fragment, entity and property links remain available independently. Validation
checks the snapshot progress against the mechanism and checks material
references. The independent provider in `examples/inspect` exercises both
record forms. The host chooses how to edit, store or run a snapshot.

## Optional native execution

The [level session contract](perspective.md#arch-022-execution-extension) lets a source validate and bind temporary, source-indexed changes. Capture and playback use the consumer executable. An unsupported provider can keep the default empty response. Rebuild providers and hosts against the same installed headers.

## Optional light profile and trial exposure

A source may describe its original lighting, grid selector channel and native intensity conversion with `LevelSource::lighting()`. The default has no native conversion. Hosts must check compatibility before requesting `Trial::exposure`. [The lighting guide](lighting.md) documents the units, optional trailer, limitations and independent client. A provider interprets its own original data. Source and consumer must be rebuilt together for the expanded C++ interface.

For the current package and binding procedure, use the [ARCH-023 identity contract](arch-023-final.md). The fingerprints and revision status recorded above describe the original validation run.
