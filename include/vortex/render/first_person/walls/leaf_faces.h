#pragma once
#include <vortex/world/mechanism.h>
#include <array>
#include <cmath>
#include <cstddef>

namespace vortex::first_person {

// Pose-relative identity. The two edges can share one material but keep
// separate identities for contacts. The application supplies the door ID.
using world::LeafSide;
// End faces have independent identity but use the same material slot.
constexpr unsigned materialSlot(LeafSide side) {
    return side == LeafSide::endB ? 2 : unsigned(side) - (side > LeafSide::endB);
}
struct LeafUV {
    double repeatU = 1, repeatV = 1, offsetU = 0, offsetV = 0;
    bool mirror = false;
};
struct LeafWall {
    std::size_t part;
    LeafSide side;
    Point a, b;
    double bottom, top, u, du, v, dv;
};
struct LeafCap {
    std::size_t part;
    LeafSide side;
    std::array<Point, 4> ring;
    Point normal;
    double length, thickness, z, u, du, v, dv;
    // Keep the original grouping of operations for the far endpoint in
    // Perspective. Reconstructing it with u + du may round differently.
    double endU;
};

// Valid pose from world::pose and finite normalized texture mapping.
// World-space positions, absolute Z. Both visitors are synchronous, have
// no ownership of inputs and may copy the results. No view culling here.
// Reentrant with independent visitors. See tests/vortex/leaf_faces.cpp.
template <class WallVisitor, class CapVisitor>
void visitLeafFaces(const world::Pose& pose, const LeafUV& uv, WallVisitor&& wall, CapVisitor&& cap) {
    const double du = uv.mirror ? -uv.repeatU : uv.repeatU;
    const double u = uv.offsetU + (uv.mirror ? 1 : 0);
    for (std::size_t i = 0; i < pose.count; ++i) {
        const auto& leaf = pose.parts[i];
        const auto ring = leaf.corners();
        const auto emit = [&](LeafSide side, double start, double span) {
            const auto edge = world::leafEdge(ring, side);
            wall(LeafWall{i, side, edge.a, edge.b, leaf.bottom, leaf.top, u + du * start, du * span,
                          uv.offsetV + uv.repeatV * leaf.v, uv.repeatV * leaf.height});
        };
        emit(LeafSide::front, leaf.u, leaf.span);
        emit(LeafSide::back, 1 - leaf.u - leaf.span, leaf.span);
        if (!leaf.thickness) continue;
        emit(LeafSide::endA, 0, 1);
        emit(LeafSide::endB, 0, 1);
        const auto n = leaf.normal();
        const double length = std::hypot(leaf.line.a.x - leaf.line.b.x, leaf.line.a.y - leaf.line.b.y);
        for (auto side : {LeafSide::top, LeafSide::bottom})
            cap(LeafCap{i, side, ring, n, length, leaf.thickness,
                        side == LeafSide::top ? leaf.top : leaf.bottom, u + du * leaf.u, du * leaf.span,
                        uv.offsetV, uv.repeatV, u + du * (leaf.u + leaf.span)});
    }
}
}
