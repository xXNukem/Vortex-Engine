#pragma once

#include "vortex/world/level.h"

#include <cmath>
#include <limits>
#include <stdexcept>

namespace vortex::world {
// Validate a complete publication before replacing a client's prior level.
// Throws invalid_argument on malformed storage, links or non-finite quantities.
// Native topology (including coincident vertices) is deliberately preserved.
// Hosts may retain the topology after transferring image storage to an asset bank.
inline void validateLayout(const Level& level, Id imageCount) {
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
    for (const auto& entry:level.animations) {
        require(entry.first<level.materials.size() && level.materials[entry.first].image<imageCount,
                "Invalid animated material");
        for (auto frame:entry.second.frames())
            require(frame.image<level.materials.size() && level.materials[frame.image].image<imageCount &&
                    level.materials[entry.first].billboard==level.materials[frame.image].billboard,
                    "Invalid animation frame image");
    }
    if (level.lighting) {
        validateLighting(*level.lighting);
        for (const auto& pair : level.lighting->materials)
            require(pair.first < level.materials.size(), "Invalid lighting material");
    }
    const auto region = [&](Id id) {
        require(id == none || id < level.regions.size(), "Invalid region reference");
    };
    const auto space = [&](const Space& value) {
        material(value.floor);
        material(value.ceiling);
        require(!value.heights || value.heights->valid(), "Invalid vertical range");
    };
    const auto& view = level.presentation;
    require(std::isfinite(view.wallHeight) && view.wallHeight > 0 &&
            view.eyeFraction > 0 && view.eyeFraction < 1, "Invalid presentation scale");
    require(view.start == none || view.start < level.entities.size(), "Invalid starting entity");
    require(view.planeRepeat >= 0 && std::isfinite(view.planeRepeat), "Invalid plane period");
    material(view.panorama);
    require(view.horizontalFov >= 0 && view.horizontalFov < 3.141592653589793 &&
            view.period >= 0 && view.columns >= 0 && view.rows >= 0 &&
            std::isfinite(view.phase), "Invalid projection or backdrop");
    properties(level.properties);
    for (const auto& binding : level.materials) {
        require(binding.image == none || binding.image < imageCount, "Invalid image reference");
        require(binding.widthFraction > 0 && binding.widthFraction <= 1, "Invalid texture span");
        properties(binding.properties);
    }
    const auto& g = level.grid;
    point(g.origin);
    require(!g.secondaryHeights || (g.secondaryHeights->valid() && !g.secondaryHeights->solid),
            "Invalid secondary face interval");
    require(std::isfinite(g.spacing) && g.spacing > 0 && (g.width == 0) == (g.height == 0) &&
            (!g.height || g.width <= std::numeric_limits<std::size_t>::max() / g.height) &&
            g.width * g.height == g.cells.size(), "Invalid grid");
    point({g.origin.x + g.width * g.spacing, g.origin.y + g.height * g.spacing});
    for (const auto& channel : g.channels)
        require(!channel.name.empty() && channel.samples.size() == g.cells.size(), "Invalid grid channel");
    for (const auto& cell : g.cells) {
        require(cell.shape >= CellShape::empty && cell.shape <= CellShape::inset, "Invalid cell shape");
        space(cell.space);
        require(cell.secondaryMask <= 15, "Invalid secondary sides");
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
        require(std::isfinite(entity.height) && entity.height >= 0, "Invalid entity height");
        region(entity.region);
        material(entity.material);
        properties(entity.properties);
    }
    for (const auto& item : level.dynamics) {
        if (item.door)
            require(item.door->valid() && item.boundary < level.boundaries.size() &&
                    item.door->drive.initial == item.fraction, "Invalid door mechanism");
        require(item.frames.empty() || item.door.has_value(), "Animation has no mechanism");
        for (auto frame : item.frames) material(frame);
        point(item.position);
        require(item.fraction >= 0 && item.fraction <= 1, "Invalid progress");
        require(item.boundary == none || item.boundary < level.boundaries.size(), "Invalid dynamic boundary");
        for (auto id : item.fragments)
            require(item.boundary != none && id < level.boundaries.size() && id != item.boundary,
                    "Invalid dynamic fragment");
        require(item.entity == none || item.entity < level.entities.size(), "Invalid dynamic entity");
        properties(item.properties);
    }
}

inline void validate(const Level& level) {
    validateLayout(level, level.images.size());
    const auto& view = level.presentation;
    if (view.panorama != none) {
        const auto id = level.materials[view.panorama].image;
        if (id == none) throw std::invalid_argument("Missing panorama image");
        const auto& image = level.images[id].rgb;
        if (view.columns > image.width || view.rows > image.height ||
            (view.period && (!view.columns || view.period - 1 > image.width - view.columns)))
            throw std::invalid_argument("Panorama crop outside image");
    }
    for (const auto& image : level.images) {
        if (!validTexture(image.rgb)) throw std::invalid_argument("Invalid texture");
        if (!image.opacity.empty() && image.opacity.size() != image.rgb.pixels.size())
            throw std::invalid_argument("Invalid mask");
        if (!image.emission.empty() && image.emission.size() != image.rgb.pixels.size())
            throw std::invalid_argument("Invalid emission mask");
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
