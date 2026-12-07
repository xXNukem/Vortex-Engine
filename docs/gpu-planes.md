# GPU-003 floor and ceiling rendering

Build the standalone engine in Release with VORTEX_ENABLE_GPU enabled. Run
`vortex_gpu_demo --planes metal` for the moving scene. An opening in the back
wall exposes the horizon. Floor and ceiling exchange the flat and patterned
materials every four seconds. Run `--verify-planes metal` for deterministic
poses and image comparisons.

## Rendering contract

Call Planes::draw after Walls::draw in the existing color and D32_FLOAT pass.
The plane pipeline records one fullscreen triangle, pushes 80 bytes of fragment
uniforms and reuses a nearest-sampled, linear atlas. Each material selects a
rectangle. A single texel gives uniform color and a zero extent disables a
surface. The shader computes the horizontal world position in repeat cycles,
wraps both axes, then looks up the material. Projection and material lookup
are separate operations in the shader. No recurring plane texture uploads are
needed.

For pixel-center offset from the horizon, perpendicular distance is the
surface elevation relative to the eye times focal length divided by absolute
offset. The view direction and lateral pixel offset recover both world axes.
The host reduces the camera origin modulo the repeat period in double. The
shader discards the exact horizon and surfaces with nonpositive elevation.
Covered fragments write 1/(1+distance) with the existing strict greater test.
Planes and walls share the physical projection in the demo; callers should use
consistent focal lengths for their shared edges.

## Validation and timing

Metal on Apple M5, macOS 26.6.2, Release. One warmup and eight measured renders
per fixed pose. CPU8 uses RenderWorkers(8), reusing the buffers and prepared
scene. GPU preparation includes scene preparation, raycasting and wall packing.
Instruments Metal System Trace isolates dynamic column-buffer transfer and
the complete wall-plus-plane render command buffer. The plane uniforms are
encoded with the draw. Hardware intervals exclude presentation and readback.
The CLI also reports submit-through-fence times, which include host overhead.

| Drawable | Prep ms | GPU transfer ms | GPU draw ms | CPU8 render ms | Plane / wall pixel differences | UV wraps |
|---|---:|---:|---:|---:|---:|---:|
| 1920×1080 | 0.039 | 0.0078 | 0.636 | 2.004 | 14 / 0 | 1 |
| 2560×1440 | 0.042 | 0.0073 | 1.093 | 4.022 | 48 / 3 | 1 |
| 3840×2160 | 0.054 | 0.0059 | 1.762 | 7.523 | 69 / 7 | 1 |
| 997×701 | 0.016 | 0.0074 | 0.231 | 0.698 | 4 / 0 | 0 |

One arbitrary-size trace interval lacked a fragment event; the GPU draw mean
for that size uses the seven complete intervals. CPU and hardware timings
come from separate runs. The 4K draw intervals spanned 1.33–2.49 ms.

The verification replays distant geometry after storing both attachments,
then compares every RGBA pixel with the scalar CPU scene. Wall, plane and
background coverage agreed at all four sizes, including the odd-height horizon.
The flat material matched exactly. The textured material encodes texel X and Y
in separate channels. For each discrepancy the verifier decodes the observed
texel, projects that pixel's CPU row in double, and checks each changed axis
against the adjacent texel across a boundary within a float rounding bound.
This includes the last-to-first texel transition. Maximum distance from the
crossed boundary in texels was 0.00548, 0.00641, 0.00830 and 0.00006 respectively.
The largest single-channel difference was 180 at a wrap. Each wall difference
matched the GPU-002 row-sampling reconstruction. Readback is confined to the
verification path.

Native D3D12 and Vulkan execution remain pending. GPU plane coordinates use
32-bit float; extreme distance-to-repeat ratios can lose more precision than
these measured views.

## Prepared horizontal spans

Initialize a separate gpu::Planes owner with initializeHorizontalSpans. Submit HorizontalSpan records in painter's order using prepareHorizontalSpans. Rectangle coordinates address a persistent gpu::Materials atlas. Signed 16.16 UVs are relative to the supplied screen origin and wrap modulo 2^32 before extracting the integer texel and repeating within the tile. Clipping preserves this origin. An optional alternate rectangle uses its own UV progression when the primary texel has zero alpha. To retain an indexed mask through palette conversion, encode it explicitly in the atlas alpha channel. An empty alternate leaves all four primary channels intact.

Upload outside the render pass, then call drawHorizontalSpans with the same atlas binding. Use a matching viewport and a linear RGBA8 target without depth; load existing color to preserve untouched pixels. Upload buffers persist across frames. The native GPU equivalence test is vortex_gpu_horizontal_spans.
