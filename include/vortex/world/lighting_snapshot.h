#pragma once

#include <vortex/core/graphics/light.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace vortex::world {

// Equality of all three opaque UTF-8 keys is required for profile exchange.
// Bump revision when the source art, IDs or lighting defaults change.
struct LightingIdentity {
    std::string provider, level, revision;
};

struct LightControls {
    lighting::Color ambient{}, sky{};
    double attenuation = 1, bounce{}, occlusion{};
};

// Optional owned Level data. Units and axes match Level, angles are in
// radians and all times are local seconds. A label is keyed by Light::id.
// Bind material responses by Level::materials index. Controls supply the
// editable global settings and mirror the environment's sky, bounce and AO.
// See docs/lighting-profiles.md for ownership and serialization.
struct LightingSnapshot {
    LightingIdentity identity;
    std::vector<lighting::Light> lights;
    std::map<std::uint64_t, std::string> labels;
    lighting::Environment environment;
    LightControls controls;
    std::map<std::size_t, lighting::Response> materials;
};

// Throws invalid_argument before publication. Zero grid dimensions and empty
// cells denote a source with no environment. Material indices are checked by
// validateLayout(Level, ...), where the corresponding material table exists.
inline void validateLighting(const LightingSnapshot& data) {
    const auto& id = data.identity;
    if (id.provider.empty() || id.level.empty() || id.revision.empty())
        throw std::invalid_argument("Missing lighting identity");
    const auto& c = data.controls;
    if (!(c.ambient.valid() && c.sky.valid() && c.attenuation >= 0 && c.attenuation <= 32 && c.bounce >= 0 &&
          c.bounce <= 1 && c.occlusion >= 0 && c.occlusion <= 1))
        throw std::invalid_argument("Invalid lighting controls");
    const auto& grid = data.environment;
    if ((grid.width || grid.height || !grid.cells.empty()) && !grid.validLayout())
        throw std::invalid_argument("Invalid lighting environment");
    for (const auto& cell : grid.cells)
        if (!cell.valid()) throw std::invalid_argument("Invalid lighting cell");
    std::set<std::uint64_t> ids;
    for (const auto& l : data.lights)
        if (!l.valid() || !ids.insert(l.id).second) throw std::invalid_argument("Invalid or duplicate light");
    for (const auto& label : data.labels)
        if (!ids.count(label.first)) throw std::invalid_argument("Unknown light label");
    for (const auto& m : data.materials)
        if (!m.second.valid()) throw std::invalid_argument("Invalid lighting material response");
}
}
