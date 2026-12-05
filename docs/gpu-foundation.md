# VORTEX-GPU-001 — Foundation

Vortex::GPU owns the SDL GPU device, window claim, swapchain acquisition and command submission. The host initializes SDL video, creates and destroys its window, polls events, selects compatible shader formats and optionally requests a specific driver. Use Device on the window thread. Release application GPU resources before destroying Device, then destroy the window and shut down SDL.

Device::present supplies the current swapchain texture and pixel extent to a synchronous recording callback. End all passes inside that callback. SDL manages swapchain resizing and presentation. A successful frame may have zero extent when presentation is unavailable. Errors are available from SDL_GetError. The borrowed device handle exposes SDL capability queries, pipeline creation and region-based texture uploads.

The example stages a four-texel RGBA texture once. The vertex shader generates a triangle from vertex IDs and the fragment shader samples the persistent texture. Pipeline, texture and sampler survive size changes. The verification loop waits for GPU completion once after the final submission.

## Build and run

From the engine directory on macOS with SDL 3.2 or newer installed:

```sh
cmake -S . -B build/gpu -DVORTEX_ENABLE_GPU=ON
cmake --build build/gpu
ctest --test-dir build/gpu --output-on-failure
build/gpu/examples/gpu/vortex_gpu_demo --verify metal
```

Omit --verify for a resizable interactive window. Verification checks actual acquired drawable sizes at 1920×1080, 2560×1440 and 3840×2160. It requires a graphical desktop that permits these window sizes.

The library defaults off. Set VORTEX_BUILD_GPU_DEMO=OFF for a library-only GPU build. Installed consumers can request the GPU component and link Vortex::GPU. CPU-only builds can disable both VORTEX_ENABLE_GPU and VORTEX_ENABLE_SDL3.

## Shader and platform coverage

Metal uses the checked-in MSL source compiled by the device at startup. Windows builds of the demo require DXC with SPIR-V support on PATH. CMake compiles the corresponding HLSL vertex and fragment entry points offline to DXIL and SPIR-V with shader model 6.0. Pin DXC and the SDL version in build environments for repeatable output. The demo embeds the generated shaders.

macOS Metal was exercised on hardware. Windows D3D12 and Vulkan require native build and runtime verification with the driver arguments direct3d12 and vulkan respectively. Linux Vulkan uses the same SPIR-V path and awaits native verification. The two shader sources must be kept in sync.

### Mixed SDL presentation and consumer shaders

For mixed SDL 2D and GPU drawing with SDL 3.4, include `vortex/gpu/presenter.h` and link `Vortex::GPU`. `createPresenter(window, formats, validate)` creates an SDL GPU renderer and calls the optional validator before transferring ownership. During validation, `presenterDevice(renderer)` returns the borrowed device. On success, `presenterApi(renderer)` identifies the active API. On failure, the factory releases the candidate and reports the error through `SDL_GetError()`. Release scene resources before `SDL_DestroyRenderer`. Use `Device` for direct ownership of a GPU swapchain.

Both the top-level subdirectory and `find_package(Vortex CONFIG REQUIRED COMPONENTS GPU)` expose the same shader command:

```cmake
vortex_embed_shader(TARGETS my_renderer HEADER scene_shaders.h
    HLSL shaders/scene.hlsl MSL shaders/scene.metal)
```

Include the generated header by name. Apple builds embed MSL source; other builds use DXC for the HLSL entry points `vs` and `fs`. In this example the byte arrays are `scene_metal`, or `scene_vs_dxil`, `scene_fs_dxil`, `scene_vs_spv` and `scene_fs_spv`. Each array includes a trailing zero; pass its size minus one to SDL.
