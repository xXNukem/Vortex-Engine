#pragma once

#include "vortex/world/level.h"

#include <cmath>
#include <limits>
#include <stdexcept>

namespace vortex::world {
// Validate a complete publication before replacing a client's prior level.
// Throws invalid_argument on malformed storage, links or non-finite quantities.
// Native topology (including coincident vertices) is deliberately preserved.
inline void validate(const Level& level) {
    const auto require = [](bool condition, const char* message) {
        if (!condition) throw std::invalid_argument(message);
    };
    const auto point = [&](Point p) {
        require(std::isfinite(p.x) && std::isfinite(p.y), "Invalid world position");
    };
    const auto properties = [&](const Properties& entries) {
        for (const auto& entry : entries) {
            require(!entry.name.empty() && !entry.value.valueless_by_exception(), "Invalid property");
            if (const auto* v = std::get_if<double>(&entry.value))
                require(std::isfinite(*v), "Nonfinite property");
        }
    };
    const auto material = [&](Id id) {
        require(id == none || id < level.materials.size(), "Invalid material reference");
    };
    const auto region = [&](Id id) {
        require(id == none || id < level.regions.size(), "Invalid region reference");
    };
    const auto space = [&](const Space& value) {
        material(value.floor);
        material(value.ceiling);
        require(!value.heights || value.heights->valid(), "Invalid vertical range");
    };
    properties(level.properties);
    for (const auto& image : level.images) {
        require(validTexture(image.rgb), "Invalid texture");
        require(image.opacity.empty() || image.opacity.size() == image.rgb.pixels.size(), "Invalid mask");
    }
    for (const auto& binding : level.materials) {
        require(binding.image == none || binding.image < level.images.size(), "Invalid image reference");
        properties(binding.properties);
    }
    const auto& g = level.grid;
    point(g.origin);
    require(std::isfinite(g.spacing) && g.spacing > 0 && (g.width == 0) == (g.height == 0) &&
            (!g.height || g.width <= std::numeric_limits<std::size_t>::max() / g.height) &&
            g.width * g.height == g.cells.size(), "Invalid grid");
    point({g.origin.x + g.width * g.spacing, g.origin.y + g.height * g.spacing});
    for (const auto& channel : g.channels)
        require(!channel.name.empty() && channel.samples.size() == g.cells.size(), "Invalid grid channel");
    for (const auto& cell : g.cells) {
        require(cell.shape >= CellShape::empty && cell.shape <= CellShape::inset, "Invalid cell shape");
        space(cell.space);
        for (Id id : cell.walls) material(id);
        for (Id id : cell.secondary) material(id);
    }
    const auto routes = [&](const std::vector<Route>& links, std::size_t count) {
        for (const auto& route : links) {
            require(route.next < count, "Invalid route destination");
            point(route.entry);
            point(route.exit);
        }
    };
    for (const auto& area : level.regions) {
        space(area.space);
        properties(area.properties);
        for (Point vertex : area.vertices) point(vertex);
        routes(area.routes, level.regions.size());
        for (const auto& polygon : area.polygons) {
            properties(polygon.properties);
            routes(polygon.routes, area.polygons.size());
            for (Id index : polygon.vertices)
                require(index < area.vertices.size(), "Invalid polygon vertex");
        }
    }
    for (const auto& edge : level.boundaries) {
        point(edge.line.a);
        point(edge.line.b);
        region(edge.region);
        region(edge.adjacent);
        material(edge.front);
        material(edge.back);
        properties(edge.properties);
    }
    for (const auto& entity : level.entities) {
        point(entity.position);
        require(std::isfinite(entity.z) && std::isfinite(entity.heading), "Invalid pose");
        region(entity.region);
        material(entity.material);
        properties(entity.properties);
    }
    for (const auto& item : level.dynamics) {
        point(item.position);
        require(item.fraction >= 0 && item.fraction <= 1, "Invalid progress");
        require(item.boundary == none || item.boundary < level.boundaries.size(), "Invalid dynamic boundary");
        require(item.entity == none || item.entity < level.entities.size(), "Invalid dynamic entity");
        properties(item.properties);
    }
}

// Catalog and validation are checked before the caller sees any part of the result.
inline Level inspect(const LevelSource& source, Id ordinal) {
    if (ordinal >= source.count()) throw std::out_of_range("Unknown level");
    auto level = source.read(ordinal);
    validate(level);
    return level;
}
} // namespace vortex::world
