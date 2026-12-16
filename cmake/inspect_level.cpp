#include "providers.h"

#include <vortex/world/level_validation.h>

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <iostream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <system_error>

namespace {
void report(const vortex::world::Level& level, std::size_t ordinal) {
    std::size_t vertices = 0, polygons = 0, routes = 0, portals = 0, texels = 0;
    std::size_t properties = level.properties.size();
    std::uint64_t hash = 14695981039346656037ULL;
    const auto mix = [&](std::uint8_t channel) { hash = (hash ^ channel) * 1099511628211ULL; };
    for (const auto& region : level.regions) {
        vertices += region.vertices.size();
        polygons += region.polygons.size();
        properties += region.properties.size();
        routes += region.routes.size();
        for (const auto& polygon : region.polygons) {
            routes += polygon.routes.size();
            properties += polygon.properties.size();
        }
    }
    std::size_t edges = 0;
    vortex::world::visitBoundaries(level, [&](const auto& edge, auto) {
        ++edges;
        portals += edge.portal;
        properties += edge.properties.size();
    });
    for (const auto& entity : level.entities) properties += entity.properties.size();
    for (const auto& item : level.dynamics) properties += item.properties.size();
    for (const auto& material : level.materials) properties += material.properties.size();
    for (const auto& image : level.images) {
        texels += image.rgb.pixels.size();
        for (const auto pixel : image.rgb.pixels) {
            mix(pixel.r);
            mix(pixel.g);
            mix(pixel.b);
        }
        for (auto value : image.opacity) mix(value);
    }
    std::cout << "level=" << ordinal << " name=" << level.name << " grid=" << level.grid.width << 'x'
              << level.grid.height << " channels=" << level.grid.channels.size()
              << " regions=" << level.regions.size() << " vertices=" << vertices << " polygons=" << polygons
              << " routes=" << routes << " boundaries=" << edges << " portals=" << portals
              << " entities=" << level.entities.size() << " dynamics=" << level.dynamics.size()
              << " properties=" << properties << " materials=" << level.materials.size()
              << " images=" << level.images.size() << " texels=" << texels
              << " image_hash=" << std::hex << hash << std::dec << '\n';
}
}

int main(int argc, char** argv) try {
    const auto* provider = std::size(providers) == 1 ? &providers[0] : nullptr;
    if (argc == 4) {
        provider = nullptr;
        for (const auto& candidate : providers)
            if (candidate.name == argv[1]) provider = &candidate;
    }
    if (!provider || (argc != 3 && argc != 4)) {
        std::cerr << "Expected [PROVIDER] SOURCE and zero-based ordinal or all. Available providers";
        for (const auto& candidate : providers) std::cerr << ' ' << candidate.name;
        std::cerr << '\n';
        return 2;
    }
    const auto source = provider->open(std::filesystem::u8path(argv[argc - 2]));
    if (!source || !source->count()) throw std::runtime_error("No levels");
    std::cout << "catalog=" << source->count() << '\n';
    const std::string_view selection(argv[argc - 1]);
    if (selection == "all") {
        for (std::size_t i = 0; i < source->count(); ++i) report(inspect(*source, i), i);
    } else {
        std::size_t index{};
        const auto end = selection.data() + selection.size();
        const auto result = std::from_chars(selection.data(), end, index);
        if (result.ec != std::errc{} || result.ptr != end) throw std::invalid_argument("Invalid ordinal");
        report(inspect(*source, index), index);
    }
    return std::cout.flush() ? 0 : 1;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
