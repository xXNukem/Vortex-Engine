# Moving geometry and doors

The portable API lives in `vortex::world` and uses `Vortex::Core`. Include
`vortex/world/mechanism.h` for one clock and analytic geometry or
`vortex/world/door_system.h` for multiple synchronized leaves. Existing
`OpeningPhases`, `OpeningGroups` and `SlidingOpening` retain their discrete
contracts. A byte clock, a sampled group and a real-time clock with a
fractional remainder have different endpoint semantics. A consumer chooses
the appropriate clock.

## Ownership and units

`Mechanism` describes a scalar motion. `Playback` holds the mutable phase,
target, pause flag, fraction and open dwell timer. The caller owns both,
chooses a simulation interval in seconds and serializes state changes.
Independent playback instances can advance concurrently. `advance` consumes
remaining time across an arrival, dwell and return. A caller can use this
clock with a different geometry function and a swept obstruction predicate.
The six phases are closed, opening, open, closing, locked and obstructed.

`Door` supplies an oriented segment in XY, increasing absolute bottom/top Z,
nonnegative thickness centered on the segment, and a motion. Positions and
distances use the same world units as the scene. The clock rates are fractions
of full travel per second. Maximum travel is in (0, 1]. Set the initial phase
and fraction together. Validate with `Door::valid()` before sampling. The
vertical limits match `VerticalRange`. Angles are in radians, positive from
+X towards +Y. A pivot of 0 is A, 1 is B.

| Motion | Geometry at fraction t |
| --- | --- |
| horizontal / vertical | Hide the part retracted into the positive jamb or lintel. Reverse chooses the other end. |
| splitHorizontal / splitVertical | Two equal leaves travel from the center to opposite ends. |
| hinge | Rotate the full segment about the interpolated pivot by t times the signed angle. |
| translation | Add t times the XY offset and Z lift. |
| sequence | Keep a full barrier until complete. Select a material with `frameIndex` over [0,1). |

A slide distance of zero derives the full travel per leaf. Explicit distance
uses world units and clips at the frame. `pose` is an allocation-free sample
of up to two leaves. Interpolate the fraction before sampling to preserve
hinge length. For rigid sweeps, `sweptContact` bounds midpoint displacement
by the arc or translation and subdivides uncertain intervals up to 16 times.
Unresolved near-tangencies count as contacts. Retracting leaves change
monotonically. Only extension can introduce contact. `overlaps` tests the
current slab against a vertical cylinder. `appendBarriers` appends edges
intersecting a given body height interval for swept movement and sliding.

## Commands and groups

```cpp
#include <vortex/world/door_system.h>
using namespace vortex::world;

Door door;
door.frame = {{0, 0}, {96, 0}};
door.motion = Motion::hinge;
door.thickness = 4;
DoorSystem doors;
if (doors.add(7, door)) {
    doors.request(7, Order::open, Trigger::manual);
    doors.advance(1.0 / 60, std::nullopt, {});
    const auto sample = pose(door, doors.state(7).fraction);
    // Consume this value before the next simulation step.
}
```

`add` copies a validated configuration and rejects duplicate IDs. Rebind
the system after configuration changes. First registration defines the
clock for a nonzero group. Every member contributes its geometry, trigger
range and obstacle tests. Group 0 runs independently. `leader` identifies
the owner. Query registered IDs only. Advance borrows optional actor and
other cylinders for the duration of the call and reports pose changes.
Proximity uses planar distance to the closed segment and vertical overlap.
`nearest` returns the closest manual candidate. Consumers can implement
their own reach or visibility policies with direct requests.

Manual, proximity and external triggers are individually enabled. Control
requests bypass trigger routing. Opening a locked or conditional mechanism
requires the caller to grant access explicitly. Condition strings are opaque.
A stopped motion retries from the last safe configuration. Reversal changes
the target for the next update. Ignore permits motion through obstacles.
Scrubbing with `seek` is an explicit pose override outside collision policy.

## Interchange and rendering

An ARCH-022 `Dynamic` may carry a validated `door` and an ordered `frames`
list of material indices. Its initial fraction matches the snapshot. Its
primary boundary and optional fragments describe the closed frame. Use
native coordinates and resource IDs throughout. Existing providers may
leave both additions empty. Consumers must rebuild against the same SDK
because the aggregate layouts changed.

For first-person rendering, retain a caller-owned `MovingSurfaces` from
`vortex/render/first_person/walls/moving_surfaces.h`. Clear and append sampled
poses for the same XY origin as the view. Provide front (right of A to B),
back, perimeter, top and bottom bindings in `LeafMaterials`. Positive repeats
up to 64 and normalized offsets apply before wrapping. U can be mirrored.
Bind via `MaskedWallLayer::moving`, using the usual wall material callback
and a binary mask for cutouts. Keep layer, textures and arrays stable through
the render call. The fixed wall set excludes the driven panels.

The shared contact traversal merges vertical bands, moving faces, clipped
cap samples and masked walls front to back per column. Opaque depth limits
the ray. Each horizontal cap uses the projected height plane intersected
with its oriented footprint. Covered rows leave disjoint runs, with holes
available to more distant geometry. CPU workers and GPU wall runs use the
same contact ordering and submit depth for partial sprite occlusion. GPU
execution uses existing texture residency, depth attachments and wall
shaders. No readback is needed for animation. Static grids and plane sets
survive motion. Overlay cost depends on visible faces, thickness, screen
coverage and the number of column candidates.

## Checks

Run `ctest --test-dir <build> -R 'mechanisms|opening|vertical_regions|world_queries'`.
The installed-package consumer in `examples/inspect` includes a typed
shutter alongside an untyped dynamic record. The downstream door preview
suite checks both backends, mask compositing, caps and partial travel.
