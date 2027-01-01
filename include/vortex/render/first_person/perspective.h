#pragma once
#include "vortex/core/geometry/spatial.h"
#include <algorithm>
#include "vortex/core/graphics/texture.h"

namespace vortex::lighting { struct Map; }
namespace vortex::first_person { class RenderWorkers; }
namespace vortex::perspective {
using spatial::Vector;
struct Camera {
    Vector eye,forward,right,up;
    double width,height,focal;
    static constexpr double nearDepth=.025;
    // Radians, positive pitch looks up. Canvas coordinates start at top left.
    Camera(Vector position,double yaw,double pitch,double w,double h,double focalPixels);
    Vector project(Vector point) const; // z is signed depth. Ignore xy behind near.
    spatial::Ray ray(Point canvas) const;
};
struct Vertex { Vector position; double u{},v{},s{},t{}; };
struct Tile { std::uint32_t start{},width{},height{}; }; // Width zero denotes solid RGBA8888 in start.
struct Catalog {
    std::vector<std::uint32_t> rgba;
    // Optional dirty word ranges for overwriting reserved tiles in place.
    // Replace ranges and increment once per published update. Missing a
    // revision causes a full upload. Normal append/reset uses images as usual.
    struct Range { std::size_t start, end; };
    std::vector<Range> patches{};
    std::uint64_t patchRevision{};
    // First catalog word containing straight-alpha surface overlays. Draw
    // these after their opaque receivers. The default retains binary masks.
    std::uint32_t overlayStart = UINT32_MAX;
    // Bump after changing only the tile descriptors of a published batch.
    std::uint64_t selectionRevision{};
    // Optional repeat-nearest convention shared by tracing, CPU and GPU.
    // Round fractional texel coordinates to 12 bits before choosing the
    // texel. Exact boundaries belong to the next texel, including wrap.
    bool fixedTexel12{};
    Tile append(const Texture&,const std::vector<std::uint8_t>& mask={});
    // Mask RGB independently of opacity for inspecting selected texels.
    // Null selects all. An empty selection selects black. An empty opacity mask means opaque.
    Tile appendSelection(const Texture&, const std::vector<std::uint8_t>& opacity,
                         const std::vector<std::uint8_t>* selected);
    std::uint32_t sample(Tile,double u,double v) const;
};
struct Quad {
    std::array<Vertex,4> corners; // convex CCW, repeating normalized UV
    Tile tile;
    std::uint32_t tag{}; // user-defined identity, zero reserved for no tint
    // Depth test only. Keep positions, projection, UV and pick points intact.
    std::uint16_t layer{};
    float depthScale() const { return 1.f-float(layer)*0x1p-18f; }
};
// World position at normalized receiver coordinates (not texture UV).
// Use the same 0-2 triangle diagonal as the CPU/GPU rasterizers and Field.
inline Vector point(const Quad& q, double u, double v) {
    const auto& c = q.corners;
    const auto a = c[0].position * (1 - std::max(u, v)) + c[2].position * std::min(u, v);
    return u > v ? a + c[1].position * (u - v) : a + c[3].position * (v - u);
}
using Batch=std::vector<Quad>;
struct Hit {
    double depth;
    Vector position;
    std::size_t index;
    double orderDepth;
    std::uint32_t rgba{}; // Sampled material before lighting or selection tint.
};
// Set deterministic tie order for parallel quads in [first,end). Normal
// must be unit length. Caller owns reusable scratch, one per concurrent call.
class ParallelLayers {
    struct Entry { double plane; std::size_t index; };
    std::vector<Entry> scratch_;
public:
    void assign(Batch&,std::size_t first,Vector normal);
};
struct Tint { std::uint32_t hover{},selected{}; const lighting::Map* lighting{}; };
// Append in submission order, then stable-sort by orderDepth across batches if
// required. The same near plane, winding and alpha test apply to rasterization.
void trace(const Batch&,const Catalog&,spatial::Ray,std::vector<Hit>&);
struct Frame {
    std::vector<std::uint32_t> rgba;
    std::vector<double> depth;
    // Synchronous. Positive integral dimensions up to 16384, finite data,
    // tiles from this catalog. Read-only inputs may be shared across threads.
    bool render(const Camera&,const Catalog&,const Batch&,const Batch&,Tint={},first_person::RenderWorkers* workers=nullptr);
private:
    struct Triangle { Vertex a,b,c; Tile tile; std::uint32_t tag; float depthScale; std::size_t index; };
    std::vector<Triangle> triangles_;
};
}
