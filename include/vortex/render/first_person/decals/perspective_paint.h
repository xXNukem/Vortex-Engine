#pragma once

#include <vortex/effects/decal.h>
#include <vortex/render/first_person/decals/decal_material.h>
#include <vortex/render/first_person/perspective.h>

#include <memory>
#include <initializer_list>
#include <vector>

namespace vortex::perspective {
// Optional host clip test at a painted texel centre. For attached tiles use
// local offsets from restPoint. Static tiles also supply the world position.
// The mask must be stable in the tile frame until the next reset.
using PaintClip = bool (*)(const void*, const effects::Decal&, Vector, double, double);

// Optional live rectangle in tile UVs, re-evaluated for each visible tile.
// V increases upward on walls. A collapsed rectangle hides the tile.
// Use for retracting or moving receivers without re-uploading their ink.
struct PaintWindow { double u0{}, v0{}, u1=1, v1=1; };
using PaintCrop = PaintWindow (*)(const void*, const effects::Decal&);

// Reserve once after static catalog construction. Advance the host's normal
// image revision on reset. A single simulation/render owner calls append
// once per frame before rendering. No retained references to the input batch
// or callbacks. Invisible tiles keep their slots. Emission order is stable.
// Paint uses straight alpha. Submit after opaque and masked receivers.
class PaintAtlas {
public:
    void reset(Catalog&, std::size_t capacity, std::vector<decals::Material>);
    void append(Catalog&, Batch&, const std::vector<effects::Decal>&, const Camera&,
                PaintClip clip = nullptr, const void* context = nullptr, PaintCrop crop = nullptr);
    struct Window {
        PaintCrop crop;
        const void* context;
    };
    // Emit in window order, then mark order, publishing all dirty tiles once.
    // The mask and clipContext are shared across windows. A null crop selects
    // the whole receiver. Callbacks are synchronous and borrow their context.
    // See tests/vortex/stepped_column.cpp for disjoint and overlapping windows.
    void appendWindows(Catalog&, Batch&, const std::vector<effects::Decal>&, const Camera&,
                       std::initializer_list<Window>, PaintClip clip = nullptr,
                       const void* clipContext = nullptr);
private:
    struct Slot {
        std::weak_ptr<effects::StainLayer> source;
        std::uint64_t revision{};
        bool empty = true;
    };
    std::vector<Slot> slots_;
    std::vector<decals::Material> materials_;
    std::size_t first_{};
};
} // namespace vortex::perspective
