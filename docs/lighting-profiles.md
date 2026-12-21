# Lighting snapshots and authoring profiles

This optional extension to [ARCH-022](arch-022.md) lets a provider describe its initial lights to a tool and consume changes in an independent application. The existing `LevelSource::lighting()` describes native exposure conversion for temporary trials. Its scalar grid cannot represent coloured lamps, stable identities, animation keys or material response. A full authoring document also carries assets and geometry. A reusable override only needs records that differ from a compatible source.

## Ownership and reuse

| Owner | Decision | Contract |
|---|---|---|
| Core | REUSE | [Light, Animation and Response](../include/vortex/core/graphics/light.h) remain the value types consumed by [Field](lighting.md). Environment moved to the same header so providers can describe cells without a renderer dependency. |
| World in Core | EXTEND | [Level](../include/vortex/world/level.h) appends optional `lighting`. Image appends an optional row-major byte mask `emission`. A nonzero entry selects the original colour for self-emission. Opacity still wins. The mask creates no additional sources. |
| World in Core | NEW | [LightingSnapshot](../include/vortex/world/lighting_snapshot.h) owns its entire state. [Profile I/O](../include/vortex/world/lighting_profile.h) validates a sparse override and returns a value. Both are header-only C++17. |
| Provider and clients | INTEGRATE | The source assigns stable IDs and translates native states. The host edits a copy. The consumer binds changes to its live state and submits the same Field inputs to its normal renderers. No editor, backend or game library is required by the codec. |

This preserves the owner and dependency directions in [ARCH-013 and ARCH-014](architecture-contract.md#arch-013--mandatory-ownership-review-before-and-after-implementation). Providers can leave both new fields empty. The trial format and exposure path are unchanged. Public aggregate layouts changed. Rebuild a provider and its hosts against the same source fingerprint and toolchain before combining archives.

## Publication

Call `world::inspect` on the provider's owner thread. [Validation](../include/vortex/world/level_validation.h) checks masks and material indices. `validateLighting` checks identity, unique nonzero lamp IDs, labels, light and curve domains, environment cells, settings and responses. It throws `std::invalid_argument`. Keep the prior snapshot on error. Readers may share a const snapshot after publication. The provider may be released.

* Use three opaque UTF-8 keys for provider, level and revision. Change revision when the source mapping, compatible art or defaults change. Use nonzero 64-bit IDs that survive reload, including reservations for sources absent at time zero. Labels are optional display metadata.
* Positions, radii, dimensions and material range use native Level units. Yaw runs from +X towards +Y. Angles are radians, time is in local seconds and RGB coefficients are normalized. Apply scale and axis conversion to **both** geometry and lights, including the environment origin, row order and incidence. Undo the transformation before exporting.
* Publish the environment as an owned cell array with row-major indexing and positive pitch and rise. Empty dimensions and storage mean absent. Mirror its sky, bounce and occlusion in `controls`. Use `controls` to edit those globals, the ambient RGB and attenuation. The grid belongs to the source. The file never carries its cell data.
* The keys of `materials` index `Level::materials` and define which response slots may be edited. A response's `self` lights that surface. Its `emission` makes Field generate sources for participating faces. Leave it zero for a mask with a separately authored lamp unless additional lighting is intended.

## Applying a profile

```cpp
#include <vortex/world/lighting_profile.h>
namespace w = vortex::world;

w::LightingSnapshot adjust(const w::LightingSnapshot& base) {
    auto edited = base;
    edited.lights.at(0).radius *= 1.25;
    edited.controls.sky = {.2f, .35f, .5f};
    w::writeLightingProfile("room.vlight", base, edited);
    w::LightingChanges changed;
    return w::readLightingProfile("room.vlight", base, &changed);
}
```

The example requires one editable lamp with sufficient radius headroom. The optional change index lists edited and added light IDs and material slots. The returned array keeps the original order and appends additions. The input and the index supplied by the caller stay unchanged on malformed data. Read before publication, outside the draw loop. Provide a single writer per destination and serialize access with readers. Independent snapshots and paths share no mutable state.

`VortexLight1` is whitespace-delimited text in the classic locale. The header carries the three quoted identity strings. The codec writes floating-point values with round-trip precision and uses the same canonical field order to detect edits and transfer records. Use the public writer to export. The file ends with `end`.

| Record | Semantics |
|---|---|
| `controls` | At most one global block. Reading also mirrors the sky and transport controls into Environment and advances its revision. |
| `replace` | Complete light including geometry, state, time domain and tracks for a known base ID. Omitting a base lamp from the edited array disables it. |
| `add` | Complete light with a new ID. Additions are written in ID order. |
| `label` | Light ID followed by a quoted name. Omit to keep the previous label or supply an empty name to clear its text. |
| `material` | Existing slot and complete response. Missing entries retain their base values. |

Reject unknown or duplicate records, invalid references, trailing data, truncation, incompatible identity, more than 4096 keys per track or files larger than 16 MiB. File and format errors propagate as `std::runtime_error`. The writer requires a `.vlight` destination, stages a closed file under a private sibling directory and publishes by rename. Existing staging directories block that write. The operation has no power-loss durability guarantee. No pixel, geometry, live clock, script or attachment data travels in the file. The revision is a compatibility check.

Work scales with the source arrays and keyed lookups during import and export. Consumers can retain only the changed entries and pass actual lamps, surface responses and the environment to normal field updates. The caller must handle renderer-specific limits separately from profile validation.

## Independent check

Install the SDK as in [integration](integration.md) and build [examples/inspect](../examples/inspect/profile.cpp) with the installed package. The `independent_lighting_profile` test links only Core and needs no external resources. It exercises sparse and repeated writes, animation and label round trips, controls, material transmission, identity mismatch, malformed files, duplicate IDs and a preserved destination after validation failure.

```sh
cmake -S examples/inspect -B build/inspect -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$prefix"
cmake --build build/inspect
ctest --test-dir build/inspect -R independent_lighting_profile --output-on-failure
```
