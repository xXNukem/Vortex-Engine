# GPU-002 wall pass

## Parallel regional preparation

The optional three-argument GPU SceneRenderer constructor borrows a RenderWorkers instance for the renderer's lifetime. Provide exclusive access to that pool during each draw and immutable, concurrency-safe callbacks. The original constructor keeps serial preparation. A single worker, small views and elevated geometry keep the serial paths where applicable. Rebuild consumers with ABI 6 because the private GPU pass layouts changed.

For flat regions, Render computes scanline intervals with per-lane scratch and visits contiguous wall column ranges through the existing raycaster. GPU groups projected spans in screen order and merges disjoint column batches with masked runs first within each column. Only the calling thread accesses the device. Preparation joins before upload. A failed batch returns false and the next call prepares fresh results. Cached storage is released with the renderer.

See `src/vortex/render/first_person/regional_work.h`, `src/vortex/gpu/scene_renderer.cpp` and `src/vortex/gpu/walls.cpp`. The maskedWalls case in `tests/vortex/scene_residency.cpp` compares full frames with CPU rendering using one and four workers, odd and even heights, invalid masks and retry.

Elevated walls use clipped opaque and binary runs in the existing scene pass. See [variable-height regional scenes](variable-heights.md) for the public inputs, lifetime and tests.

Build GPU-001 with GPU enabled in Release. Run the existing demo with
`--walls metal` for the moving camera, or `--verify-walls metal` for the fixed
poses, comparisons and isolated timings. The diagnostic uses an additional
odd-size window to exercise a different aspect ratio.

`gpu::Walls::prepare` visits the nearest CPU ray hits, resolves atlas columns
through a host callback, and clips the projected edges using the CPU pixel-center
rule. The persistent staging and vertex buffers hold 40 bytes per visible column
and cycle when still in flight. One instanced triangle strip draw covers the batch.
The atlas can contain differently sized materials. The caller supplies the
absolute texel X and the first row and height of each selected material.
Metal reads integer texels. HLSL samples mip zero at texel centers with the
host's nearest sampler. Both paths apply the existing CPU distance attenuation.

Supply a linear color attachment and a same-size D32_FLOAT depth attachment
cleared to zero. A covered pixel stores 1/(1+perpendicular ray distance) and
uses a strict greater comparison. Subsequent passes can load depth and use the
same encoding. Pixels outside the projected wall retain the incoming depth.
The [sprite pass](gpu-sprites.md) also uses opaque wall distances outside the
projected vertical span.

## Optional masked walls on CPU and GPU

Prepare full-height cutout segments at the view origin, separately from the
opaque scene and its grid. Set `first_person::SceneStyle::maskedWalls` to a
borrowed `MaskedWallLayer`. Its callback supplies one row-major byte per RGB
texel by material ID. Zero is a hole. Any other byte covers the pixel. The
host chooses how to convert source opacity. Keep surfaces, textures and masks
immutable until the synchronous call returns. Resolvers must be deterministic
and safe for concurrent calls. Invalid visible bindings fail the frame.
Discard failed outputs and retry with corrected inputs.

Both routes test cutouts up to the nearest opaque hit. Exact ties favor the
opaque wall, then earlier cutouts. The shared column pass uses the wall's
original U and projected V to split visible rows with `appendMaskedSpan`.
Only covered rows change color and depth. CPU rendering draws these runs
after the base scene and before sprites. Staged CPU callers with initialized
depth and opaque column limits can use `RenderWorkers::composeMaskedWalls`
once at the same point. Ordinary `render` calls handle this automatically.

On GPU, `SceneMaterials::renderCatalog` binds the regular wall resolver.
Low-level callers must resolve the same texture column in the RGB image and
the atlas. The extended `Walls::prepare` returns the opaque column limits
and disjoint `WallDepthRun` intervals for `Sprites::prepare`. Cutout runs go
first in the existing wall batch so D32 rounding ties preserve the nearer
sample. Only affected sprite columns need per-row depth ranks. The optional
layer defaults to null. Recompile consumers after the public layout change.

See `vortex_masked_walls` for serial and worker rendering and
`vortex_scene_residency` for CPU versus GPU readback.

The verification draws the scene into a matching offscreen target, then loads
both attachments and redraws distant walls behind the foreground wall. It reads
the resulting color once and compares every pixel against first_person::render.
The diagnostic requires identical coverage, at most one differing pixel per
10,000, and a matching float reconstruction for every difference. The interactive
loop uses the swapchain directly.

## Measured on Apple M5, macOS 26.6.2, Metal, Release

Means over eight fixed-camera iterations following one warmup at each size.
Preparation includes surface preparation, CPU raycasting, projection and packing.
Transfer and execution below are hardware intervals from Instruments Metal System
Trace, measured in a separate run. For each isolated command buffer use the span
from first GPU activity to last, including color/depth attachment work for draws.
Exclude presentation, reference rendering, depth replay and readback. The
demo's own upload/draw timers measure elapsed time through a fence and include
submission and host scheduling.

| Drawable | Upload bytes | CPU prep ms | GPU transfer ms | GPU draw ms | Color differences | Coverage differences |
|---|---:|---:|---:|---:|---:|---:|
| 1920×1080 | 76,800 | 0.0402 | 0.0069 | 0.411 | 1 | 0 |
| 2560×1440 | 102,400 | 0.0504 | 0.0069 | 0.727 | 4 | 0 |
| 3840×2160 | 153,600 | 0.0641 | 0.0088 | 1.644 | 7 | 0 |
| 997×701 | 39,880 | 0.0183 | 0.0063 | 0.154 | 1 | 0 |

All 13 differing pixels matched the neighboring texture row predicted from the
float shader coefficients at a texel boundary. CPU sampling uses double.
Maximum absolute single-channel differences were 18, 122, 125 and 1
respectively. No shade-only difference was observed in these poses.

The wall shaders are embedded in Vortex::GPU. Non-Apple GPU library builds
require DXC with SPIR-V support to generate DXIL and SPIR-V. D3D12 and Vulkan
await native validation. The default CPU-only target has no shader build step.

## Prepared vertical spans

Use a separate Walls instance initialized with initializeVerticalSpans. Upload the CPU sample array once with Materials::initializeSamples (row-major packed RGBA). Each frame, pass the same ColumnSpans and VerticalSpan arrays used by composeVerticalSpans to prepareVerticalSpans, upload outside the render pass and draw with the material binding. Use a matching viewport and a linear RGBA8 color target without a depth attachment. Load existing color to preserve uncovered pixels. Later spans overwrite earlier ones, including alpha. Integer sampling retains phase after clipping and supports negative steps. Instance and transfer buffers are reused across frames. The native GPU regression is vortex_gpu_vertical_spans.

At exact and near texel boundaries the standard pass follows the CPU pixel-centre division and multiplication order. During preparation it checks the binary32 encoding against wallTextureRow. A differing row splits the column into disjoint intervals with an explicit atlas row for that pixel. The pass reuses the result while the clipped height, original projection and source row count match. Colors and material identity remain independent of that cached coverage.
