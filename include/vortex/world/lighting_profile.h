#pragma once

#include <vortex/world/lighting_snapshot.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <type_traits>
#include <utility>

namespace vortex::world {
namespace profile_detail {
inline constexpr std::size_t maxBytes = 16u << 20;
inline constexpr std::size_t maxKeys = 4096;

// One canonical field order. The same encoding compares a proposed record
// with its predecessor, avoiding tolerance-dependent or lossy deltas.
struct Writer {
    std::ostringstream stream;
    Writer() {
        stream.imbue(std::locale::classic());
        stream << std::setprecision(std::numeric_limits<double>::max_digits10);
    }
    template <class... T> void operator()(const T&... values) { ((stream << ' ' << values), ...); }
    template <class T> void enumeration(T value) { (*this)(int(value)); }
    void keys(const lighting::Curve& track) {
        if (track.keys.size() > maxKeys) throw std::runtime_error("Light curve too long");
        (*this)(track.keys.size());
        for (auto k : track.keys)
            (*this)(k.time, k.value, k.slope);
    }
};
struct Reader {
    std::istream& stream;
    template <class T> void scalar(T& value) {
        if constexpr (std::is_unsigned_v<T>)
            if ((stream >> std::ws).peek() == '-') throw std::runtime_error("Negative lighting index");
        if (!(stream >> value)) throw std::runtime_error("Malformed lighting profile record");
    }
    template <class... T> void operator()(T&... values) { (scalar(values), ...); }
    template <class T> void enumeration(T& value) {
        int n{};
        (*this)(n);
        value = static_cast<T>(n);
    }
    void keys(lighting::Curve& track) {
        std::size_t count{};
        (*this)(count);
        if (count > maxKeys) throw std::runtime_error("Light curve too long");
        track.keys.resize(count);
        for (auto& k : track.keys)
            (*this)(k.time, k.value, k.slope);
    }
};
template <class Transfer, class Source> void lamp(Transfer& io, Source& l) {
    io(l.id, l.enabled, l.position.x, l.position.y, l.position.z, l.yaw, l.pitch, l.radius, l.width, l.height,
       l.falloff, l.horizontal, l.vertical, l.inner, l.side, l.power, l.softness);
    io.enumeration(l.shape);
    io(l.shadows, l.color.r, l.color.g, l.color.b, l.intensity, l.birth, l.lifetime);
    auto& a = l.animation;
    io(a.duration, a.frequency, a.amplitude, a.phase, a.delay, a.variation, a.noiseHz, a.seed);
    io.enumeration(a.repeat);
    for (auto& curve : a.tracks) {
        io.enumeration(curve.interpolation);
        io.keys(curve);
    }
}
template <class Transfer, class Response> void surface(Transfer& io, Response& r) {
    io(r.receive, r.cast, r.transmission.r, r.transmission.g, r.transmission.b, r.self.r, r.self.g, r.self.b,
       r.emission.r, r.emission.g, r.emission.b, r.range);
}
template <class Transfer, class Controls> void controls(Transfer& io, Controls& c) {
    io(c.ambient.r, c.ambient.g, c.ambient.b, c.sky.r, c.sky.g, c.sky.b, c.attenuation, c.bounce,
       c.occlusion);
}
inline std::string encode(const lighting::Light& light) {
    Writer out;
    lamp(out, light);
    return out.stream.str();
}
inline std::string encode(const lighting::Response& response) {
    Writer out;
    surface(out, response);
    return out.stream.str();
}
inline std::string encode(const LightControls& settings) {
    Writer out;
    controls(out, settings);
    return out.stream.str();
}
inline void match(const LightingIdentity& base, const LightingIdentity& candidate) {
    if (candidate.provider != base.provider || candidate.level != base.level ||
        candidate.revision != base.revision)
        throw std::runtime_error("Incompatible lighting provider, level or revision");
}
inline void verify(const LightingSnapshot& data) {
    try {
        validateLighting(data);
    } catch (const std::invalid_argument& error) {
        throw std::runtime_error(error.what());
    }
}
}

// Optional edit index for adapters that keep native associations live.
struct LightingChanges {
    std::set<std::uint64_t> lights;
    std::set<std::size_t> materials;
};

// Return an owned copy with only the declared overrides. The caller retains
// its base on any error. Requires exclusive access to the file while reading.
// Throws runtime_error for an invalid, missing, oversized or incompatible file.
inline LightingSnapshot readLightingProfile(const std::filesystem::path& path, const LightingSnapshot& base,
                                            LightingChanges* changes = nullptr) {
    using namespace profile_detail;
    verify(base);
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) throw std::runtime_error("Cannot open lighting profile");
    const auto size = file.tellg();
    if (size < 0 || size > std::streamoff(maxBytes))
        throw std::runtime_error("Invalid lighting profile size");
    std::string text(static_cast<std::size_t>(size), '\0');
    file.seekg(0);
    if (!file.read(text.data(), std::streamsize(text.size())))
        throw std::runtime_error("Cannot read lighting profile");
    std::istringstream in(text);
    in.imbue(std::locale::classic());
    std::string type;
    LightingIdentity id;
    const auto quoted = [&](std::string& field) {
        return (in >> std::ws).peek() == '"' && (in >> std::quoted(field));
    };
    if (!(in >> type) || type != "VortexLight1" || !quoted(id.provider) || !quoted(id.level) ||
        !quoted(id.revision))
        throw std::runtime_error("Invalid lighting profile header");
    match(base.identity, id);
    LightingSnapshot result = base;
    std::map<std::uint64_t, std::size_t> index;
    for (std::size_t i = 0; i < base.lights.size(); ++i)
        index.emplace(base.lights[i].id, i);
    std::set<std::uint64_t> seen;
    std::set<std::uint64_t> labels;
    std::set<std::size_t> materials;
    bool settings = false;
    Reader read{in};
    while (in >> type) {
        if (type == "end") {
            if (in >> type) throw std::runtime_error("Trailing lighting data");
            verify(result);
            if (changes) *changes = {std::move(seen), std::move(materials)};
            return result;
        }
        if (type == "controls" && !settings) {
            controls(read, result.controls);
            auto& environment = result.environment;
            environment.sky = result.controls.sky;
            environment.occlusion = result.controls.occlusion;
            environment.bounce = result.controls.bounce;
            ++environment.revision;
            settings = true;
        } else if (type == "label") {
            std::uint64_t key{};
            std::string label;
            read(key);
            if (!labels.insert(key).second || (in >> std::ws).peek() != '"' || !(in >> std::quoted(label)))
                throw std::runtime_error("Invalid or duplicate lighting label");
            result.labels[key] = std::move(label);
        } else if (type == "material") {
            std::size_t slot{};
            read(slot);
            if (!materials.insert(slot).second || !base.materials.count(slot))
                throw std::runtime_error("Duplicate or unknown lighting material");
            surface(read, result.materials.at(slot));
        } else if (type == "replace" || type == "add") {
            lighting::Light l;
            lamp(read, l);
            const auto prior = index.find(l.id);
            if (!l.valid() || !seen.insert(l.id).second || (type == "add") != (prior == index.end()))
                throw std::runtime_error("Invalid, duplicate or incompatible light ID");
            if (prior == index.end())
                result.lights.push_back(std::move(l));
            else
                result.lights[prior->second] = std::move(l);
        } else {
            throw std::runtime_error("Unknown or duplicate lighting record");
        }
    }
    throw std::runtime_error("Unterminated lighting profile");
}

// Compute a sparse, deterministic override. Missing base lights are disabled.
// One writer per path. Publish only after a successful close, by a sibling
// rename. Both snapshots are borrowed and stay unchanged on exceptions.
inline void writeLightingProfile(const std::filesystem::path& path, const LightingSnapshot& base,
                                 const LightingSnapshot& edited) {
    using namespace profile_detail;
    if (path.extension() != ".vlight") throw std::runtime_error("Expected a .vlight destination");
    verify(base);
    verify(edited);
    match(base.identity, edited.identity);
    const auto& id = base.identity;
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << "VortexLight1 " << std::quoted(id.provider) << " " << std::quoted(id.level) << " "
        << std::quoted(id.revision) << '\n';
    const auto parameters = encode(edited.controls);
    if (parameters != encode(base.controls)) out << "controls" << parameters << '\n';
    std::map<std::uint64_t, const lighting::Light*> records;
    for (const auto& l : edited.lights)
        records.emplace(l.id, &l);
    for (const auto& original : base.lights) {
        const auto it = records.find(original.id);
        auto replacement = it == records.end() ? original : *it->second;
        if (it == records.end())
            replacement.enabled = false;
        else
            records.erase(it);
        const auto row = encode(replacement);
        if (row != encode(original)) out << "replace" << row << '\n';
    }
    for (const auto& record : records)
        out << "add" << encode(*record.second) << '\n';
    for (const auto& [key, label] : edited.labels) {
        const auto prior = base.labels.find(key);
        if (prior == base.labels.end() || prior->second != label)
            out << "label " << key << ' ' << std::quoted(label) << '\n';
    }
    for (const auto& m : edited.materials) {
        const auto prior = base.materials.find(m.first);
        if (prior == base.materials.end()) throw std::runtime_error("Unknown lighting material");
        const auto row = encode(m.second);
        if (row != encode(prior->second)) out << "material " << m.first << row << '\n';
    }
    out << "end\n";
    if (!out || out.tellp() > std::streamoff(maxBytes))
        throw std::runtime_error("Lighting profile too large");
    auto stage = path;
    stage += ".writing";
    if (!std::filesystem::create_directory(stage)) throw std::runtime_error("Lighting destination busy");
    const auto temp = stage / "profile";
    try {
        std::ofstream file(temp, std::ios::binary);
        file.exceptions(std::ios::failbit | std::ios::badbit);
        file << out.str();
        file.close();
        std::filesystem::rename(temp, path);
    } catch (...) {
        std::error_code ec;
        std::filesystem::remove(temp, ec);
        std::filesystem::remove(stage, ec);
        throw;
    }
    std::error_code ec;
    std::filesystem::remove(stage, ec);
}
}
