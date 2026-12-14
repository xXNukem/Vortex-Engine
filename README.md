<div align="center">

<img src="docs/images/vortex-engine-logo.png" alt="Vortex Engine" width="360">

**Hybrid CPU/GPU rendering, effects, audio and input libraries for first-person games.**

[![C++17](https://img.shields.io/badge/C%2B%2B-17-0b140d?style=for-the-badge&labelColor=173b26&color=48de78)](https://isocpp.org/)
[![CMake](https://img.shields.io/badge/CMake-3.21%2B-0b140d?style=for-the-badge&labelColor=173b26&color=48de78)](https://cmake.org/)
[![SDL3 optional](https://img.shields.io/badge/SDL3-OPTIONAL-0b140d?style=for-the-badge&labelColor=173b26&color=48de78)](https://www.libsdl.org/)
![Development status](https://img.shields.io/badge/STATUS-IN%20DEVELOPMENT-151515?style=for-the-badge&labelColor=501119&color=fe4457)

</div>

---

<div align="center">

## Support the project

If you'd like to support development:

<a href="https://ko-fi.com/xxnukem"><img src="https://ko-fi.com/img/githubbutton_sm.svg" alt="Support xXNukem on Ko-fi" height="48"></a>

**[ko-fi.com/xxnukem](https://ko-fi.com/xxnukem)**

</div>

---

## Overview

Vortex Engine is a modular set of C++17 libraries for first-person games, providing multithreaded software rendering and optional hardware-accelerated rendering. It began as the rendering and audio code developed for [Extremis RE](https://github.com/xXNukem/Extremis-RE), an independent reconstruction of the DOS game *In Extremis*.

The engine is maintained separately from the game so that its rendering and audio systems can be reused in other projects. Vortex handles scene rendering and PCM playback; the application supplies its own world data, assets, gameplay rules, input and user interface.

Vortex is **not a complete game framework** or a replacement for the original logic of any supported game. Its interfaces are still evolving as the code is separated from Extremis RE and exercised by independent consumers.

## Libraries

| CMake target | Description | Dependencies |
|:--|:--|:--|
| `Vortex::CPU` | CPU first-person renderer: raycasting, textured walls, floors and ceilings, sprite rendering, depth/occlusion and optional fisheye processing. | C++17 |
| `Vortex::GPU` | Optional SDL3 GPU rendering, textured geometry, sprites, persistent surface effects and postprocessing. | SDL3 GPU |
| `Vortex::Audio` | PCM mixer with multiple voices, looping and ramps. Optional [YM3812 synthesis](docs/audio.md#optional-fm-synthesis). | C++17, [ymfm](licenses/ymfm.txt) only with FM enabled |
| `Vortex::AudioSDL` | SDL3 output backend for audio produced by the mixer. | `Vortex::Audio`, SDL3 |
| `Vortex::InputSDL` | Keyboard and relative mouse input for an SDL window. | SDL3 |

The CPU renderer writes to a software framebuffer. The optional GPU backend renders directly on the graphics device. Game-specific maps, resources, gameplay and interface composition remain the responsibility of the host application.

### Hardware-accelerated rendering

- Metal, Direct3D 12 and Vulkan backend architecture.
- GPU rendering of walls, floors, ceilings, sprites and surface decals.
- Persistent surface painting and reusable particle systems.
- GPU-accelerated fisheye postprocessing.
- Runtime CPU/GPU switching infrastructure.
- Automatic software fallback in supported host applications.
- Shared HLSL shader compilation and embedding infrastructure.
- DXIL RAW storage buffer compatibility.
- Safe native window replacement for Windows DXGI-to-GDI transitions.
- Optional GPU diagnostics.

Metal has been validated natively on macOS. Windows x64 builds and automated tests have passed, with additional fixes developed through native D3D12 gameplay testing. Wider platform validation remains ongoing.

Enable the optional GPU library with:

```sh
cmake -S . -B build/gpu -DCMAKE_BUILD_TYPE=Release -DVORTEX_ENABLE_GPU=ON
cmake --build build/gpu --parallel
ctest --test-dir build/gpu --output-on-failure
```

The CPU-only configuration remains fully supported.

Enable FM with `-DVORTEX_ENABLE_FM=ON`. The default mixer operates on decoded samples. Original game sound formats and gameplay sound events are handled outside Vortex.

### Optional multicore CPU rendering

`Vortex::CPU` also exposes `vortex::first_person::RenderWorkers` for opt-in multicore rendering. Its workers are reused across frames; raycasting, wall rendering, planes, depth expansion, eligible sprite spans and fisheye work can be distributed without changing the existing single-threaded entry point. Small or order-sensitive work remains serial when appropriate. The call completes its work before returning, and the host retains ownership of scene data and framebuffers. See [rendering](docs/rendering.md) for the concurrency and callback contracts.

## Requirements

- C++17-compatible compiler
- CMake 3.21 or later
- SDL3 development libraries for optional audio, input and GPU backends
- SDL3 3.4+ for mixed SDL GPU presentation
- DXC with SPIR-V support for DXIL/SPIR-V shader builds

Development and manual validation have primarily taken place on macOS. Other platforms may require additional testing.

## Building and testing

With SDL3 available:

```sh
cmake -S . -B build/release -DCMAKE_BUILD_TYPE=Release
cmake --build build/release --parallel
ctest --test-dir build/release --output-on-failure
```

To build the renderer and mixer without SDL3:

```sh
cmake -S . -B build/cpu-only \
  -DCMAKE_BUILD_TYPE=Release \
  -DVORTEX_ENABLE_SDL3=OFF
cmake --build build/cpu-only --parallel
ctest --test-dir build/cpu-only --output-on-failure
```

The test suite includes independent consumers for rendering and mixing, plus SDL3 audio and input tests when those components are enabled.

## Installing and using Vortex

Vortex provides an installable CMake package with exported targets.

```sh
cmake --install build/release --prefix /absolute/path/to/vortex-install
```

Point the consuming project's `CMAKE_PREFIX_PATH` at that installation, then link the components it needs:

```cmake
find_package(Vortex CONFIG REQUIRED COMPONENTS CPU Audio)

target_link_libraries(my_game PRIVATE
    Vortex::CPU
    Vortex::Audio
)
```

If the installation includes the SDL3 backends:

```cmake
find_package(Vortex CONFIG REQUIRED COMPONENTS AudioSDL InputSDL)
target_link_libraries(my_game PRIVATE Vortex::AudioSDL Vortex::InputSDL)
```

An installation built with `VORTEX_ENABLE_SDL3=ON` also needs SDL3 discoverable by CMake when loading its package configuration. To distribute or consume only the CPU renderer and mixer without SDL3, use a build configured with `VORTEX_ENABLE_SDL3=OFF`.

For GPU-enabled installations:

```cmake
find_package(Vortex CONFIG REQUIRED COMPONENTS CPU GPU)
target_link_libraries(my_game PRIVATE Vortex::CPU Vortex::GPU)
```

## Deterministic room example

From the checkout, run `python3 tools/check_room.py` to install the engine in a clean prefix and test the independent C++17 room without a window. On a Metal device, run `python3 tools/check_room.py --metal --frames /tmp/vortex-room` to compare both renderers and write the 18 frames. The room uses synthetic assets. The [system and consumer record](docs/arch-020.md) identifies the production calls and compatibility tests.

## Technical documentation

The [technical guide](docs/README.md) covers [architecture](docs/architecture.md),
[rendering](docs/rendering.md), [audio](docs/audio.md),
[CMake integration](docs/integration.md) and [tests](docs/testing.md).

For device-input integration, see [SDL3 input](docs/input.md).

## Repository layout

```text
include/vortex/       Public headers
src/vortex/           Library implementations and CMake targets
tests/vortex/         Standalone renderer and audio consumers
cmake/                CMake package configuration
```

## Scope and development

The current implementation reflects the requirements of Extremis RE. In particular, it provides a raycasting-based first-person renderer rather than a general-purpose polygonal 3D renderer.

Future work will be driven by real integration requirements and compatibility testing. No stable API or compatibility guarantee is claimed at this stage.

## Projects using Vortex Engine

- [**Extremis RE**](https://github.com/xXNukem/Extremis-RE) — the first project built around Vortex Engine, reconstructing *In Extremis* (1993). Public beta releases are available for macOS and Windows x64, including hardware-accelerated rendering and optional enhanced alien gore.
- [**Wrath of Earth RE**](https://github.com/xXNukem/Wrath-of-Earth-RE) — the next announced reconstruction, based on the 1995 DOS science-fiction FPS *Wrath of Earth*. It is planned as the engine's second game and will help define reusable extensions for its different rendering and world-geometry requirements. Development is underway.

Game-specific DOS resource readers, gameplay implementations, cinematics and interfaces remain outside Vortex Engine. New features will be driven by verified integration requirements, preserving existing consumers.

## License and credits

Vortex Engine is released under the [MIT License](LICENSE).

**Development and maintenance:** Carlos de la Barrera Pérez ([xXNukem](https://github.com/xXNukem)).

*In Extremis* and its original assets belong to their respective rights holders. No original game assets are distributed with Vortex Engine.
