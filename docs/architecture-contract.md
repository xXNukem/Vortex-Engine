# Vortex Engine — Architecture Contract

**Decision:** VORTEX-ARCH-001
**Established:** 2026-11-23
**Status:** Normative baseline; changes require the owner's explicit authorization.

This document is the **one authoritative statement of Vortex's target architecture and design invariants**. `docs/architecture.md` documents the current implementation. If they seem inconsistent, report the discrepancy: do not silently redesign the implementation or rewrite this contract.

Read this contract in full before architecture-related implementation or review. Check the file length and read successive ranges through the last line if output is truncated. Apply the entry and closure checks in ARCH-013.

## Permanent objective

Vortex Engine will evolve from its current independent C++17 rendering/audio/input libraries into a **complete, native, modular, extensible, highly decoupled first-person game engine with its own first-party development tools**. A developer must eventually be able to build a simple FPS without writing a raycaster, reimplementing the engine, or learning the renderer's internals. Low-level access remains available for accurate recreations and specialized needs.

Vortex is not destined to remain just a low-level API. The present API is the foundation of the future engine, not its final scope. Do not change this objective on an agent's initiative. The first use case is faithful native modernization of older FPS games (initially In Extremis, subsequently Wrath of Earth and others), preserving the original rules, assets, characteristic rendering and timing while supporting modern hardware, screens and control options. Vortex adapts to each game, not vice versa.

## Non-negotiable boundaries

1. **One job per module.** Clear names, limited public interfaces, exact ownership of features and code. Avoid duplicated implementations, catch-all managers, pass-through helpers and gratuitous layers.
2. **Directed, acyclic dependencies.** Game/application code and first-party tools depend on Vortex. Vortex cannot depend on specific games, `game_lab`, proprietary archives, DOS timing quirks, game HUDs, enemy/door rules or an editor.
3. **Core stays portable.** General mathematical/graphical primitives, CPU rendering and basic mixing work without SDL3. Device/window implementations are optional backends.
4. **Two complementary access levels.** A concise, user-friendly high-level API should compose existing modules for common use cases. Low-level APIs must remain available for faithful ports, custom data and exact control. Never maintain a second duplicate raycaster for convenience.
5. **No mandatory game policy.** Do not force universal physics, collisions, AI, fixed time step, ECS, scripting, game loop, renderer backend or asset format. Common utilities may be offered, but original game rules remain in each game. A high-level runtime must be opt-in.
6. **Backward compatibility is required work.** Changes to Vortex must be validated against Extremis RE and other consumers, including visual output and input/gameplay behaviour where affected. Preserve current public APIs unless a justified, approved change requires otherwise.
7. **First-class developer usability.** Integrating a simple playable textured FPS must become drastically easier than implementing a raycaster. Installation alone does not prove usability. Build and maintain a small standalone, runnable example once an easy-use path exists.
8. **Tools are part of the end goal.** First-party editor, diagnostics, converters and authoring tools belong to separate applications that consume Vortex APIs/formats, never to the renderer's dependencies.
9. **No speculative restructuring.** Build the full engine incrementally, with one justified change at a time; a future goal does not authorize creating unused components today.

## Stable module ownership and target map

**Status is explicit:** existing components are not to be renamed or moved merely to match planned names. Planned modules are fixed *responsibility areas*, not implemented targets or permission to create directories prematurely.

| Area | State and location | Owns | Does NOT own |
| --- | --- | --- | --- |
| **Core** | Existing: `include/vortex/core/`, `Vortex::Core` | Math, geometry, colors, texture data types | SDL3, window, game rules |
| **Render** | Existing: `include/vortex/render/`, `src/vortex/render/`, `Vortex::CPU` | Raycasting, projection, prepared scene rendering, walls/planes/sprites, depth, decal composition, multicore workers | Loading specific game map files, simulating movement, window creation |
| **GPU rendering** | Optional `Vortex::GPU`, `include/vortex/gpu/` | Standard scene composition, individual GPU passes and resident render resources | Window ownership, game asset selection and gameplay pass triggers |
| **Effects** | Existing: `include/vortex/effects/`, part of `Vortex::CPU` | Particle simulation, impact queries and surface attachment | Gameplay triggers and asset selection |
| **Audio** | Existing: `include/vortex/audio/`, `src/vortex/audio/`, `Vortex::Audio`, `Vortex::AudioSDL` | Sample mixing and optional SDL output | Proprietary audio decoding, gameplay sound decisions |
| **Input** | Existing: `include/vortex/input/`, `src/vortex/input/`, `Vortex::InputSDL` | Device state, keyboard, mouse, focus, relative capture transitions | Game action policies, weapon cadence, player physics |
| **Scene** | Planned | User-friendly authored levels/scenes, conversion to low-level renderer's generic scene | Game-specific file formats and rules |
| **Resources** | Planned | Reusable asset representation, lifecycle and generic loaders | Proprietary game archives and original format quirks |
| **World** | Positioned-link search in `include/vortex/world/navigation.h` | Spatial queries and optional reusable collision operations | Mandatory universal physics or game-specific collision policy |
| **Platform** | Optional `Vortex::PresentationSDL`; additional lifecycle services planned | Generic lifecycle/presentation abstractions and optional platform backends | Raycasting and gameplay logic |
| **Runtime / high-level API** | Planned | Straightforward **opt-in** composition: window, scene, camera, input, update and rendering | Forcing all games to use one loop, AI or physics system |
| **Tools** | Planned | Vortex-native level/editor workflows, import/export, visualization and diagnostics | Required runtime dependencies of the engine |

Future additional renderers (for example polygonal 3D) are optional independent render paths sharing the appropriate primitives; they cannot silently replace or regress the existing CPU 2.5D renderer.

### Dependency direction

```text
Game / port / third-party project ------------------------------+
     |                                                          |
     +--> optional high-level Runtime / Scene / Resources / World|
     |                  |                                       |
     +------------------+--> Render / Audio / Input / Platform <-+
                                |
                         portable Core (as needed)

First-party Tools --> public Vortex interfaces / agreed formats
Game-specific loaders and mechanics --> game adapter --> Vortex
```

Sibling modules depend only on what they actually need; cycles and reverse dependencies from Vortex to any consuming game are forbidden. This diagram is a responsibility graph, not an implementation mandate.

## Code discoverability: where to make a change

| Task | First place to inspect |
| --- | --- |
| Top-level CPU scene drawing | `include/vortex/render/first_person/scene_renderer.h`, `src/vortex/render/first_person/scene_renderer.cpp` |
| Ray intersections / prepared surfaces | `include/vortex/render/first_person/raycast/`, `src/vortex/render/first_person/raycast/` |
| Walls, planes, sprites or fisheye | Matching directories under `include/vortex/render/first_person/` and `src/vortex/render/first_person/` |
| Multicore render orchestration | `include/vortex/render/first_person/render_workers.h`, `src/vortex/render/worker_pool.cpp` |
| PCM mixing and device playback | `include/vortex/audio/`, `src/vortex/audio/` |
| Keyboard/mouse capture | `include/vortex/input/sdl_input.h`, `src/vortex/input/sdl_input.cpp` |
| Build targets, installation and linking | `CMakeLists.txt`, `src/vortex/CMakeLists.txt`, `cmake/` |
| Independent verification | `tests/vortex/` |
| Original In Extremis mechanics, archives or GUI | **Extremis RE**, not Vortex |

On every public API addition, document **purpose, ownership of inputs/buffers, preconditions, lifetime/threading rules where relevant, and the associated test** in the header or its immediately linked documentation. On nontrivial changes, update the relevant row or module documentation so a new developer can locate the implementation. Don't create duplicate APIs or files for the same feature.

## High-level usability milestone

A developer unfamiliar with Extremis RE should be able to build and run a minimal Wolfenstein-style room (window, textured walls, floor/ceiling, camera, keyboard and mouse) using a tiny independent project and a documented public API. The developer must not need to prepare low-level rays, callbacks and framebuffer internals for the common path. The low-level interface remains supported for specialized consumers. Prove usability by a reproducible sample and integration tests, not by claims.

ARCH-020 exercises deterministic simulation and observation through the installed C++17 room. The interactive runtime and first-party editor retain their own acceptance milestones.

## Architecture change control

**Normal code changes:** read `AGENTS.md`, this contract and the actual implementation. Identify the *existing owning module*, change only the smallest necessary surface, add focused tests and protect existing consumers.

**Structural architecture changes:** changing the agreed owner of a mechanism, introducing or renaming modules, reversing/adding substantial dependencies, new mandatory frameworks, broad public API rewrites, replacing the renderer or game physics, or changing the declared mission require all of the following **before code changes**:

1. State the concrete, observed problem and why current module ownership cannot solve it.
2. Describe the exact proposed difference, affected modules/public APIs, risks, compatibility and tests.
3. Obtain **explicit approval from the project owner**. An assistant's earlier architecture sketch is not approval.
4. If approved, update this contract's decision history, the descriptive docs and affected tests in the same change set.

If a task can be fulfilled within the agreed boundaries, **do not propose a new architecture**. If it cannot, report the exception before proceeding. Keep changes incremental; don't opportunistically refactor working code.

## Decision history

- **VORTEX-ARCH-001 — 2026-11-23:** Fixed a single modular, extensible, decoupled architecture and a full-engine-plus-tools destination while preserving today's independent render/audio/input modules and the existing low-level API. **This decision changes no engine code or CMake targets.**

- **VORTEX-GPU-001 — Foundation.** The owner approved a sibling GPU library to provide hardware rasterization. The optional target depends on SDL3 and accepts application-owned windows. Its public surface, shader workflow and validation procedure are specified in [GPU foundation](gpu-foundation.md).
- **VORTEX-GPU-002 — Wall rendering.** The GPU wall pass consumes the CPU module's public projected-column visitor. The optional GPU target links CPU in this direction only. Hosts supply atlas regions, a resident atlas, and color/depth attachments. See [wall rendering and validation](gpu-walls.md).
- **VORTEX-GPU-003 — Floor and ceiling rendering.** The optional GPU module owns plane projection and atlas sampling in shaders. The caller supplies the existing generic camera/projection, material rectangles, repeat period and GPU-002 depth attachment. See [plane rendering](gpu-planes.md).
- **VORTEX-GPU-004 — Sprites and transparency.** The GPU sprite pass consumes the CPU sprite bank, projection and ordered instances, plus the original wall-column distances. It owns its resident masked atlas, reusable batch buffers and final D32 composition. See [sprite rendering](gpu-sprites.md).
- **VORTEX-GPU-005 — Materials and lighting.** The optional GPU module owns immutable base-color atlases for opaque surfaces. Material IDs select stable texel rectangles. Wall distance attenuation, unlit plane RGB and sprite index masks follow their respective CPU rules. See [materials and validation](gpu-materials.md).
- **VORTEX-GPU-006 — Particles and persistent surface effects.** The GPU module consumes public particle visuals and ordered decals from the effects module. It owns resident indexed paint, palette updates and the surface draw between base materials and sprites. See [effects and validation](gpu-effects.md).
- **VORTEX-GPU-007 — Fisheye and postprocessing.** The optional GPU module owns a reusable scene color target and a final color-only pass. Hosts render world layers before composition and can render overlays afterwards. See [fisheye and validation](gpu-fisheye.md).

- **Sprite sampling API.** Render owns the portable pixel-center coverage and texel selection functions shared by CPU, GPU and external callers. See [current architecture](architecture.md).

- **ARCH-020 — 2026-12-11.** The owner adopted system-level external use and production adoption as the acceptance criterion in ARCH-013. The full runtime and first-party editor remain independent milestones.

### ARCH-005 — Mechanisms, policies and adapters

Core owns value operations on points, segments and RGB images. Render owns ray intersections, projection, distance attenuation, rasterization, physical sampling, ordered spans and workers. AudioSDL owns the output device and synchronization of a borrowed PCM producer. These capabilities are available independently of a game scene.

The game decides which surfaces move, how phase advances, which contacts block passage, which animation frame or shade table applies, and when voices start or stop. Data adapters supply the endpoints, palette choices, draw order and PCM sources needed by the owning engine operation. Device capture and playback belong to their backends. Window ownership, logical resolution, time policy and event dispatch remain with the application.

A moving leaf can use Core segment interpolation and the existing dynamic ray surfaces. At ARCH-005, no common door state machine, dynamic colored-light system or universal animation clock had been established. A future implementation needs a concrete consumer and must preserve the low-level APIs.

### ARCH-007 — Prepared spans, contacts and device boundaries

Render composes prepared horizontal CPU spans with the same signed 16.16 coordinate contract used by GPU. The host chooses sampling phase, visibility, indexed materials and fallback imagery. Standard walls accept ambient fraction and half-intensity distance; capped sprites accept a logical reference height. Defaults preserve existing output.

Core owns inclusive finite ray/segment contact, including collinear overlap; Render owns forward-only prepared ray hits. AudioSDL owns both callback and queued mono PCM output. Applications own cues, rates and replacement policy. SDL input and audio backends require Vortex's explicit build option even when a parent project already uses SDL.

Render consumes world decal data; Effects supplies simulation and a sprite adapter. Both fit the CPU target without a link cycle or a required SDL backend. At ARCH-007 door state machines, advanced lighting, general animation and additional platform services were future work. ARCH-013 governs subsequent extensions.

### Scene and platform ownership (ARCH-009)

The standard GPU scene compositor owns render targets, depth, pass order, postprocessing and ordered sprite-bank residency. Individual passes remain public. Consumers select layer semantics and materials. Acquire in-place mutation through Bank::editImage before publishing a frame. Legacy direct image access requires advancing the version before the next render.

Core owns bounded geometry, circle sliding, polygon queries, rational interval conversion, indexed materials and packed image operations. Positioned-link navigation searches using caller-provided traversal and cost policies. Effects owns contact geometry and surface transforms. Render owns conventional projection, billboard queries, opacity splits and ordered span batches. Consumers supply access rules, collision candidates, image masks, palette tables, sampling conventions and gameplay responses.

PresentationSDL is an optional SDL3 component for texture upload, destination rectangles and a scoped logical-presentation, scale and color guard with explicit blend-mode capture. Applications own windows, frame timing, capture and presentation. Core is available as a header-only CMake component.

## ARCH-013 — Mandatory ownership review before and after implementation

Vortex owns reusable mechanisms and their generic orchestration for classic FPS games, from primitives to complete optional subsystems. One production implementation can establish the need. A coherent capability must have meaningful semantics independent of the consumer; generic parameter types alone are insufficient. Games own proprietary resources and formats, configuration, original rules, gameplay decisions and the order of game events.

### Third-game acceptance (ARCH-020)

Accept a reusable system when an independent C++17 client of the installed package can configure it, issue orders and consume coherent simulation, query and rendering results. The optional public route executes its complete cycle using the established mechanisms and one authoritative state, including borrowed game records where appropriate. A client may supply decisions, point queries and event responses. Trace callbacks, templates and adapters to identify who performs traversal, contact resolution, timing, publication and resource management.

Extend the external use case with each system extension. Exercise policy variants, migrate every applicable production route, remove the superseded generic work and justify each remaining adapter operation. Record behavioural compatibility separately from independent use and adoption. Recheck the affected call graph and register reproducible cases in CTest. Review other systems when their behaviour or dependencies change.

A configurable policy selects among valid behaviours of a mechanism. A data adapter translates representations, selects parameters and connects game policies to engine calls. A platform backend owns device operations and resource lifecycle. Image traversal, scaling and composition, rasterization, contact resolution, PCM mixing, generic pass coordination, device management, input tracking and time conversion each require an explicit ownership decision even inside an adapter.

Before adding functionality, identify its mechanisms, inspect existing APIs and reuse compatible ones. For a missing reusable capability, identify its owning module and propose the smallest coherent extension. Ordinary migration to an existing public API requires no additional structural approval. Disruptive architectural changes remain subject to the change-control process above.

Before declaring completion, inventory every equivalent production path by behaviour, including CPU, GPU, fallbacks, cinematics, menus, HUD, presentation and runtime tools. For each, record its owner, actual API call, removed implementation, focused validation and any proven semantic difference. An extraction remains open while an equivalent implementation lacks justification. Each exception names its file and function, incompatible behaviour, owner, evidence, scope and removal condition. Original provenance, a single consumer, a missing API or a passing suite alone cannot justify an exception.

Public contracts specify applicable units, coordinates, coverage, sampling, ownership, lifetime, resource identity and revision, invalidation, failure and retry. Equivalent CPU and GPU capabilities share these contracts. Validate full, partial and absent material inputs where supported. Declare direct target dependencies and exercise optional components independently. Record the selected Vortex source or package, revision and local modifications used in validation. Resolve this contract from that instance and report divergences from pinned or vendored copies. Local instructions must preserve these requirements.

**Entry evidence.** In the existing task record, identify the selected source/revision and local changes (or package fingerprint), the production entry point and the observable behaviour. Trace the game policy, adapter, executor and coordinator of that whole behaviour, including resource lifetime where relevant. Identify a compatible engine call or the gap in its established owner. Complete ordinary extensions within the authorized scope. Record missing instructions or broken references and use the versioned entry point to recover the applicable procedure.

**Closure evidence.** Retrace the actual callers through the final result and release of any owned resources. Use the per-path evidence above. Record residual consumer execution or its scoped exception. Recheck a prior exception when a new caller, API or semantic requirement changes its scope. Distinguish DOS/functional results from evidence of ownership. State whether the review was self-performed or independent. Use one verdict per finding:

- **COMPLIANT** — the complete route and equivalent paths have reproducible ownership evidence.
- **REQUIRES CORRECTION** — a demonstrated violation is correctable within existing ownership.
- **INSUFFICIENT EVIDENCE** — a route, reference or justification needed for the decision remains unverified.
- **REQUIRES STRUCTURAL DECISION** — the remedy meets the structural change criteria above. Identify the decision for the owner.

### ARCH-014 — Semantic differences and temporary exceptions

A different result from an existing API establishes a distinct semantic requirement. Evaluate whether the mechanism can be specified and tested using game-independent inputs, including its traversal order, coverage, rounding and failure behaviour. If so, its owning engine module must offer the compatible operation or a specialized integration alongside the existing defaults. The game selects the convention and supplies its policy. Retaining a reusable mechanism in a consumer requires a concrete impediment to engine ownership, evidence of its impact and a condition for revisiting it. Record a demonstrated pixel difference as evidence for selecting or extending the engine operation.

### ARCH-017 — Tabulated grids, indexed billboards and prepared GPU scenes

Render owns projection from caller-supplied direction, angular-offset, slope and distance tables. It computes fixed-point crossings and inset contacts, visits cells near to far within each ray (columns may execute concurrently in any order) and composes cell-resolved horizontal surfaces. CPU drawing and horizontal interval emission use the same row traversal. Hosts interpret level attributes and select material, lighting, visibility and panorama conventions.

Render also owns indexed billboard projection, strict primary-depth clipping, stable far-to-near ordering, paired native samples, fractional physical samples and logical mask composition. The caller supplies placements in tie order, index planes, style selection and the 256-color palette. Shared column spans express the resulting palette indices for either backend.

GPU owns material packing, resident atlas replacement, reusable pass buffers, uploads and command submission for prepared spans. The application supplies the ordered descriptors and a compatible target. An absent catalog entry can remain unused. Referencing it fails preparation. Candidate materials become current after successful initialization. Record failures cancel the command and uncommitted uploads can be retried.

### Ownership of mutable assets and presentation

Every extraction covers all equivalent production paths and removes the replaced implementation. A passing first consumer leaves the extraction open if another production path still implements the same mechanism. Preserve proprietary readers and game policy at the boundary. Validate public input, lifetime, resource identity, failure recovery, concurrency and CPU/GPU equivalence with a case independent of the consumer. Recheck the affected call graph after migration.

Simulation publishes indexed image edits before rendering. GPU preserves unchanged atlas regions and commits replacements after successful upload. Each CPU rendering context owns its derived stain colors; views may share immutable simulation layers and use independent palettes. The application supplies logical overlay pixels, edge policies and color tables. Core handles physical coverage and GPU owns coordinate buffers, staging, transfers and submission. Installed packages identify the source manifest and distribute this contract.
