# Tests and validation

The regional CPU and GPU tests cover partial openings, disjoint spaces, masks and sprite occlusion. See [variable-height regional scenes](variable-heights.md) for the public inputs, lifetime and tests.

The programs under [`tests/vortex/`](../tests/vortex/) use the public Vortex headers and CMake targets and run without game resources.

| Test | Source | Main checks |
|:--|:--|:--|
| `vortex_cpu_scene` | [`cpu_scene.cpp`](../tests/vortex/cpu_scene.cpp) | Prepared wall segments, forced spatial index in a small room, interior occlusion, floor/ceiling planes, sprite transparency, equal-depth layering, and fisheye processing |
| `vortex_audio_consumer` | [`audio_consumer.cpp`](../tests/vortex/audio_consumer.cpp) | Deterministic PCM values, simultaneous voice handling, sample loops, duplicate-play behaviour, statistics, stop and fade-to-silence |
| `vortex_audio_sdl` | [`audio_sdl.cpp`](../tests/vortex/audio_sdl.cpp) | SDL3 dummy driver, pause/resume consumption, stop release, multiple player instances, idempotent close and reopen |
| `vortex_input_sdl` | [`input_sdl.cpp`](../tests/vortex/input_sdl.cpp) | SDL3 dummy video, capture and focus transitions, modal button suppression, press and release edges, capture cleanup |

The SDL3 tests are registered when their corresponding targets exist. The input test skips if the dummy driver cannot provide focused relative capture.

## Running tests

With SDL3:

```sh
cmake -S . -B build/debug -DCMAKE_BUILD_TYPE=Debug
cmake --build build/debug --parallel
ctest --test-dir build/debug --output-on-failure
```

Without SDL3:

```sh
cmake -S . -B build/cpu-only \
  -DCMAKE_BUILD_TYPE=Debug \
  -DVORTEX_ENABLE_SDL3=OFF
cmake --build build/cpu-only --parallel
ctest --test-dir build/cpu-only --output-on-failure
```

After changing public headers, CMake target properties or installation rules, install into a temporary prefix and link the relevant targets from an independent project using `find_package(Vortex CONFIG REQUIRED ...)`.

## What the tests do not claim

- The synthetic render test does not cover a full game's level geometry, original art or all edge cases.
- The mixer test proves specific PCM outputs and lifecycle behaviour, not fidelity to every source game's sound format.
- The SDL3 test uses the dummy audio driver. It does not replace listening tests on a physical device.
- Automated tests do not establish identical behaviour across platforms, compilers and graphics display backends.

For projects that require faithful reproduction of an older title, test Vortex's reusable functionality separately from the game-specific rules and resource decoders.

## Multicore renderer validation

The CPU scene tests compare the optional `first_person::RenderWorkers` path against the original renderer at several thread counts, checking pixel color, depth, wall coverage, sprite layering and callbacks for matching output. ThreadSanitizer and synthetic workload benchmarks were also run during MT01 development; these checks do not replace testing a consuming game and its graphics-presentation backend.

## Level publication

The [ARCH-022 checks](arch-022.md) combine `vortex_world_queries`, `vortex_indexed_patches`, `vortex_block_stream`, `vortex_sn76489` and optional `vortex_opn2`. Build [examples/inspect](../examples/inspect) against an installed SDK to test another provider and a rejected ordinal. The installed room exercises mixed region and grid queries, paired strips, indexed edits, timed samples and generated textures. Real-media catalog tests belong to the providers. Compare results with identical source manifests and initial media. A successful tool read validates structure and bindings. It gives no evidence about proprietary write-back.
