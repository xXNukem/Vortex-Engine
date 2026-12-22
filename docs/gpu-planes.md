# GPU-003 floor and ceiling rendering

Elevated regions group plane spans by tile and vertical distance. See [variable-height regional scenes](variable-heights.md) for the public inputs, lifetime and tests.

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

### Windows texel wrapping

The ordinary and ray-lit HLSL variants share the same projection. Once the
edge residual selects a whole texel, wrap its absolute index with unsigned
integer remainder, then reflect nonzero remainders for negative coordinates.
This keeps exact multiples at zero. Indices with magnitude at least 2^32
undergo floating-point reduction before conversion. This keeps the lookup
inside its tile. Binary32 projection already loses unit resolution beyond
2^24, so an exact world-space result at extreme ratios is not guaranteed.
The separate Metal source retains its native remainder operation.

In `vortex_scene_residency`, the 9 × 9 regional view projects pixels (7,3)
and (7,5) to Y = −3. The 13 × 11 tile repeats every four units, giving
`floor(−3 × 11 / 4) = −9` and row 2. DXC lowered HLSL `fmod` to division,
signed fractional extraction and multiplication. A diagnostic readback on
D3D12 returned `0x3ffffff8` (1.9999990463) after sign correction at both
pixels, truncating to row 1. Rounding fixes that pair but still selects row
3 for the exactly representable index −8,650,748 whose remainder is 4.
The regression compares all RGBA channels with CPU for both cases and
also exercises large camera translations, lit global surfaces and fisheye.

Windows x64, MSVC 19.52, GeForce RTX 4080, SDL 3.4.22. The strict residency
comparison passed with D3D12 and Vulkan. A local offscreen run of the
`--verify-planes` demo used the same four poses and sizes listed above.
The original D3D12 shader failed its first comparison with 592,076 differing
pixels. Both revised backends reported 20, 47, 62 and 5 differences
respectively, all within the demo's existing projected boundary checks.
Coverage and wall pixels agreed. These non-cardinal poses exercise a
different precision contract from the exact residency test.

## Prepared horizontal spans

Initialize a separate gpu::Planes owner with initializeHorizontalSpans. Submit HorizontalSpan records in painter's order using prepareHorizontalSpans. Rectangle coordinates address a persistent gpu::Materials atlas. Signed 16.16 UVs are relative to the supplied screen origin and wrap modulo 2^32 before extracting the integer texel and repeating within the tile. Clipping preserves this origin. An optional alternate rectangle uses its own UV progression when the primary texel has zero alpha. To retain an indexed mask through palette conversion, encode it explicitly in the atlas alpha channel. An empty alternate leaves all four primary channels intact.

Upload outside the render pass, then call drawHorizontalSpans with the same atlas binding. Use a matching viewport and a linear RGBA8 target without depth; load existing color to preserve untouched pixels. Upload buffers persist across frames. The native GPU equivalence test is vortex_gpu_horizontal_spans.

The HLSL path takes unsigned remainders of the magnitudes of the signed
integer parts, then reflects nonzero results for negative coordinates.
The full signed 16.16 domain fits this calculation. In frame 0 of
`vortex_gpu_horizontal_spans`, pixel (41,8) selects alternate coordinates
(53,−31) in a 7 × 5 tile at (9,1). The old signed remainder sequence
compiled to SPIR-V `OpSRem` and sampled (13,1) on the Windows Vulkan device.
The corrected shader samples (13,5), matching D3D12 and the independent CPU
reference. Both backends passed all three frames including span reordering
and clearing.

## Bounded RGB planes

Pass the same prepared `planes::RegionLayer` used by CPU to
`SceneMaterials::renderCatalogWithRegions(scene, view, style, walls, layer, post)`.
Use a null global plane bank and a finite positive repeat period. Each selected
face has one floor and ceiling pair in publication order, including faces with
interior components. Empty selections preserve the two background colors,
walls and sprites. See [regional rendering](rendering.md) for geometry,
boundary ownership, heights and incompatible horizontal decals.

For a custom wall resolver use `SceneMaterials::renderWithRegions(scene, view,
style, layer, post, sources)`. The optional vector of `planes::Surface`
declares additional resident wall and spare plane images or flat colors.
`renderSurfaces` accepts a single borrowed material pair for global planes.
At the lower level `SceneRenderer::renderWithRegions` takes the resident atlas,
wall resolver and context, layer and one validated pair of atlas slot indices
per face. The caller must match the slots to the published surfaces.
See `tests/vortex/scene_residency.cpp` for Metal readback cases.

Use on the device thread. Layer and view data are synchronous loans.
Unbanked images are keyed by address, flat colors by RGB. Keep their contents
stable and invalidate before reusing a key for changed data or retiring a
catalog. Bank slots retain generation and patch tracking. A missing slot
triggers transactional atlas replacement. On failure check SDL_GetError,
discard the frame and retry after correcting the source. Device resources
survive submission through SDL's deferred release. Destroy consumers of the
borrowed color target before resize or destruction and retire scene and atlas
before the device.

Render computes pixel-center intervals once per projected row, splitting
them at lighting changes. Disjoint spans can be grouped by resident tile
across faces and rows. The same RGB pipeline consumes at most 120 runs per
draw, including a partial final batch. It samples absolute screen positions
with the global UV phase and D32 depth convention. There is no region ID
texture, polygon shader or extra scene pass. The existing float UV and depth
precision limits still apply. The linear atlas must fit device dimensions.
