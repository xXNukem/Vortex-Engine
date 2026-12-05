# VORTEX-GPU-007 — Fisheye and postprocessing

Use one render-thread-owned `gpu::Postprocess` per view. Its SDL GPU device must outlive it. Call `prepare(format, width, height, settings)` and check its result before recording. Render the complete scene into `sceneTarget(output)`, then call `composite(commands, output)` after ending the world pass. A subsequent render pass can load the output for HUD and menus. At strength zero the target is the caller's output and composite emits no commands. At positive strength the target is a reusable, sampleable color texture of matching format and dimensions. Postprocessing has no depth attachment and the normal path uses no framebuffer transfers, readbacks or waits.

The fragment shader uses the CPU half-pixel center, physical pixel aspect and strength in [0,1]. It evaluates the radial displacement with Q96 coefficients and rounds to a clamped integer source texel. The factor x(width−1−x) equals cx²−dx², with the corresponding factor for y. Corners are invariant. Exact half-texel cases can depend on intermediate binary64 rounding in the CPU expression. When size, physical aspect or positive strength changes, the CPU scans for ambiguous samples and stores their reference addresses in a sparse resident buffer. Only fragments near the rounding threshold consult it. No color values enter this buffer. Fixed settings reuse it across frames. Changing strength continuously incurs the configuration cost each time.

## Verification

Run the interactive demo with `--fisheye metal` or the verifier with `--verify-fisheye metal`. The latter runs under the existing VORTEX_TEST_GPU_EFFECTS CMake option. The world includes walls, modulated materials, planes, ordered sprites, moving particles and accumulated paint. The verifier compares the complete CPU scene, warps the actual GPU scene independently with the CPU reference, and uses unique source texels to expose coordinate errors even on uniform materials. A 5×3 case exercises exact half-texels at strength 0.625 and offsets of ±1e−12. Additional 181×397 and 511×113 cases exercise portrait and panoramic output. All coordinate and same-source image comparisons passed on Metal.

Full-scene differing pixel counts for strengths 0 / 0.2 / 0.625 / 1 were 12 / 10 / 11 / 9 at 1080p, 43 / 38 / 41 / 28 at 1440p, zero at 4K and four at 997×701. The differences are inherited GPU-003 plane samples. Applying the same warp to the same input was byte-exact.

## Measurements

The [16-case CSV](gpu-fisheye-benchmark.csv) contains median timings in milliseconds. Each case uses two warmups and 16 measurements. The verifier alternates the complete draw with an isolated warp, or with the direct GPU-006 draw at strength zero. Fenced times include recording, submission and completion. Metal System Trace device times span the first GPU stage start to the last stage end for each command buffer. CPU8 applies the existing hot CPU lookup with eight workers. Presentation and configuration are outside the draw timings.

At 4K, configuring a different positive strength took 10.36–11.49 ms; steady-state device time was 0.61 ms for the warp and 2.78 ms for the full scene. The direct and bypassed draws both took 2.18 ms. At 1080p short device traces showed more variation (1.057 ms bypassed versus 0.849 ms direct), although both recorded the same single scene pass and the fenced medians were 1.377 and 1.362 ms. This sample does not establish a timing equivalence margin at 1080p.

macOS/Metal was exercised. The DXIL and SPIR-V routes were not validated on Windows or Linux.
