# CMake integration

Vortex uses CMake 3.21 or newer and requires a C++17-capable compiler. The installed package exports `Vortex::CPU`, `Vortex::Audio` and, with SDL3 enabled, `Vortex::AudioSDL` and `Vortex::InputSDL`. GPU-enabled installations also export `Vortex::GPU`.

World inspection needs only `Vortex::Core`. The installed `vortex_add_level_provider` and `vortex_add_level_inspector` helpers bind application readers to the [same independent client](arch-022.md#extending-a-host). An adapter can link any additional native reader targets privately. Use `file(SHA256 "${Vortex_SOURCE_MANIFEST}" actual)` to check the package against the expected source fingerprint.

## Build from source

With SDL3 available:

```sh
cmake -S . -B build/release -DCMAKE_BUILD_TYPE=Release
cmake --build build/release --parallel
ctest --test-dir build/release --output-on-failure
```

Without SDL3:

```sh
cmake -S . -B build/cpu-only \
  -DCMAKE_BUILD_TYPE=Release \
  -DVORTEX_ENABLE_SDL3=OFF
cmake --build build/cpu-only --parallel
ctest --test-dir build/cpu-only --output-on-failure
```

The root option `VORTEX_ENABLE_SDL3` defaults to `ON`. When enabled, CMake must be able to resolve `find_package(SDL3 CONFIG REQUIRED)`. When disabled, the CPU renderer and base PCM mixer have no SDL3 dependency. Tests are added when `BUILD_TESTING` is enabled.

## Optional FM audio

Configure `-DVORTEX_ENABLE_FM=ON` to build [FM synthesis](audio.md#optional-fm-synthesis) into `Vortex::Audio`. The default is OFF. Enabling it fetches a [pinned ymfm revision](audio.md#dependency-and-redistribution) at configure time. An installed consumer can request just `find_package(Vortex CONFIG REQUIRED COMPONENTS Audio)`, check `Vortex_HAS_FM` and link `Vortex::Audio`. This also imports Core when required. For device playback enable SDL3 and request AudioSDL.

## Optional GPU integration

Configure with `-DVORTEX_ENABLE_GPU=ON` to enable the GPU library. Request the GPU component through `find_package(Vortex CONFIG REQUIRED COMPONENTS CPU GPU)` and link `Vortex::GPU`.

Mixed presentation requires SDL3 3.4 or newer. The public presenter API exposes the borrowed GPU device and active graphics API. Release scene GPU resources before destroying their presenter.

On Windows, `createSoftwarePresentationWindow` supports DXGI flip-model to GDI software transitions by creating a replacement window and renderer before retiring the previous pair. The host owns both objects and must rebind its borrowed window handles and input state.

The shared `vortex_embed_shader` CMake function supports shader embedding for GPU consumers.

## Install to an isolated prefix

```sh
cmake --install build/release --prefix "$PWD/build/vortex-install"
```

A CMake installation contains:

```text
<install-prefix>/
  include/vortex/           Public headers
  lib/                      Static libraries (platform-dependent location)
  lib/cmake/Vortex/         VortexConfig.cmake, version file and exported targets
```

The precise library directory can vary by platform and CMake install configuration.

## Use the installed package

Configure the consuming project with the installation prefix in `CMAKE_PREFIX_PATH`:

```sh
cmake -S . -B build \
  -DCMAKE_PREFIX_PATH=/absolute/path/to/vortex-install
```

In that project's `CMakeLists.txt`:

```cmake
find_package(Vortex CONFIG REQUIRED COMPONENTS CPU Audio)

target_link_libraries(my_game PRIVATE
    Vortex::CPU
    Vortex::Audio
)
```

If SDL3 output is required:

```cmake
find_package(Vortex CONFIG REQUIRED COMPONENTS CPU Audio AudioSDL)

target_link_libraries(my_game PRIVATE
    Vortex::CPU
    Vortex::AudioSDL
)
```

For SDL3 input, request the `InputSDL` component and link `Vortex::InputSDL`. Both SDL3 targets link SDL3 transitively, and `AudioSDL` also links `Vortex::Audio`. SDL3 must be discoverable when loading a Vortex package built with SDL3 enabled. For an SDL-free installation, build Vortex with `VORTEX_ENABLE_SDL3=OFF`.

Requesting `AudioSDL` or `InputSDL` as a required component from an SDL-free installation fails during `find_package()`.

## A minimal consumer project

```text
my-game/
  CMakeLists.txt
  main.cpp
```

`CMakeLists.txt`:

```cmake
cmake_minimum_required(VERSION 3.21)
project(MyGame LANGUAGES CXX)

find_package(Vortex CONFIG REQUIRED COMPONENTS CPU Audio)

add_executable(my_game main.cpp)
target_link_libraries(my_game PRIVATE Vortex::CPU Vortex::Audio)
```

`main.cpp` can include `vortex/render/first_person/scene_renderer.h` and `vortex/audio/mixer.h` without adding the Vortex source directory to its compiler's include paths. See the complete examples in [Rendering](rendering.md) and [Audio](audio.md).

## Tracking a fixed engine revision

When used across separate game repositories, prefer a dependency bound to a particular Vortex commit rather than copying its source files into each project. A pinned Git submodule or an equivalent CMake dependency workflow can meet this requirement; select the integration method once the independent Vortex repository is published. The installation examples above work without any remote repository.

## Current interface constraints

- Public APIs use C++17 and exported CMake targets, but there is no API/ABI stability guarantee yet.
- `Vortex::CPU` is a CPU framebuffer renderer; windowing and display uploads belong to the consumer.
- `Vortex::Audio` accepts already decoded PCM; it does not load proprietary game audio formats.
- `Vortex::AudioSDL` only handles SDL3 audio output; it is not required for graphics.
- `Vortex::InputSDL` provides device input for a caller-owned SDL window. Event dispatch, context changes and action bindings belong to the consumer.

The repository's `tests/vortex/CMakeLists.txt` provides examples of direct target linkage.

## Multicore CPU dependency

`first_person::RenderWorkers` is part of `Vortex::CPU`; consumers already linking that target do not need a separate render-worker CMake component. The single-threaded entry point remains available alongside the optional persistent worker path. See [rendering](rendering.md).

Installed packages expose `Vortex_ARCHITECTURE_CONTRACT`, `Vortex_SOURCE_MANIFEST` and `Vortex_SOURCE_FINGERPRINT`. The package data directory contains the contract and VortexSourceManifest.txt. Its SHA-256 identifies the engine headers, implementation, build rules and normative contract selected at configure time. Use this fingerprint to distinguish working-tree builds with the same project version. The CPU component imports Core and Threads. SDL presentation, input, audio and GPU are individually selectable components.
