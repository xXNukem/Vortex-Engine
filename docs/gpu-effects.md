# VORTEX-GPU-006 — Particles and persistent surface effects

ParticleSprites converts the existing particle visuals to GPU-004 sprite instances. Simulation, impact response, attachment and accumulation are shared with the CPU path. SurfaceEffects accepts the ordered decal list, material palette, view and wall-column depths. Prepare after updating surface poses, upload before drawing, and draw after opaque surfaces and before sprites. Clear the resident cache when replacing the scene.

The renderer draws projected decal bounds in instanced batches. Consecutive decals sharing a blend mode stay together, preserving the original order of straight-alpha masks and premultiplied accumulated layers. The shader applies wall-column occlusion and surface-facing rules without writing depth. Wall coordinates follow the attachment pose and distinguish its two faces. Integer-pair arithmetic resolves UV boundaries that single precision can round to the adjacent texel.

A separate draw keeps paint lookup out of clean-surface shaders and limits fragment work to projected marks. Direct material composition would need to associate ordered masks and posed layers with each surface. The earlier CPU diagnosis located most stable decal cost in rasterization and found no consistent whole-scene benefit from fusing plane paint. These results motivated the choice; there was no GPU benchmark of a fused implementation.

The GPU stores individual masks, indexed accumulated tiles and a separate material palette. Changed revisions trigger comparison against the retained texels and uploads of changed contiguous ranges. Updating one accumulated texel transfers eight bytes. A palette-only edit updates the changed material and transfers zero tile bytes. Geometric buffer growth amortizes allocation and copying. Memory follows resident tiles until clear. Preparation still inspects current decal metadata. Fragment work depends on visible coverage and overlap.

## Validation

Run the demo with `--effects metal` for interactive rendering or `--verify-effects metal` for deterministic offline readback. The latter covers moving particles, overlapping paint, partial opacity, both wall faces, oblique and moving geometry, mixed materials, palette changes and sprite composition. It compares final color and depth and independently composes CPU decals over the captured GPU base. The normal render loop does not read back.

| Resolution | Painted pixels checked | Effect oracle errors | Depth errors | Full image differing pixels |
|---|---:|---:|---:|---:|
| 1920×1080 | 318228 | 0 | 0 | 12 |
| 2560×1440 | 611230 | 0 | 0 | 43 |
| 3840×2160 | 7741440 | 0 | 0 | 0 |
| 997×701 | 166663 | 0 | 0 | 4 |

The full-image differences are inherited plane UV boundary samples. On the same base image the effect composition matched exactly. The incremental test separately verifies stable tiles, single-texel edits and palette updates.

## Reproducing the measurements

Build the Release GPU demo with VORTEX_TEST_GPU_EFFECTS enabled for the hardware CTest. Run `--bench-effects metal` and `--bench-effects-heavy metal` separately. The [measurements](gpu-effects-benchmark.csv) give milliseconds unless a column specifies bytes or counts. Each resolution includes 0, 50, 150, 500 and 1000 initial tiles. Modes 0 and 1 are sparse and dense stable scenes, mode 2 adds active impacts, and modes 3 and 4 increase emission on the 1000-tile scene. Projected counts include potentially occluded marks. Impacts can create additional tiles.

Each case uses 8 warmups and 128 samples for each of two runs. Offscreen total includes simulation, preparation, submission and fence completion. Presented time measures successive real SDL presents and includes compositor pacing. CPU8 is the median of eight complete CPU renders of the equivalent scene state, excluding simulation and presentation. Preparation includes particle gathering and the shared sprite batch. Dirty-update time measures CPU revision processing. Upload encode measures CPU command recording. Allocation columns for paint and sprites count requested device buffer or texture capacity. The Metal allocation sample covers the entire demo device on unified memory.

For device timings, record `--profile-effects metal` with the Metal System Trace template in Instruments. Export the metal-gpu-intervals and metal-current-allocated-size tables. This separate run fences uploads and draw commands independently, with one warmup and eight measured frames. Device draw spans first vertex start to last fragment end for the complete scene. Paint transfer spans the separate copy command, including changed projection data where applicable. These instrumented intervals do not represent presentation latency.

At 4K, adding 1000 dense stable tiles raised median hardware draw from 0.978 to 1.296 ms. Presented median stayed at 8.126 ms, while offscreen p99 rose from 4.077 to 4.530 ms. Stable cases transferred zero tile bytes at all three resolutions. The heavy impact scene (129 live particles peak) reached 6.652 ms offscreen median and 10.710 ms p99. Its median hardware draw was 1.502 ms and maximum sampled paint transfer was 0.020 ms. The full offscreen increase exceeds the draw increase. Impact spikes remain measurable. Sampled total Metal allocation at 4K was 120.6 MB clean and 137.4 MB with dense stable paint.

Validation is limited to the independent synthetic demo on macOS/Metal. Windows, Linux and gameplay integration remain unmeasured. Metal reports device allocations on unified memory. Short hardware traces characterize GPU execution separately from the longer frame-time distributions.
