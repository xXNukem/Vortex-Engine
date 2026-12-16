#pragma once

#include "vortex/core/geometry/cell.h"
#include "vortex/core/geometry/vertical_range.h"
#include "vortex/core/graphics/texture.h"
#include "vortex/world/navigation.h"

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
};
struct Material {
    std::string name;
    Id image = none;
    Properties properties{};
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
};
struct Entity {
    std::string kind;
    Point position{};
    double z{}, heading{}; // Absolute world units and radians along the native XY axes.
    Id region = none, material = none;
    Properties properties{};
};
struct Dynamic {
    std::string kind;
    Point position{};
    double fraction{}; // Normalized progress, zero for an idle switch.
    Id boundary = none, entity = none;
    Properties properties{};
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

// A catalog is stable for the provider's lifetime. Read serially on its
// owner thread. Failure throws and leaves previously returned values intact.
// A snapshot owns all data and can be shared for concurrent const queries.
class LevelSource {
public:
    virtual ~LevelSource() = default;
    virtual std::size_t count() const = 0;
    virtual Level read(Id ordinal) const = 0;
};
} // namespace vortex::world
