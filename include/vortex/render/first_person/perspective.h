#pragma once
#include "vortex/core/geometry/spatial.h"
#include "vortex/core/graphics/texture.h"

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
struct Vertex { Vector position; double u{},v{}; };
struct Tile { std::uint32_t start{},width{},height{}; }; // Width zero denotes solid RGBA8888 in start.
struct Catalog {
    std::vector<std::uint32_t> rgba;
    Tile append(const Texture&,const std::vector<std::uint8_t>& mask={});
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
using Batch=std::vector<Quad>;
struct Hit { double depth; Vector position; std::size_t index; double orderDepth; };
// Set deterministic tie order for parallel quads in [first,end). Normal
// must be unit length. Caller owns reusable scratch, one per concurrent call.
class ParallelLayers {
    struct Entry { double plane; std::size_t index; };
    std::vector<Entry> scratch_;
public:
    void assign(Batch&,std::size_t first,Vector normal);
};
struct Tint { std::uint32_t hover{},selected{}; };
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
    struct Triangle { Vertex a,b,c; Tile tile; std::uint32_t tag; float depthScale; };
    std::vector<Triangle> triangles_;
};
}
