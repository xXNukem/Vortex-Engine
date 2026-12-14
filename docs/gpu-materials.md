# GPU-005 materials and lighting

Build the standalone engine in Release with VORTEX_ENABLE_GPU enabled.
Run `vortex_gpu_demo --materials metal` for the moving scene or
`--verify-materials metal` for the twelve CPU/GPU comparisons.

## Material contract

Initialize gpu::Materials once with textured or flat SurfaceMaterial entries.
Initialization snapshots the RGB bytes into a linear RGBA8 atlas and creates
a nearest sampler. The material ID is the entry's index. wall() maps a local
column and tile() returns the stable base-material rectangle. Passing binding()
to both passes keeps wall and plane draws batched as before. A single resident
texel represents a flat material. An application can switch materials simply by
selecting another entry. The atlas and source colors are independent of any
future surface paint data.

| Surface | CPU reference | GPU behavior |
|---|---|---|
| Walls | wall_raster.cpp, distanceShade and rgbaPixel | Resolve textured or flat RGB, multiply each byte by the column attenuation, truncate and write opaque color. The retained shader uses float attenuation. |
| Floors and ceilings | plane_renderer.cpp, renderSpan | Repeat the selected base texture, preserve sampled RGB, write opaque color. |
| Sprites | sprite_renderer.cpp, raster | Sample resolved RGB; index zero discards the fragment. Other indices write opaque RGB under the ordered sprite depth rules. |

Wall attenuation is 0.2 + 0.8 / (1 + depth / 700), with projected depth clamped
to at least 0.01. The multiply and truncation were already in the wall fragment
shader. Planes and sprites have no distance modulation in the CPU renderer.
Hosts own any mapping from a game palette to Texture RGB. Sprite masks remain
in the separately owned GPU-004 bank. There is no lighting buffer, extra draw
or per-frame atlas upload.

## Prepared sample atlases

[PreparedSpanScene](../include/vortex/gpu/prepared_span_scene.h) packs repeating tiles and
linear blocks on the device thread. Adjacent tiles can share a rectangle when
dimensions, index storage, palette and translation are identical and either
the key rules match or the sole raw key is absent from every source pixel.
This covers paired opaque and masked materials in an indexed grid. A key
tested after translation cannot use the raw-index shortcut. Blocks retain
their own linear offsets. Logical handles survive packing, including empty
slots. A new replacement evaluates the source again. A failed transfer leaves
the previous catalog intact.

[IndexedGridScene::replace](../include/vortex/gpu/indexed_grid_scene.h)
accepts an optional changed slot. Supply the entire catalog as usual and
only give a slot when all other images and mapping policies are unchanged.
The scene expands the slot into the corresponding range of blocks, tiles and
resident translations. For a known range, `PreparedSpanScene::replaceMaterials`
checks the new layout against every current rectangle and linear offset.
A range crossing an alias boundary or a layout change triggers a full
replacement. Otherwise, a single copy pass uploads the affected samples,
splitting linear runs at atlas rows and writing shared tiles once. On error
retry from the last successful catalog. Draw descriptors remain valid after
a successful in-place update.

[Materials](../src/vortex/gpu/materials.cpp) uploads packed `0xRRGGBBAA`
words in RGBA byte order directly into the SDL transfer buffer. Only the
original packed vector and mapped upload storage coexist. The extra full
byte vector is unnecessary. The byte-oriented upload path still accepts
strided destinations with a tightly packed source rectangle.

With GPU enabled, `ctest -R vortex_scene_residency --output-on-failure`
exercises repetition, translated keying, palette changes, slot edits across
row boundaries, splitting and rejoining aliases and Metal readback.
The native shared-SDL fixture also checks the physical allocation and
retries a failed map after mutating the source.

## Fidelity

Tested on Apple M5, macOS, Metal, at 8, 32 and 128 sprites per size. The
oblique wall switches between the original patterned material and a flat
(253,129,17) material along its length. Both use the same projected depth.
The CPU comparison selects the original null-texture flat wall path.
The diagnostic checks the flat-wall samples against rgbaPixel separately
and checks final RGBA and D32 using the GPU-004 verifier.

| Drawable | Distinct visible flat red levels | Flat pixels checked at 128 sprites | Other differing pixels at 8 / 32 / 128 sprites |
|---|---:|---:|---:|
| 1920×1080 | 11 | 402,503 | 12 / 5 / 0 |
| 2560×1440 | 10 | 698,236 | 43 / 19 / 4 |
| 3840×2160 | 10 | 1,561,078 | 62 / 17 / 4 |
| 997×701 | 9 | 120,628 | 4 / 2 / 0 |

All flat material samples agreed exactly. There were zero shading, sprite,
coverage or D32 validation errors. The verifier accounted for each remaining
color difference by a neighboring UV texel. At 4K with 128 sprites, three
were plane samples and one was a textured wall sample. The comparison covers
the measured poses; float attenuation can differ from CPU double at a channel
truncation boundary.

## Comparison with GPU-004

Both Release executables ran the same **--verify-sprites metal** poses with
identical textured walls. Six pairs alternated launch order. Below are medians
of the six run means (eight timed iterations after warmup) at 128 sprites.
Prep includes raycasting and packing. Draw elapsed includes encoding,
submission and fence wait. The last two columns are actual render-command
hardware intervals from a separate Instruments trace containing both processes.

| Drawable | Prep 004 / 005 ms | Upload through fence 004 / 005 ms | Draw through fence 004 / 005 ms | GPU draw 004 ms | GPU draw 005 ms |
|---|---:|---:|---:|---:|---:|
| 1920×1080 | .158 / .159 | .316 / .301 | 1.863 / 1.805 | 2.132 | .459 |
| 2560×1440 | .200 / .208 | .345 / .341 | 2.892 / 2.886 | 2.015 | 3.808 |
| 3840×2160 | .358 / .353 | .336 / .349 | 3.158 / 2.903 | 1.848 | 1.858 |
| 997×701 | .083 / .092 | .220 / .318 | .574 / .713 | .172 | .176 |

Instruments recorded changing device performance states. The single trace has
large opposing swings at 1080p and 1440p; it cannot establish a controlled
hardware speedup or a zero-cost guarantee. At 4K the traced draws differed by
0.010 ms. The generated shader assets compared byte-for-byte, the same three
draws were submitted, and the per-frame byte counts matched. At 4K with 128
sprites the dynamic buffers used 82,360 wall bytes and 525,692 sprite bytes in
both builds. Additional material work consists of atlas creation at startup
and CPU material selection.

Validation suites passed on macOS: Vortex GPU 13/13, standalone Vortex with
GPU and SDL disabled 11/11, and consumer suite 57/57. Native Windows and Linux
execution remain outstanding. The vertically packed atlas must fit the device's
texture dimensions.
