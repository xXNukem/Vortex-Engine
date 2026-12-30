# GPU-004 sprites and transparency

## Reusing indexed images

Use `sprites::IndexedImageCache` when independent source frames or palettes can share equal-size image slots. The application keys each handle, selects the source and palette and calls beginFrame after the previous draw. The cache owns the Bank, protects slots used this frame and replaces the oldest matching slot via Bank::editImage. A handle carries a publication token so eviction or reset cannot alias new content. Resolve again after every beginFrame. Keep fixed slot identities for authored catalogs and use explicit Bank edits for changes to a known entry. See the leases case in `tests/vortex/scene_resources.cpp`.

GPU Sprites retains the depth ranks and allocates a masked row table only where a cutout could occlude a projected sprite passing the opaque column limit. Equal depths keep their normal tie handling. Wall impact queries and unbounded projections retain full coverage. The cutoutUploads and maskedWalls cases in `tests/vortex/scene_residency.cpp` verify payload size and pixels.

In elevated scenes sprites also test the accumulated D32 scene depth. See [variable-height regional scenes](variable-heights.md) for the public inputs, lifetime and tests.

Build the standalone engine in Release with VORTEX_ENABLE_GPU enabled.
Run `vortex_gpu_demo --sprites metal` for the moving scene and
`vortex_gpu_demo --verify-sprites metal` for the twelve image/depth comparisons.

## Ownership and composition

Initialize gpu::Sprites once with the swapchain format and an immutable sprites::Bank.
Initialize a new renderer to replace the bank. Images are packed in ordered columns in a
resident RGBA atlas. Long strips wrap at a target height derived from their area.
The atlas must fit device dimensions. The scene residency test checks sampling
and edits beyond the first column with more than 32768 source rows. The CPU index mask supplies alpha: zero discards the texel,
every other index writes opaque RGB. The CPU bank has no fractional-alpha material.

Request the optional wall-distance vector from Walls::prepare and pass it as the
sprite projection's columnDepthLimit. Submit the complete ordered instance list to
Sprites::prepare, upload before the render pass, then call draw after walls and planes.
One fullscreen draw resolves screen tiles of 32×32 pixels. Each fragment sees only
the tile's ordered candidate list. CPU preparation uses sprites::project and builds
two one-dimensional texel lookup tables per clipped instance, including flipped
anchors and logical size caps. Fragment coverage, mask sampling, composition and
depth updates run on the GPU. The transfer contains descriptors, axis tables, tile
lists and distances. Its size depends on projected extents and overlap.

Distances are ranked using their original double values before conversion to D32.
The shader keeps the opaque wall-column limit even outside its silhouette.
For [masked walls](gpu-walls.md#optional-masked-walls-on-cpu-and-gpu), the shader
and CPU impact probes initialize live depth from per-row ranks in the affected
columns. Holes retain the opaque column rank. Strict comparison preserves equal-depth input order. An eligible
overlay can replace color within the CPU tolerance of 1e-8 and retain the nearer
depth. For marked wall impacts, three CPU point probes replay preceding masked
instances at the anchor to estimate the inverse-depth slope. Per-column rank
intervals carry the CPU acceptance rule to the GPU.

The final pass explicitly resolves depth: planes contribute color but are absent
from Vortex CPU's sprite depth array. A surviving fragment stores the resolved
color and the nearest accepted distance as 1/(1+distance) in the shared D32
attachment. A discarded fragment leaves both attachments untouched. All mutually
occluding sprites must be in the same batch and bank. Additional arbitrary depth
writers outside the wall/plane contract require their own integration.

## Validation and timing

Apple M5, macOS, Metal, Release. One warmup and eight measured iterations at
each fixed pose and population. Prep is mean CPU time for the complete GPU
scene. Transfer and draw are median hardware intervals from Instruments Metal
System Trace, measured in a separate run. Transfer includes wall and sprite
buffers. Draw covers walls, planes and sprites. CPU8 is mean equivalent
RenderWorkers(8) time with prepared geometry. Presentation and diagnostic
readback are excluded. At 997×701 with 32 sprites, seven complete vertex and
fragment intervals were available.

| Drawable | Instances | Sprite upload bytes | Prep ms | GPU transfer ms | GPU draw ms | CPU8 ms |
|---|---:|---:|---:|---:|---:|---:|
|1920×1080|8|47,640|0.112|0.0069|0.995|1.977|
|1920×1080|32|79,772|0.105|0.0071|1.241|2.134|
|1920×1080|128|223,060|0.142|0.0106|2.124|2.191|
|2560×1440|8|72,388|0.119|0.0075|1.748|4.148|
|2560×1440|32|118,628|0.129|0.0083|2.230|4.313|
|2560×1440|128|312,924|0.179|0.0113|3.799|4.680|
|3840×2160|8|135,448|0.217|0.0056|2.120|8.104|
|3840×2160|32|209,544|0.207|0.0069|3.337|8.445|
|3840×2160|128|525,692|0.319|0.0124|3.852|9.529|
|997×701|8|22,704|0.061|0.0068|0.357|0.761|
|997×701|32|39,620|0.061|0.0067|0.459|0.780|
|997×701|128|118,020|0.063|0.0082|0.779|0.892|

The diagnostic compares every final RGBA pixel and D32 value. Visible sprite RGB,
alpha, coverage and encoded depth agreed exactly in all twelve cases. Untouched
plane D32 uses the GPU-003 float projection tolerance. The scenes include both
flips, asymmetric anchors, overlapping masks, size caps, viewport clipping,
an oblique wall impact, a near-coincident overlay and wall-column overhang.
With 128 sprites at 4K, 5,415,094 visible sprite pixels matched. The remaining
six differing pixels comprised three wall texture-row transitions and three
plane texel transitions. Across all scenes the existing verifier accounted for
each background difference. Color and depth reads occur only during verification.

Windows D3D12 and Vulkan await native shader compilation and execution. Atlas
size is limited by the device's maximum texture dimension. Tile-list traversal
cost grows with overlap.

### Tabulated sprite axes

For discrete projections, an instance may borrow two source-index vectors
through render. Keep them immutable and alive until all rendering calls
using the instance return. Their lengths give the full destination size.
Offsets start at the integer view centre, ignoring image anchors and world
size for placement. The world point still supplies depth and lighting.
Keep a valid positive height. Missing, empty or invalid axes, wall impacts
and size caps reject a tabulated instance. Both null axes keep the existing
projection. Rebuild consumers and libraries together after the layout change.

GridProjection computes an integer group coordinate and a bounded scale.
Its place method aligns the uncut rectangle before the usual coverage
test. groupedAxis expands groups within an image while preserving lane
order. CPU runs and GPU atlas preparation look up the same indices before
reflection. Clipping never resets either axis. See tests/vortex/sprite_sampling.cpp.
