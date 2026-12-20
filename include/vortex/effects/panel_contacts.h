#pragma once
#include "vortex/effects/surface_query.h"
#include "vortex/world/walker.h"
#include <set>
#include <array>
#include <map>
namespace vortex::effects {
struct ContactPolicy {
    bool maskedBlocks = true, merge = false, ends = true, twoSided = true, separatePlanes = false;
    double trim = 0, join = 1e-6;
};
struct FaceWindow {
    double width, height, left, bottom;
    FaceWindow(const world::Leaf& leaf, bool reverse)
        : width(std::hypot(leaf.line.b.x - leaf.line.a.x, leaf.line.b.y - leaf.line.a.y)),
          height(leaf.top - leaf.bottom),
          left((reverse ? 1 - leaf.u - leaf.span : leaf.u) * width / leaf.span),
          bottom((1 - leaf.v - leaf.height) * height / leaf.height) {}
};
inline double along(const Impact& h, const world::Panel& panel) {
    return (h.point.x - panel.a.x) * -h.normal.y + (h.point.y - panel.a.y) * h.normal.x;
}
inline SurfacePose panelPose(const world::Panel& s, double u, double v) {
    const auto length = std::hypot(s.b.y - s.a.y, s.b.x - s.a.x);
    if (!length) return {{}, {}, false};
    const Vec3 n{(s.b.y - s.a.y) / length, (s.a.x - s.b.x) / length, 0};
    return {{s.a.x - u * n.y, s.a.y + u * n.x, s.hi - v}, n, true};
}
inline Point localPoint(const Impact& h, const world::Panel& panel, double scale) {
    return {along(h, panel) / scale, (panel.hi - h.point.z) / scale};
}
// Ordered, one instance per session. Bind after topology replacement, clear
// persistent marks then. A key indexes (mechanism ID, part, directed side)
// within that publication. Commands change pose, never the ID mapping.
// Mutable broad phase is refreshed once per door revision. Serialize queries.
class PanelContacts {
    using Id = world::DoorSystem::Id;
    struct Moving {
        world::Panel panel;
        std::uint32_t key;
        double left, bottom, width;
    };
    mutable std::vector<Moving> moving_;
    mutable std::uint64_t revision_{};
    std::set<Id> masked_;
    std::vector<Id> ids_;
    ContactPolicy policy_;
    mutable std::map<double, std::uint32_t> planes_;
    std::vector<unsigned> candidates_;
    bool local_ = false;
    // Small coherent traces share a conservative neighbourhood. Entries
    // are filled in publication order, so equal times never depend on hashing.
    struct Bin {
        double x{}, y{};
        bool ready = false;
        std::vector<unsigned> indices;
    };
    mutable std::array<Bin, 64> bins_{};
    const std::vector<unsigned>* nearby(double x, double y, double u, double v) const {
        if (local_) return &candidates_;
        constexpr double size = 64;
        if (strips.size() < 32 || u - x > size || v - y > size || !(std::abs(x) < 1e10 && std::abs(y) < 1e10))
            return nullptr;
        const double col = std::floor(x / size), row = std::floor(y / size);
        auto& bin = bins_[std::uint64_t(std::int64_t(col) + 17 * std::int64_t(row)) % bins_.size()];
        if (!bin.ready || bin.x != col || bin.y != row) {
            bin.indices.clear();
            bin.ready = false;
            for (unsigned i = 0; i < strips.size(); ++i)
                if (touches(strips[i], col * size, row * size, (col + 2) * size, (row + 2) * size))
                    bin.indices.push_back(i);
            bin.x = col;
            bin.y = row;
            bin.ready = true;
        }
        return &bin.indices;
    }
    static double distance(Point a, Point b) { return std::hypot(b.x - a.x, b.y - a.y); }
    static bool touches(const world::Panel& s, double x, double y, double u, double v) {
        return std::max(s.a.x, s.b.x) >= x && std::min(s.a.x, s.b.x) <= u && std::max(s.a.y, s.b.y) >= y &&
               std::min(s.a.y, s.b.y) <= v;
    }
    void refresh(const world::Mechanisms& doors) const {
        if (revision_ == doors.revision) return;
        moving_.clear();
        for (std::size_t n = 0; n < ids_.size(); ++n) {
            const auto id = ids_[n];
            if (!policy_.maskedBlocks && masked_.count(id)) continue;
            const auto pose = doors.pose(id);
            for (std::size_t part = 0; part < pose.count; ++part) {
                const auto& leaf = pose.parts[part];
                const auto ring = leaf.corners();
                using Side = world::LeafSide;
                const auto emit = [&](Side side) {
                    const auto e = world::leafEdge(ring, side);
                    const FaceWindow span(leaf, side == Side::back);
                    const bool end = side == Side::endA || side == Side::endB;
                    moving_.push_back({{e.a, e.b, leaf.bottom, leaf.top},
                                       std::uint32_t(n * 8 + part * 4 + unsigned(side)),
                                       end ? 0 : span.left,
                                       span.bottom,
                                       end ? leaf.thickness : span.width});
                };
                if (policy_.twoSided && policy_.ends) {
                    // Preserve perimeter order for equal-time edge hits.
                    emit(Side::back);
                    if (leaf.thickness) emit(Side::endB);
                    emit(Side::front);
                    if (leaf.thickness) emit(Side::endA);
                } else {
                    emit(Side::front);
                    emit(Side::back);
                    if (policy_.ends && leaf.thickness) {
                        emit(Side::endA);
                        emit(Side::endB);
                    }
                }
            }
        }
        revision_ = doors.revision;
    }

public:
    std::vector<world::Panel> strips;
    void bind(const std::vector<world::Panel>& faces, const world::Mechanisms& doors,
              const std::set<Id>& masked, ContactPolicy policy = {}) {
        policy_ = policy;
        masked_ = masked;
        ids_.clear();
        planes_.clear();
        revision_ = 0;
        local_ = false;
        for (const auto& entry : doors.definitions)
            ids_.push_back(entry.first);
        for (auto& bin : bins_)
            bin.ready = false;
        strips.clear();
        for (auto s : faces)
            if (!s.masked || policy.maskedBlocks) strips.push_back(s);
        if (!policy.merge) return;
        for (std::size_t i = 0; i < strips.size(); ++i) {
            auto& a = strips[i];
            for (std::size_t j = i + 1; j < strips.size();) {
                const auto b = strips[j];
                if (a.lo == b.lo && a.hi == b.hi && a.material == b.material && a.masked == b.masked &&
                    distance(a.b, b.a) < policy.join &&
                    std::abs(distance(a.a, b.b) - distance(a.a, a.b) - distance(b.a, b.b)) < policy.join) {
                    a.b = b.b;
                    strips.erase(strips.begin() + j);
                    j = i + 1;
                } else
                    ++j;
            }
        }
    }
    void resetPlanes() { planes_.clear(); }
    Id mechanism(std::uint32_t key) const { return ids_.at(key / 8); }
    // Limit subsequent traces to this conservative particle envelope until
    // the next call or reset. Time in seconds, velocity in world units/s.
    template <class Particles> void restrictTo(const Particles& parts, double seconds) {
        candidates_.clear();
        local_ = true;
        double x = 1e100, y = x, u = -x, v = -x;
        for (const auto& part : parts) {
            const auto dx = std::abs(part.velocity.x) * seconds, dy = std::abs(part.velocity.y) * seconds;
            x = std::min(x, part.point.x - dx);
            u = std::max(u, part.point.x + dx);
            y = std::min(y, part.point.y - dy);
            v = std::max(v, part.point.y + dy);
        }
        for (unsigned i = 0; i < strips.size(); ++i)
            if (touches(strips[i], x, y, u, v)) candidates_.push_back(i);
    }
    void unrestricted() { local_ = false; }
    std::optional<Impact> trace(const world::Walker& actor, Vec3 a, Vec3 b, bool planes = true) const {
        NearestImpact best;
        if (planes) {
            const auto room = actor.spaceAt({b.x, b.y});
            const auto add = [&](double z, double sign, Surface s) {
                if (auto h = horizontalContact(a, b, z, sign)) {
                    const auto id = policy_.separatePlanes
                                        ? planes_.try_emplace(z, std::uint32_t(planes_.size())).first->second
                                        : 0;
                    best.consider(h->time, {h->point, h->normal, id, s});
                }
            };
            if (b.z <= room.floor) add(room.floor, 1, Surface::Floor);
            if (b.z >= room.ceiling) add(room.ceiling, -1, Surface::Ceiling);
        }
        const auto x = std::min(a.x, b.x), y = std::min(a.y, b.y), u = std::max(a.x, b.x),
                   v = std::max(a.y, b.y);
        const auto test = [&](unsigned i) {
            const auto& s = strips[i];
            if (!touches(s, x, y, u, v)) return;
            if (auto h = verticalContact(a, b, s.a, s.b, s.lo, s.hi, true)) {
                Point p{h->point.x, h->point.y};
                if (policy_.trim > 0 && std::min(distance(p, s.a), distance(p, s.b)) <= policy_.trim) return;
                best.consider(h->time, {h->point, h->normal, i, Surface::Wall});
            }
        };
        if (const auto* near = nearby(x, y, u, v))
            for (auto i : *near)
                test(i);
        else
            for (unsigned i = 0; i < strips.size(); ++i)
                test(i);
        refresh(actor.doors);
        for (const auto& face : moving_) {
            const auto& s = face.panel;
            if (!touches(s, x, y, u, v)) continue;
            if (auto h = verticalContact(a, b, s.a, s.b, s.lo, s.hi, !policy_.twoSided)) {
                const double t = closestSegmentFraction(s.a, s.b, {h->point.x, h->point.y});
                best.consider(h->time, {h->point,
                                        h->normal,
                                        face.key,
                                        Surface::Wall,
                                        true,
                                        {face.left + t * face.width, 0, h->point.z - s.lo + face.bottom},
                                        {0, -1, 0}});
            }
        }
        if (best.time <= 1) return best.impact;
        return {};
    }
    // Extend only after a miss. Endpoint tolerance and units are chosen
    // by the profile. A stationary sample has no direction to extend.
    std::optional<Impact> traceExtended(const world::Walker& actor, Vec3 from, Vec3 to, double extension,
                                        double epsilon) const {
        auto hit = trace(actor, from, to);
        if (hit || !(extension > 0)) return hit;
        const auto x = to.x - from.x, y = to.y - from.y;
        const double distance = std::hypot(x, y);
        if (!distance || distance < epsilon) return {};
        const auto factor = extension / distance;
        return trace(actor, to, {to.x + x * factor, to.y + y * factor, to.z}, false);
    }
    std::optional<SurfacePose> resolve(const world::Mechanisms& doors, std::uint32_t key, Vec3 rest) const {
        const auto pose = doors.pose(mechanism(key));
        const auto part = key % 8 / 4;
        if (part >= pose.count) return {};
        const auto& leaf = pose.parts[part];
        const auto edge = world::leafEdge(leaf.corners(), world::LeafSide(key % 4));
        const auto a = edge.a, b = edge.b;
        const double d = distance(a, b);
        if (d < .1) return {};
        const FaceWindow span(leaf, key % 4 == 1);
        const double t = (rest.x - (key % 4 < 2 ? span.left : 0)) / d;
        return SurfacePose{{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, leaf.bottom + rest.z - span.bottom},
                           {(b.y - a.y) / d, (a.x - b.x) / d, 0},
                           true};
    }
};
}

namespace vortex::effects {
// Per-trigger accumulation. Index by a stable target identity. Rear marks
// use the exit point of the chord, reject moving receivers, and retain the
// nearest admitted gap. Ranges and budget are caller supplied.
struct ShotGroup {
    int hits = 0;
    Point sum{};
    double distance = 0, behind = std::numeric_limits<double>::infinity();
    std::optional<Impact> wall;
    void add(Point point, double d) {
        ++hits;
        sum.x += point.x;
        sum.y += point.y;
        distance += d;
    }
    void rear(std::optional<Impact> surface, Point origin, double d, double half, double reach, int& budget) {
        if (!surface || surface->attached || budget <= 0) return;
        const auto& p = surface->point;
        const double gap = std::hypot(origin.x - p.x, origin.y - p.y) - d - 2 * half;
        if (gap >= 0 && gap <= reach) {
            --budget;
            if (gap < behind) {
                behind = gap;
                wall = *surface;
            }
        }
    }
};
}
