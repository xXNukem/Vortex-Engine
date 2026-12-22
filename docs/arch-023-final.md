# ARCH-023 consolidation

## Producer and host identity

The installed source manifest uses LF on every host so its bytes match the string used to calculate the fingerprint. Product recording passes the identity through a generated file per target and configuration. This preserves literal pipe separators through nested Windows command shells, including Ninja post-build steps.

Vortex::Core carries VORTEX_SOURCE_FINGERPRINT, VORTEX_VARIANT and VORTEX_TOOLCHAIN for source and installed builds. Use `vortex_identity(source variant)` in a provider or tool after selecting Core. The sorted SHA-256 manifest covers public headers, implementation, shaders, package scripts, the root build definition and the normative contract. A build tree also produces the manifest with VORTEX_INSTALL disabled. The hash identifies the input set, independently of a Git revision or checkout location.

The variant records project version, API and ABI generations, target platform, architecture, pointer width, compiler, selected ABI switches and engine features. ARCH-023 started the compatibility record at API 1 and ABI 2. The current build declares API 2 and ABI 5 in the root CMake file. Increment the ABI generation on incompatible layout changes. Never infer an earlier binary's origin from its name. Rebuild all static consumers together. A CPU host can choose CPU from a GPU-capable SDK. The producer's capability bits describe the SDK.

Each installed static library has an adjacent .identity file with configuration, source, variant and archive SHA-256. Keep these records with the libraries when moving the prefix. `vortex_record_product(target dependencies...)` records local outputs and the named link inputs. Select dependencies using actual targets. A path embedded by a product to launch its own runtime remains the responsibility of that product.

Call `vortex_export_level_provider` as in examples/inspect. Build the default target or the provider's _binding target after rebuilding any of its dependencies. Use `vortex_import_level_provider("${binding}")` on trusted local descriptor files before `vortex_bind_level_providers`. Keep the .sha256 file beside each binding and preserve archive paths relative to it. Missing identity, edits, stale archives, source or toolchain mismatches and variant or configuration mismatches are errors. Select the corresponding binding for each IDE configuration. The registry also guards configuration at compile time. These checks detect mixed build products. They do not authenticate third-party CMake code or capture arbitrary user ABI flags.

## Effects and lifetimes

One simulation owner mutates System between frames. Complete worker jobs and retire any borrowed publication before clearing its pool. Limits are per system. For example, the following reserves the particle share first, bounds paint by both the caller's tile quota and its atlas, and rejects excess new tiles in stable submission order.

```cpp
vortex::effects::Limits limits{256, 512, true, 2048};
limits.maxPayloadBytes = 32u * 1024u * 1024u;
limits.atlasTiles = 2048;
vortex::effects::System system(limits);
const auto budget = system.limits();
const auto usage = system.statistics();
```

A zero maxPaintTiles inherits maxDecals for source compatibility. Set atlasTiles to zero to disable paint, or use a zero byte quota to disable the pool. Without accumulation, overflow selects retireOldest or reject for individual marks. With accumulation, the tile is the persistent mark. Each admitted tile has one stable index. New coverage on an existing surface tile reuses its layer and increments its revision even at capacity. No deferred deposits or secondary bursts accumulate. Set ContactProfile::maxSecondaryPerStep to bound accepted children per source step and give each distinct secondary pool its own particle quota.

Statistics reports live and peak counts and logical bytes for particles, decals and stain layers, plus saturation, retirement and repaint counters. It excludes allocator slack, hash nodes, shared ownership metadata, publications retained by callers and graphics resources. SurfaceEffects::stats reports occupied atlas bytes, resident tiles, transfer deltas and device buffer capacities. Size a Perspective PaintAtlas from the effective tile limit, accounting for the existing catalog. Its reset is a level boundary. In Classic, submit the complete ordered list after attachment updates. Clear SurfaceEffects on device or level teardown. A replaced or shortened publication releases stale slots. A stable publication updates dirty texels only. The GPU device must outlive the renderer. Clear the CPU system on level replacement to reset its counters, spatial index and seed sequence. Clearing vectors may retain reusable capacity.

## Frame diagnostics

Compare the physical scene backend, camera height at projection time, simulation tick, logical image and destination rectangle before examining a screenshot. The SDL draw boundary rounds fitted extents once and places an odd leftover pixel at the right or bottom. Plane sampling keeps the common denominator through the texel decision and tests the residual against the nearest edge. Non-cardinal directions can still round to a different cell in binary32. The classic wall path multiplies by a binary32 attenuation factor before integer truncation. Fractional light gain retains its fixed-point rule.

`composeKeyed` processes equal-size 32-bit buffers in a single traversal. A zero value or the current key reveals that layer's backing pixel. Test the resulting value again at the next layer. Supply a linear subrange for partial updates. Inputs cannot alias the output. The host chooses keys, order and artwork.

For an isolated TrialSession capture, an optional empty receipt file requests a canonical received file containing the decoded inputs. The runtime writes it before Ready. It carries no gameplay policy. Compare every field and the effective native pose separately.

Regression coverage includes presentation_sdl, scene_residency, core_geometry, overlay_frame, particle_profiles, paint_atlas_v9 and the independent inspector. Exercise CPU without SDL, Metal with validation, optional FM, relocated prefixes and malformed provider bindings separately. A window renderer alone does not establish hardware scene execution.
