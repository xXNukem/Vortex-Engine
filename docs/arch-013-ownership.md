# ARCH-013 ownership record

The applicable contract is [VORTEX-ARCH-001](architecture-contract.md#arch-013--mandatory-ownership-review-before-and-after-implementation). This record concerns the residual mechanisms identified in ARCH-012. The game selects resources, tables, sequences, scancodes and layout in all rows below.

| Production routes | Owner and replacement | Evidence or scope |
|---|---|---|
| Extremis intro sprite, presentation logo, elevator, ending sprite, communication image, death sprite | Core `blitIndexed` replaces each local scan. Existing shuttle and boarding dialog calls remain. | Fixed 16.16 step before traversal, zero key except opaque communication images, source anchors and death subwindow supplied by the game. Production-specific cinematic tests and independent clipped scaler comparison. |
| Extremis cinematic text primary and ligature glyphs, inventory lettering at unit scale | Core `blitIndexed` with optional reflection and borrowed translation table | Key tests precede ink remapping. The game retains layout, reveal, ligature choice and hand-placed accents. |
| Extremis map and HUD images, clipped interaction sprites, scaled animation, HUD slime, helmet corners, reflected message glyphs, radar contacts and unit-scale menu letters | Core `composeIndexed` replaces keyed or opaque indexed-to-RGBA loops | Pitch in elements, half-open rectangles, explicit fixed-point or ratio sampling. A transparent index preserves the old destination, including alpha. |
| Extremis communication and death palettes, pickup movie, SDL font glyphs; WoE GPU panorama | Core `IndexedMaterial::write` replaces whole-image expansion | Ports supply original tables and format-specific packed colors. Font index 104 retains intermediate alpha. Panorama keeps the original row stride. |
| Extremis session boarding fade, ending gold frame and death tint | Core `applyChannelTables` with opaque output | Curves, six-bit DAC rounding and effect selection remain with each caller. Existing ambient effects retain source alpha by default. |
| Extremis native HUD frame composition and GPU coordinate table | Shared host `HudGeometry` and Core `PixelAxis` | Host owns helmet openings and aspect. Engine maps pixel centres and rounded edges. The standard RGBA blit uses the same sampling convention. |
| Extremis cinematic voice stream | Audio `addSaturated` after two `Mixer::render` calls | Voice selection, chunk sequencing and the point of saturation are preserved. Device and callback remain with AudioSDL. |
| Extremis communication keyboard, map, items and classic player controls | InputSDL `ModalKeyboard` replaces per-scancode arrays | Communication gates presses on window focus. Map and items retain duplicate-down suppression. Classic mode retains readiness and chord policies. Capture-enabled gameplay still uses SDLInput. |
| GPU world compositor | GPU `SceneRenderer` initializes paint on first drawable decal request | Empty scenes and empty materials can use base passes. A missing required material table fails the request. A later valid request can initialize and reuse the pass. |
| Surface queries, branch navigation and billboard hits | Effects contact header, World branch guard, Render billboard contract | Contact queries no longer import simulation declarations. Callback unwinding restores scratch. A non-unit ray reports a parameter; the result uses displayed, half-open image coordinates. |
| Consumer build integration | Extremis targets declare Core, CPU and optional SDL device dependencies where consumed | The root no longer injects the include directory of CPU. The local package and source overrides use the same engine tree. |

## Compatibility exceptions recorded at ARCH-013

ARCH-014 closed the flat-preview and compressed-text exceptions. The game still decodes packed font rows; Core now composes their pixels. The entries below record the earlier decisions.

* Extremis `drawFlatView`, `drawBackground` and `drawWallColumn` retain the SDL flat-preview path. An actual software-renderer readback for endpoints 2 and 5 covered rows 2 through 5. The standard wall rasterizer uses an exclusive lower edge and covers 2 through 4. Remove this path when an engine coverage mode reproduces the preview, including logical presentation. Standard projection and ray traversal already use Vortex.
* Extremis `inventoryLine` and `menuText` retain source-driven placement **only for contracted text**. For scale 0.6, source columns 0 and 1 map to destination column 0. A later opaque source overwrites the earlier one; a keyed sample preserves it. A destination-driven ratio sampler selects one texel. Keep the fractional branch until an operation with these collision and key rules is required and tested. The bit-packed original interface font decodes its own glyph rows and punctuation.
* Extremis map backdrop selection sums three six-bit channels before indexing one palette. Independent per-channel tables cannot represent that operation. Keep its palette rule and preserve-world sentinel in the map renderer. Reconsider if another renderer needs the same joint-channel transformation.

## Dependency identity

Extremis used installed Debug and Release packages built from the working Vortex tree. WoE used the same tree through `FETCHCONTENT_SOURCE_DIR_VORTEX`. Vortex HEAD was `655b300`, Extremis `297c948` and WoE `c352388`; all three trees included local modifications. The Extremis gitlink `5ec4fe7` and WoE pin `655b300` lack the full working-tree API. Publication of clean consumers still requires a recoverable engine revision and updated pins.

## Files changed in ARCH-013

### VortexEngine

- `.agents/skills/vortex-architecture-review/SKILL.md`
- `AGENTS.md`
- `docs/arch-013-ownership.md`
- `docs/architecture-contract.md`
- `docs/architecture.md`
- `include/vortex/audio/mixer.h`
- `include/vortex/core/graphics/frame_operations.h`
- `include/vortex/core/graphics/indexed_blit.h`
- `include/vortex/effects/contact.h`
- `include/vortex/effects/decal.h`
- `include/vortex/effects/effect_system.h`
- `include/vortex/effects/surface_query.h`
- `include/vortex/gpu/scene_renderer.h`
- `include/vortex/input/sdl_input.h`
- `include/vortex/render/first_person/sprites/billboard_query.h`
- `include/vortex/world/navigation.h`
- `src/vortex/gpu/scene_renderer.cpp`
- `tests/vortex/audio_consumer.cpp`
- `tests/vortex/input_sdl.cpp`
- `tests/vortex/scene_residency.cpp`
- `tests/vortex/subsystem_contracts.cpp`

Validation source digest (SHA-256 of sorted paths and file hashes under src, include, cmake, tests and root CMakeLists.txt): `3277b898fc1200fbca082bb96777a2db523ee034904ff62273d624750ab3ff41`.

### InExtremisPort

- `.agents/skills/vortex-architecture-audit/SKILL.md`
- `.agents/skills/vortex-regression-validation/SKILL.md`
- `.agents/skills/vortex-safe-refactor/SKILL.md`
- `AGENTS.md`
- `CMakeLists.txt`
- `docs/systems/rendering.md`
- `include/app/session/item_session.h`
- `include/app/session/map_session.h`
- `include/extremis/ui/cinematic_text.h`
- `include/extremis/ui/frame_composition.h`
- `include/platform/sdl/input/player_input.h`
- `src/app/CMakeLists.txt`
- `src/app/session/item_input.cpp`
- `src/app/session/item_session.cpp`
- `src/app/session/map_session.cpp`
- `src/app/session/session_frame.cpp`
- `src/extremis/cinematics/CMakeLists.txt`
- `src/extremis/cinematics/level22_communication.cpp`
- `src/extremis/cinematics/level22_communication_player.cpp`
- `src/extremis/cinematics/original_elevator.cpp`
- `src/extremis/cinematics/original_ending.cpp`
- `src/extremis/cinematics/original_intro.cpp`
- `src/extremis/cinematics/original_presentation.cpp`
- `src/extremis/cinematics/player_death.cpp`
- `src/extremis/gameplay/CMakeLists.txt`
- `src/extremis/render/first_person/presentation/gpu_view.cpp`
- `src/extremis/resources/CMakeLists.txt`
- `src/extremis/ui/CMakeLists.txt`
- `src/extremis/ui/frame_composition.cpp`
- `src/extremis/ui/interaction_animation.cpp`
- `src/extremis/ui/original_font.cpp`
- `src/extremis/ui/original_hud.cpp`
- `src/extremis/ui/original_interactions.cpp`
- `src/extremis/ui/original_map.cpp`
- `src/extremis/world/CMakeLists.txt`
- `src/platform/sdl/audio/cinematic_voice_stream.cpp`
- `src/platform/sdl/input/player_input.cpp`

Validation source digest (SHA-256 of sorted paths and file hashes under src, include, cmake, tests and root CMakeLists.txt): `72c4968f4a96580aa003fdb253c00519cfddbccb00072f05bf2eba68aecdc814`.

### WrathOfEarthRE

- `.agents/skills/woe-validation/SKILL.md`
- `.agents/skills/woe-vortex-integration/SKILL.md`
- `AGENTS.md`
- `docs/integration/vortex-rendering.md`
- `src/integration/gpu_scene.cpp`

Validation source digest (SHA-256 of sorted paths and file hashes under src, include, cmake, tests and root CMakeLists.txt): `52779ebc204efd518566668612ddb4855b9ea8abd3cfd091f6aa951f852c95db`.

## Validation results

Debug and Release each passed 21/21 Vortex, 44/44 Extremis and 28/28 WoE tests. Vortex without SDL or GPU passed 16/16 and CPU-only WoE passed 26/26. The parent-SDL add_subdirectory test passed. Installed clients built and ran for Core, CPU, Audio, GPU, InputSDL, AudioSDL, PresentationSDL, full import and optional-component fallback. The six Metal verifiers passed their own thresholds.

WoE produced identical CPU and Metal RGBA captures at three poses, five scales and both shading settings. All three native 1x captures matched the ARCH-011 captures byte for byte. The initial scene differed from the complete IM-016D DOS image at 204 of 41,984 RGB pixels. The IM-015H indexed sprite replay reproduced all 266 changed pixels.

The Extremis level-23 arrival benchmark used the Release audit preset and 90 frames. CPU total P50/P95 was 8.1937/9.0415 ms and Metal was 7.9304/9.0765 ms. The displayed Metal frame matched the CPU reference at all 2,304,000 RGB pixels. These timings describe this run. A cross-version performance change would require paired measurements.

The focused cinematic suites exercised intro, logo, elevator, ending, communication, death, shuttle, text and HUD. The standalone scaler oracle compared clipped and scaled output including row padding. The GPU scene test covered absent, empty, invalid and subsequently valid paint inputs. Physical GPU allocation failure was not injected. The results cover the tested frames, inputs and backends.
