# Technical documentation

Vortex Engine exposes modular C++17 libraries for CPU and GPU rendering, effects, PCM audio and SDL3 input. This documentation describes the APIs available in the current source tree. It does not define a stable compatibility contract.

The optional `Vortex::GPU` component provides hardware-accelerated rendering and mixed SDL presentation. CPU-only builds remain supported.

| Guide | Contents |
|:--|:--|
| [Architecture and ownership](architecture.md) | Library boundaries, data flow, application responsibilities and lifetime rules |
| [ARCH-022](arch-022.md) | Read-only level catalogs, providers, inspection and shared systems across three clients |
| [Moving geometry](mechanisms.md) | Door clocks, pose, grouped activation, swept obstruction and dynamic rendering |
| [Planar subdivision](planar-subdivision.md) | Core segment intersections, shared vertices and fragment provenance |
| [C++17 maintenance guide](cpp17.md) | Style, ownership, portability, diagnostic tools and review workflow |
| [Perspective surfaces and level sessions](perspective.md) | Pitched views, depth, ray queries, resident batches and optional native sessions |
| [Rendering](rendering.md) | Scene setup, rays, surfaces, textures, sprites, depth, planes and post-processing, with a compilable example |
| [Audio](audio.md) | PCM, voices, loops, optional FM synthesis, sample rates, mixer control and SDL3 playback |
| [SDL3 input](input.md) | Optional keyboard and mouse input, context changes, focus, capture and host ownership |
| [CMake integration](integration.md) | Build options, installation, imported targets and dependency handling |
| [Tests and validation](testing.md) | What the included consumers verify, how to run them, and coverage limits |

The rendering guide also covers optional `first_person::RenderWorkers` multicore execution and its synchronization requirements.

## Where to start

For a new application, build and install Vortex as described in [CMake integration](integration.md). The shortest entry point for a first-person scene is `vortex::first_person::render()` in [`scene_renderer.h`](../include/vortex/render/first_person/scene_renderer.h); for sound, use [`mixer.h`](../include/vortex/audio/mixer.h), or [`sdl_player.h`](../include/vortex/audio/sdl_player.h) when SDL3 output is wanted.

The repository's [`tests/vortex/cpu_scene.cpp`](../tests/vortex/cpu_scene.cpp), [`tests/vortex/audio_consumer.cpp`](../tests/vortex/audio_consumer.cpp) and [`tests/vortex/audio_sdl.cpp`](../tests/vortex/audio_sdl.cpp) are additional, executable usage examples.

The examples here are based on the public headers and independent consumers reviewed on 20 November 2026. Implementation-dependent behaviour not expressed by those APIs is deliberately not specified.

[Lighting snapshots and profiles](lighting-profiles.md) describe the optional provider baseline and partial authoring exchange.

[Spatial lighting](lighting.md) covers the portable source model, temporal curves, visibility, per-surface response, perspective lighting, installed client, legacy exposure adapter and benchmarks.

[ARCH-023 consolidation](arch-023-final.md) covers SDK identity, consumer validation, effect budgets and CPU/GPU frame diagnostics.

See [Image sequences](image-animation.md) for shared playback, integer clocks, resident frames and the C++17 consumer.
