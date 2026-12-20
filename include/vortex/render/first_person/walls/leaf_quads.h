#pragma once
#include <vortex/render/first_person/perspective.h>
#include <vortex/render/first_person/walls/leaf_faces.h>

namespace vortex::perspective {
// Pure adapters. Tile and tag are chosen by the consumer. No retained view.
// Corner order follows the CCW convention of Quad. See tests/vortex/leaf_faces.cpp.
inline Quad leafQuad(const first_person::LeafWall& f, Tile tile, std::uint32_t tag) {
    using spatial::at;
    return {{Vertex{at(f.a, f.bottom), f.u, f.v + f.dv}, Vertex{at(f.b, f.bottom), f.u + f.du, f.v + f.dv},
             Vertex{at(f.b, f.top), f.u + f.du, f.v}, Vertex{at(f.a, f.top), f.u, f.v}},
            tile,
            tag};
}
inline Quad leafQuad(const first_person::LeafCap& f, Tile tile, std::uint32_t tag) {
    Quad q{{}, tile, tag};
    for (int j = 0; j < 4; ++j) {
        const int k = f.side == first_person::LeafSide::top ? 3 - j : j;
        q.corners[j] = {spatial::at(f.ring[k], f.z), k == 1 || k == 2 ? f.endU : f.u,
                        f.v + (k < 2 ? f.dv : 0)};
    }
    return q;
}
}

namespace vortex::perspective {
// Emit all selectable faces in stable pose order. Binding returns tile and tag.
// No borrowed data survives the call. Serialize appends to the same batch.
template <class Bind>
void appendLeaves(Batch& batch, const world::Pose& pose, first_person::LeafUV uv, Bind bind) {
    const auto emit = [&](const auto& face) {
        const auto binding = bind(face.part, face.side, first_person::materialSlot(face.side));
        batch.push_back(leafQuad(face, binding.first, binding.second));
    };
    first_person::visitLeafFaces(pose, uv, emit, emit);
}
}
