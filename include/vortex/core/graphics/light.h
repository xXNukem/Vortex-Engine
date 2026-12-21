#pragma once
#include "vortex/core/geometry/spatial.h"
#include <array>
#include <cstdint>
#include <algorithm>
#include <cmath>
#include <vector>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace vortex::lighting {
using spatial::Vector;
struct Color {
    float r{}, g{}, b{};
    Color operator*(Color c) const { return {r * c.r, g * c.g, b * c.b}; }
    Color operator*(double k) const { return {float(r * k), float(g * k), float(b * k)}; }
    Color operator+(Color c) const { return {r + c.r, g + c.g, b + c.b}; }
    bool operator==(Color c) const { return r == c.r && g == c.g && b == c.b; }
    bool valid() const { return r >= 0 && g >= 0 && b >= 0 && r <= 1 && g <= 1 && b <= 1; }
    std::uint32_t rgb() const {
        const auto channel = [](float v) {
            return unsigned(std::clamp(v, 0.f, 1.f) * 255 + .5f);
        };
        return (channel(r) << 16) | (channel(g) << 8) | channel(b);
    }
    Color saturated() const {
        return {std::clamp(r, 0.f, 1.f), std::clamp(g, 0.f, 1.f), std::clamp(b, 0.f, 1.f)};
    }
};
inline constexpr Color white{1, 1, 1};
inline Color screen(Color base, Color gain) {
    return base + Color{1 - base.r, 1 - base.g, 1 - base.b} * gain.saturated();
}

// Optional horizontal environment grid in world units. Supply cells in row
// order. Advance revision when any value changes. Borrowed only for update.
// sky is unobstructed incident RGB, exposure is the open fraction overhead.
// See docs/lighting.md and tests/vortex/lighting.cpp.
struct Environment {
    struct Cell {
        Color ambient{}, reflectance{};
        float exposure{};
        bool enabled{};
        bool valid() const {
            return ambient.valid() && reflectance.valid() && exposure >= 0 && exposure <= 1;
        }
    };
    unsigned width{}, height{};
    Vector origin{};
    double pitch = 1, rise = 1;
    Color sky{};
    Vector incidence{};
    float bounce{}, occlusion{};
    std::uint64_t revision{};
    std::vector<Cell> cells;
    bool validLayout() const {
        const auto finite = [](Vector p) {
            return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
        };
        return width && height && width <= INT32_MAX && height <= INT32_MAX &&
               cells.size() / width == height && !(cells.size() % width) &&
               pitch > 0 && pitch <= 1e7 && rise > 0 && rise <= 1e7 &&
               bounce >= 0 && bounce <= 1 && occlusion >= 0 && occlusion <= 1 &&
               sky.valid() && finite(origin) && finite(incidence);
    }
};

enum class Interpolation { Step, Linear, Smooth, Hermite };
enum class Repeat { Loop, Once, PingPong };
struct Key {
    double time{}, value{}, slope{}; // Normalized cycle, ordinate and derivative with respect to cycle
};
struct Curve {
    std::vector<Key> keys;
    Interpolation interpolation = Interpolation::Linear;
    bool valid() const {
        double last = -1;
        for (auto k : keys) {
            if (!(k.time >= 0 && k.time <= 1 && k.time > last && k.value >= 0 && k.value <= 16 &&
                  std::abs(k.slope) <= 1e5))
                return false;
            last = k.time;
        }
        return unsigned(interpolation) <= 3;
    }
    // Constant extrapolation. Empty tracks multiply by one. Use valid() before publishing.
    double sample(double t) const {
        if (keys.empty()) return 1;
        if (!std::isfinite(t)) return 0;
        const auto it =
            std::upper_bound(keys.begin(), keys.end(), t, [](double x, Key k) { return x < k.time; });
        if (it == keys.begin()) return it->value;
        const auto a = *(it - 1);
        if (it == keys.end() || interpolation == Interpolation::Step) return a.value;
        const auto b = *it;
        const double span = b.time - a.time, x = (t - a.time) / span;
        if (interpolation == Interpolation::Linear) return a.value + (b.value - a.value) * x;
        double v = a.value + (b.value - a.value) * x * x * (3 - 2 * x);
        if (interpolation == Interpolation::Hermite)
            v += span * x * (1 - x) * ((1 - x) * a.slope - x * b.slope);
        return std::clamp(v, 0., 16.);
    }
};
struct Animation {
    std::array<Curve, 4> tracks; // intensity, red, green, blue
    double duration = 1, frequency = 1, amplitude = 1, phase{}, delay{}, variation{}, noiseHz = 10;
    std::uint32_t seed = 1;
    Repeat repeat = Repeat::Loop;
    bool valid() const {
        return duration >= .001 && duration <= 86400 && frequency > 0 && frequency <= 1000 &&
               amplitude >= 0 && amplitude <= 16 && std::abs(phase) <= 1e6 && delay >= 0 && delay <= 1e9 &&
               variation >= 0 && variation <= 1 && noiseHz > 0 && noiseHz <= 1000 && unsigned(repeat) <= 2 &&
               std::all_of(tracks.begin(), tracks.end(), [](const auto& c) { return c.valid(); });
    }
    double cycle(double seconds) const {
        const double x = std::max(0., seconds - delay) * frequency / duration + phase;
        if (repeat == Repeat::Once) return std::clamp(x, 0., 1.);
        if (repeat == Repeat::PingPong) return 1 - std::abs(1 - (x - 2 * std::floor(x * .5)));
        return x - std::floor(x);
    }
    Color evaluate(double seconds) const {
        if (seconds < delay || !std::isfinite(seconds) || seconds > 1e15) return {};
        const double t = cycle(seconds);
        double value = tracks[0].sample(t) * amplitude;
        if (variation > 0) {
            auto h = seed ^ std::uint32_t(std::fmod((seconds - delay) * noiseHz, 4294967296.));
            h ^= h >> 16;
            h *= 0x7feb352du;
            h ^= h >> 15;
            h *= 0x846ca68bu;
            h ^= h >> 16;
            value *= 1 - variation * h / 4294967295.;
        }
        return Color{float(tracks[1].sample(t)), float(tracks[2].sample(t)), float(tracks[3].sample(t))} *
               value;
    }
};

enum class Shape { Omni, Directional, Cone, Beam, Rectangle };
struct Geometry {
    Vector position{};
    double yaw{}, pitch{}, radius = 112, width = 6, height = 6, falloff = 1.6;
    double horizontal = 1.6, vertical = 1.6, inner = .6, side = .15, power = 2, softness{};
    Shape shape = Shape::Omni;
    bool shadows = true;
    auto key() const {
        return std::tie(position.x, position.y, position.z, yaw, pitch, radius, width, height, falloff,
                        horizontal, vertical, inner, side, power, softness, shape, shadows);
    }
    bool valid() const {
        return std::abs(position.x) <= 1e9 && std::abs(position.y) <= 1e9 && std::abs(position.z) <= 1e9 &&
               std::abs(yaw) <= 1e6 && std::abs(pitch) <= 1e6 && radius >= .001 && radius <= 1e7 &&
               width >= 0 && width <= 1e6 && height >= 0 && height <= 1e6 && falloff >= .01 &&
               falloff <= 32 && horizontal >= .001 && horizontal <= 3.141593 && vertical >= .001 &&
               vertical <= 3.141593 && inner >= 0 && inner <= 1 && side >= 0 && side <= 1 && power >= 0 &&
               power <= 128 && softness >= 0 && softness <= 1 && unsigned(shape) <= 4;
    }
    Vector direction() const {
        return {std::cos(yaw) * std::cos(pitch), std::sin(yaw) * std::cos(pitch), std::sin(pitch)};
    }
};
struct Light : Geometry {
    std::uint64_t id{};
    bool enabled = true;
    Color color = white;
    double intensity = 1, birth{}, lifetime{}; // local seconds, zero lifetime is indefinite
    Animation animation;
    bool valid() const {
        return id && Geometry::valid() && color.valid() && intensity >= 0 && intensity <= 256 &&
               std::abs(birth) <= 1e9 && lifetime >= 0 && lifetime <= 1e9 && animation.valid();
    }
    bool expired(double seconds) const { return lifetime > 0 && seconds - birth >= lifetime; }
    Color energy(double seconds) const {
        const auto age = seconds - birth;
        if (!enabled || age < 0 || expired(seconds)) return {};
        return color * animation.evaluate(age) * intensity;
    }
};
// Own short-lived sources between simulation and presentation. No wall
// clock or independent animation state. Iterate in submission order.
class Pulses {
public:
    void submit(Light light) {
        if (!light.valid() || !light.lifetime) throw std::invalid_argument("Invalid light pulse");
        for (auto& old : lights_)
            if (old.id == light.id) {
                old = std::move(light);
                return;
            }
        lights_.push_back(std::move(light));
    }
    void retire(double seconds) {
        lights_.erase(std::remove_if(lights_.begin(), lights_.end(),
                                     [seconds](const Light& light) { return light.expired(seconds); }),
                      lights_.end());
    }
    void cancel(std::uint64_t id) {
        lights_.erase(std::remove_if(lights_.begin(), lights_.end(),
                                     [id](const Light& light) { return light.id == id; }),
                      lights_.end());
    }
    const std::vector<Light>& lights() const { return lights_; }

private:
    std::vector<Light> lights_;
};
struct Response {
    bool receive = true, cast = true;
    Color transmission{}, self{}, emission{};
    double range = 96;
    bool valid() const {
        return transmission.valid() && self.valid() && emission.valid() && range >= .001 && range <= 1e7;
    }
};
// Apply a rigid attachment frame in world units. Gameplay or the level adapter
// resolves the stable ID. A null transform leaves free-standing data intact.
struct Transform {
    Vector origin{};
    double yaw{};
    Vector rotate(Vector p) const {
        const auto c = std::cos(yaw), s = std::sin(yaw);
        return {p.x * c - p.y * s, p.x * s + p.y * c, p.z};
    }
    void apply(Geometry& light) const {
        light.position = origin + rotate(light.position);
        light.yaw += yaw;
    }
    void unapply(Geometry& light) const {
        light.position = Transform{{}, -yaw}.rotate(light.position - origin);
        light.yaw -= yaw;
    }
};
}
