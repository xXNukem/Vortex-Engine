#pragma once
#include <map>

#include "vortex/core/geometry/cell.h"
#include "vortex/core/geometry/vertical_range.h"
#include "vortex/core/graphics/texture.h"
#include "vortex/world/lighting_snapshot.h"
#include "vortex/world/mechanism.h"
#include "vortex/world/navigation.h"
#include "vortex/world/trial.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace vortex::world {
// Read-only interchange for tools. IDs index the corresponding array within
// one snapshot. Missing references are explicit. Native identifiers belong
// in properties. No pointers into a simulation, renderer or archive escape.
// See docs/arch-022.md and vortex_world_queries.
using Id = std::size_t;
inline constexpr Id none = static_cast<Id>(-1);
struct Property {
    std::string name;
    std::variant<std::int64_t, double, std::string> value;
};
using Properties = std::vector<Property>;

struct Image {
    Texture rgb;
    std::vector<std::uint8_t> opacity{}; // Empty means opaque. Otherwise zero is clear, nonzero is opaque.
    std::vector<std::uint8_t> emission{}; // Optional row-major self-emission mask. Nonzero selects original RGB.
};
struct Material {
    std::string name;
    Id image = none;
    Properties properties{};
    bool billboard = false;
    double widthFraction = 1; // Visible horizontal prefix of a padded wall image.
    std::optional<std::array<int,2>> anchor{}; // Billboard origin in image pixels.
};
struct Space {
    std::optional<VerticalRange> heights{}; // Absent if the source is strictly planar.
    Id floor = none, ceiling = none;
};
struct Cell {
    CellShape shape = CellShape::empty;
    Space space{};
    // Cardinal sides follow CellSide. Explicit segments can supplement a grid.
    std::array<Id, 5> walls{none, none, none, none, none}; // Diagonal last.
    std::array<Id, 4> secondary{none, none, none, none};
    unsigned secondaryMask = 15; // Exposed sides, one bit per cardinal CellSide.
};
struct Channel {
    std::string name;
    std::vector<std::uint8_t> samples;
};
struct Grid {
    std::size_t width{}, height{};
    Point origin{};
    double spacing = 1;
    std::vector<Cell> cells{};
    std::vector<Channel> channels{};
    bool implicitFaces = true; // False when explicit boundaries already describe the grid.
    // Optional absolute Z interval for outward-facing decorative surfaces.
    std::optional<VerticalRange> secondaryHeights{};
    // Row-major. Borrow the result until mutation or destruction.
    const Cell* at(std::size_t x, std::size_t y) const {
        if (x >= width || y >= height || x >= cells.size() || y > (cells.size() - 1 - x) / width)
            return nullptr;
        return &cells[y * width + x];
    }
};
// Routes share the navigation API. Entry and exit are in world space.
// A polygon link stays within the parent region. A region link names another region.
using Route = navigation::PositionedLink<Point>;
struct Polygon {
    std::vector<Id> vertices{}; // Ordered local vertex indices.
    std::vector<Route> routes{};
    Properties properties{};
};
struct Region {
    Space space{};
    std::vector<Point> vertices{};
    std::vector<Polygon> polygons{};
    std::vector<Route> routes{};
    Properties properties{};
};
struct Boundary {
    Segment line{};
    Id front = none, back = none; // Directed material bindings.
    Id region = none, adjacent = none;
    bool portal{};
    Properties properties{};
    // An opening may contain a movable obstruction at snapshot time.
    std::optional<bool> obstructed{};
};
struct Entity {
    std::string kind;
    Point position{};
    double z{}, heading{}; // Absolute world units and radians along the native XY axes.
    Id region = none, material = none;
    Properties properties{};
    double height{}; // Zero requests a host default.
    bool flipX{}, flipY{};
};
struct Dynamic {
    std::string kind;
    Point position{};
    double fraction{}; // Normalized progress, zero for an idle switch.
    Id boundary = none, entity = none;
    Properties properties{};
    std::vector<Id> fragments{}; // Additional boundaries driven by the same element.
    std::optional<Door> door{}; // Native units. The boundary supplies both material bindings.
    std::vector<Id> frames{}; // Optional material sequence sampled over normalized travel.
};
// Units and initial view for consumers independent of native simulation.
// Grid row numbers always increase along native +Y.
struct Presentation {
    double wallHeight = 1;
    bool yDown = false;
    Id start = none, panorama = none;
    double eyeFraction = .5;
    double horizontalFov = 0; // Radians, zero delegates to the host.
    // Panorama crops begin at the top. A nonzero period selects the
    // left column from the heading. Supply the repeated margin in the image.
    int period{}, columns{}, rows{};
    bool fullBackground{};
    double phase{}; // Offset in turns.
    double planeRepeat{}; // World period. Zero uses wallHeight.
};
struct Level {
    std::string name;
    Properties properties{};
    Grid grid{};
    std::vector<Region> regions{};
    std::vector<Boundary> boundaries{};
    std::vector<Entity> entities{};
    std::vector<Dynamic> dynamics{};
    std::vector<Material> materials{};
    std::vector<Image> images{};
    Presentation presentation{};
    // Optional source clips. Keys and frame image IDs refer to material slots.
    // Always use the raw image in that slot, never recursively sample a clip.
    std::map<Id,animation::Clip> animations{};

    std::optional<LightingSnapshot> lighting{};

    // Append a decoded material. Aliases may reference an existing image directly.
    Id addMaterial(std::string label, Texture image, Properties metadata = {}) {
        const auto id = materials.size();
        materials.push_back({std::move(label), images.size(), std::move(metadata)});
        try {
            images.push_back({std::move(image)});
        } catch (...) {
            materials.pop_back();
            throw;
        }
        return id;
    }
};

// Visit effective geometry without converting the runtime world. Requires a
// validated level. The synchronous visitor receives a temporary or borrowed
// Boundary and either a row-major cell ID or none for an explicit boundary.
// Preserve directed coincident faces and source order for material inspection.
template<class Visit>
void visitBoundaries(const Level& level, Visit visit) {
    const auto& grid = level.grid;
    if (grid.implicitFaces) {
        const auto convert = [&](Point p) {
            return Point{grid.origin.x + p.x * grid.spacing, grid.origin.y + p.y * grid.spacing};
        };
        for (Id i = 0; i < grid.cells.size(); ++i) {
            const auto& cell = grid.cells[i];
            const auto row = i / grid.width;
            const Point origin{double(i % grid.width), double(row)};
            visitCellBoundary(cell.shape, origin, [&](Segment segment, CellSide side) {
                const auto index = static_cast<Id>(side);
                const auto material = cell.walls[index];
                const Boundary edge{{convert(segment.a), convert(segment.b)}, material};
                visit(edge, i);
            });
        }
    }
    for (const auto& boundary : level.boundaries) visit(boundary, none);
}

// Secondary faces use the full cell outline independent of its obstacle.
// The visible side is left of a -> b in native coordinates. Each callback
// receives a temporary segment, a material ID and the owning cell index.
template<class Visit>
void visitSecondaryFaces(const Grid& grid, Visit visit) {
    if (!grid.secondaryHeights) return;
    const auto convert = [&](Point p) {
        return Point{grid.origin.x + p.x * grid.spacing, grid.origin.y + p.y * grid.spacing};
    };
    for (Id i = 0; i < grid.cells.size(); ++i) {
        const auto& cell = grid.cells[i];
        const Id row = i / grid.width;
        const Point origin{double(i % grid.width), double(row)};
        visitCellBoundary(CellShape::full, origin, [&](Segment segment, CellSide side) {
            const auto index = static_cast<Id>(side);
            const auto material = cell.secondary[index];
            if (material != none && (cell.secondaryMask & (1u << index)))
                visit(Segment{convert(segment.a), convert(segment.b)}, material, i);
        });
    }
}

// A catalog is stable for the provider's lifetime. Read serially on its
// owner thread. Failure throws and leaves previously returned values intact.
// A snapshot owns all data and can be shared for concurrent const queries.
// Native appearance metadata and optional trial support. Pitch is in level
// coordinates. Multiply by displayUnits to convert native XY to renderer XY.
struct LightProfile {
    std::string description;
    double pitch{},displayUnits=1;
    bool invertY=false;
    int selectorChannel=-1;
};
class LevelSource {
public:
    virtual ~LevelSource() = default;
    virtual LightProfile lighting() const { return {}; }
    virtual std::size_t count() const = 0;
    virtual Level read(Id ordinal) const = 0;
    // Optional native process. Translate supported edits to a temporary trial
    // and reject any incompatible changes before returning its executable.
    virtual std::filesystem::path prepare(Trial&) const { return {}; }
    virtual std::string title(Id ordinal) const { return "Level " + std::to_string(ordinal + 1); }
};
} // namespace vortex::world
