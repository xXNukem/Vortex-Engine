#pragma once

#include "vortex/core/graphics/indexed_radiance.h"
#include "vortex/render/first_person/raycast/raycast_geometry.h"
#include "vortex/render/lighting.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace vortex::first_person {
struct SpriteLayer;
// Full-height opaque segments, floor at 0, Z up. Construct once per static
// scene. update() takes the current moving segments and lights in world units.
// Borrow inputs only during each call. Attach to View::radiance after success,
// finish parallel readers before the next update. See tests/vortex/ray_lighting.cpp.
class RayLighting {
public:
    struct Options {
        // Opt into SpanLight's exposure response (128 = unit gain).
        // Without an ambient value, keep the additive response.
        std::optional<lighting::Color> ambient;
        // Stationary, full-height, two-sided blockers without visual receivers.
        std::vector<Segment> occluders;
    };
    RayLighting(const PreparedRayScene&, double height, double tileSize, double spacing);
    RayLighting(const PreparedRayScene&, double height, double tileSize, double spacing, const Options&);
    // Change the incident RGB floor for the next update, even with unchanged
    // sources. Call between draws. Keeps the selected response, geometry and
    // visibility cache. Throws invalid_argument for channels outside [0,1].
    void setAmbient(lighting::Color);
    // Replace the shadow-only sprite layers before update. Inputs are
    // borrowed for this call. Masks follow Bank image revisions. Two crossed
    // planes use world yaw, anchor, size and flips, never the camera.
    void setCasters(const SpriteLayer* layers, std::size_t count);
    // Nonzero peak threshold preserves authored plane texels under exposure.
    // Material response only, separate from incident light and cast shadows.
    void setPlaneEmission(bool ceiling, std::uint8_t peak) { emission_[ceiling] = peak; }
    unsigned planeEmission(bool ceiling) const { return emission_[ceiling]; }
    bool exposure() const { return exposure_; }
    std::uint32_t resolve(std::uint32_t rgba, std::uint32_t rgb) const {
        return apply(rgba, rgb | (exposure_ ? IndexedRadiance::modulation : 0u));
    }
    // Set sourcesUnchanged only when both geometry and evaluated energy of
    // every light are unchanged. Moving blockers are always checked.
    void update(const PreparedRayScene&, const std::vector<lighting::Light>&, double seconds,
                RenderWorkers* workers = nullptr, bool sourcesUnchanged = false);
    // Use this atlas for visibility queries on the published field.
    const perspective::Catalog& atlas() const { return atlas_; }
    const lighting::Field& field() const { return field_; }
    const lighting::Map& map() const { return field_.map(); }
    std::uint64_t identity() const { return identity_; }
    struct Grid {
        Point origin{};
        double pitch{};
        unsigned width{}, height{};
    };
    Grid grid() const { return grid_; }
    // Normalized coordinates on the camera side of the winning segment.
    // Elevation increases from 0 to 1. Prepared wall order must match update().
    struct Wall { unsigned face; double u; };
    Wall wall(const PreparedRayScene&, const RayHit&) const;
    std::uint32_t plane(double x, double y, bool ceiling) const;
    std::uint32_t point(double x, double y, double z) const;
    static std::uint32_t apply(std::uint32_t rgba, std::uint32_t rgb) {
        return rgb ? SpanLight{rgb, rgb}.apply(rgba, 0, 1) : rgba;
    }

private:
    Grid grid_;
    double height_;
    bool ready_{}, exposure_{};
    std::uint64_t identity_, revision_{1};
    struct Mask {
        perspective::Tile tile{};
        std::uint64_t revision{};
    };
    struct Caster {
        double x, y, top, width, height, yaw, anchor;
        bool flipX, flipY;
        perspective::Tile tile;
        bool operator==(const Caster&) const;
    };
    std::uint8_t emission_[2]{};
    bool castersChanged_{};
    std::vector<std::uint64_t> banks_;
    std::map<std::pair<std::uint64_t,std::size_t>,Mask> masks_;
    std::vector<Caster> casters_, next_;
    perspective::Batch fixed_, moving_;
    perspective::Catalog atlas_;
    lighting::Settings settings_;
    lighting::Field field_;
};
}
