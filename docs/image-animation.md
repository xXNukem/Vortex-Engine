# Image sequences in Vortex

The Core API lives in `<vortex/core/animation.h>`. It uses C++17 and depends only on portable facilities. Owners supply images, clocks and the rules that choose a clip. A frame stores a raw image handle and a positive duration in microseconds. Handle zero is legal. Referencing an image used by another clip only reads its pixels. There is no recursive evaluation.

## Minimal consumer

```cpp
#include <vortex/core/animation.h>
#include <memory>

namespace a = vortex::animation;
void advance() {
    a::Options options;
    options.mode = a::Mode::pingPong;
    options.speed = 1.25;
    std::vector<a::Frame> frames{{7, a::interval(10)}, {9, 250000}, {7, 50000}};
    const auto clip = std::make_shared<const a::Clip>(frames, options);
    a::Player left(*clip);
    a::Player right(*clip, a::phaseFor(7, 42));
    left.advance(1.0 / 18);
    right.pause();
    right.select(1);
    right.step(true);
    right.seek(.5);
    right.play();
    right.restart();
    auto sample = left.current();
    (void)sample.image;
}
```

[External C++17 test](../examples/inspect/playback.cpp) binds a fixed surface and sprite to a shared clip with separate phases. Build the examples against an installed SDK with `cmake -S examples/inspect -B build/client -DCMAKE_PREFIX_PATH=<prefix>`, build that directory and run CTest there. Rebuild consumers and descriptors together for API 2, ABI 3. Source identity covers the new public headers.

## Clock and ownership

* A Clip compiles a traversal and cumulative end times. Valid lengths are 1 through 65,536. A singleton is static. A null duration, negative elapsed time, non-finite value or invalid index is an error. `interval(fps)` rounds a uniform rate in the range 0.001 to 1,000,000 to whole microseconds. Per-frame durations are authoritative thereafter.
* `duration()` is the unscaled traversal length in seconds. Speed multiplies elapsed seconds and ranges from 0 to 10,000. Zero freezes playback. Intervals include their lower bound. Sampling uses binary search and stabilizes floating-point boundaries to a nanosecond. Large jumps use direct modulo or clamping. For clocks with long epochs or counter wrap use `tickFrame(tick, count, period, initial, reverse)` with explicit unsigned ticks. IEEE doubles cannot recover precision already lost by the caller.
* Loop repeats. Once holds the last image after its full duration and sets `complete`. Ping-pong traverses 0,1,2,1 for three images. Random repeats a seeded permutation without replacement, so seeking has no RNG side effects. Reverse changes the traversal. Start is a zero-based position along that traversal. Initial phase and instance offset are specified in turns. `seek` takes absolute normalized traversal progress and preserves the endpoint. `select` and `step` operate in authored image order. Manual is externally driven and ignores elapsed time. The selected image is discrete. Only time and progress are continuous.
* Use `clip.sample(seconds, offset)` for a shared epoch. `phaseFor(seed, stableInstanceId)` produces repeatable independent offsets. A Player borrows a longer-lived immutable Clip and owns a mutable compensated clock. Keep it on the simulation thread. Restart restores the initial configuration, including autoplay. On replacement, rebind a player and explicitly seek to the previous progress if desired. Direct selection can be queried through `current()`, including image, ordinal, progress, direction and completion. Pausing never changes the clip.
* `direction(turns, count)` selects the nearest uniformly spaced orientation. Define axis and winding at the adapter. `progressFrame(fraction, count)` divides travel into equal bins with an inclusive final endpoint. Mechanisms decide motion, dwell time, obstruction, disappearance and collision. A visual sequence never writes a mechanism.

## Publication

A portable `world::Level` may publish `animations` keyed by material index. Its frame handles are zero-based material indices in that same level. Keep table decoding, event triggers, damage, AI, palette programs and native clocks in the consumer. Only publish an automatic cycle where a slot has an unambiguous meaning.

For Classic, resolve immutable samples before submitting the scene. Bind their raw texture, sprite slot and coverage to the regular wall, plane, moving-surface and sprite interfaces. Keep the original UV period, anchor, palette and world extent. Keep the catalog alive until all RenderWorkers and device submissions are finished. A consumer using indexed patches can use just the integer selector.

For Perspective, append each raw image to the Catalog once. A `Track` pairs a shared Clip with matching resident Tile descriptors, phase, cutout flag and optional emitter ID. Set cutout if any frame affects coverage. Use positive track keys. `AnimationBatch::bind` groups fixed and moving indices. Bind again after replacing topology or a track. A transient control alias can group opaque and masked variants for scrubbing. `publish` writes changed tiles and increments selectionRevision before lighting, tracing or rendering. It reports possible mask changes. Do not mutate batches while workers are reading. The exported Scene handles these steps through bind, sync and illuminate, including unlit scenes. Call sampleAnimations if bypassing illuminate.

A normalized emitter cycle can drive traversal instead of the elapsed clock. Start and phase still apply. The emitter retains its own curve, intensity and birth. No emitter is inferred from an image. Cutout changes refresh blocker signatures, retaining the fixed acceleration structure and reusing unaffected light contributions. Color-only changes do not advance the occluder stamp.

The hardware renderer retains pixel and geometry buffers. It publishes the small tile-and-tag stream for a changed batch revision. This stream is contiguous for the batch, including unchanged entries. Check `Perspective::uploads()` to distinguish binding traffic from catalog and geometry uploads. CPU and GPU use identical preselected handles. Different image sizes preserve normalized UVs and the geometry supplied by the caller. Keep a common sprite canvas and pivot or supply explicit placement rules in your adapter.

## Regression and profiling

Run `vortex_animation` and the external playback test. Include exact interval boundaries and 18, 30, 60, 120, 144 and 240 Hz. Compare a timed frame to a separately prepared static scene at the same sample. For throughput, warm the resources first and separate selection, device completion and presentation. Report unique images, distinct clips and independent clocks separately. A device window alone cannot establish that the scene used hardware.
