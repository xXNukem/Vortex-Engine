#pragma once
#include "vortex/world/walk_space.h"
#include "vortex/world/door_system.h"
#include "vortex/world/region_actor.h"
#include "vortex/world/player_motion.h"
#include "vortex/core/geometry/pose.h"
#include "vortex/core/geometry/region.h"
#include <memory>
#include <map>
#include <tuple>
#include <utility>
#include <string>

namespace vortex::world {
// Immutable ordered regions. A shared edge belongs to the first footprint.
struct WalkMap {
    std::vector<WalkBoundary> edges;
    struct Area {
        regions::Footprint shape;
        VerticalRange space;
    };
    std::vector<Area> areas;
    VerticalRange exterior{0, 64};
    std::optional<std::size_t> locate(Point p) const {
        for (std::size_t i = 0; i < areas.size(); ++i)
            if (areas[i].shape.contains(p)) return i;
        return {};
    }
    VerticalRange spaceAt(Point p) const {
        const auto i = locate(p);
        return i ? areas[*i].space : exterior;
    }
};

// A clock set per simulation. Mutate through advance or call changed after
// external state restoration. Identifiers remain stable for the whole map.
struct Mechanisms {
    DoorSystem system;
    std::uint64_t revision = 1;
    std::map<DoorSystem::Id, Door> definitions;
    void changed() { ++revision; }
    void bind(const std::map<DoorSystem::Id, Door>& data, bool retain = false) {
        DoorSystem next;
        for (const auto& pair : data)
            if (!next.add(pair.first, pair.second)) throw std::invalid_argument("Invalid mechanism");
        const auto initial = [](const Mechanism& drive) {
            return std::tie(drive.initial, drive.state, drive.group, drive.locked, drive.condition);
        };
        if (retain)
            for (const auto& pair : data) {
                const auto id = pair.first;
                if (next.leader(id) != id || !definitions.count(id) || system.leader(id) != id ||
                    initial(system.drive(id)) != initial(next.drive(id)))
                    continue;
                auto& current = next.state(id);
                current = system.state(id);
                current.fraction = std::min(current.fraction, next.drive(id).maximum);
                if (current.state == Phase::open && current.fraction < next.drive(id).maximum)
                    current.state = Phase::opening;
            }
        definitions = data;
        system = std::move(next);
        changed();
    }
    Pose pose(DoorSystem::Id id) const { return world::pose(definitions.at(id), system.state(id).fraction); }
    void scrub(DoorSystem::Id id, double fraction) {
        auto& clock = system.state(id);
        clock.seek(system.drive(id), fraction);
        clock.paused = true;
        changed();
    }
    bool advance(double dt, const std::optional<Cylinder>& user, const std::vector<Cylinder>& actors) {
        if (!system.advance(dt, user, actors)) return false;
        changed();
        return true;
    }
    bool overlaps(const Cylinder& body) const {
        for (const auto& pair : definitions)
            for (const auto& leaf : pose(pair.first))
                if (world::overlaps(leaf, body)) return true;
        return false;
    }
};

// One per moving body. The caller owns the sole XY/heading record and the
// clock. World units, radians, seconds. Serialize mutation. No window needed.
class Walking {
    std::shared_ptr<const WalkMap> map_;
    std::optional<WalkSpace> space_;
    std::vector<Pose> poses_;
    std::vector<Segment> barriers_;
    std::uint64_t revision_ = 0;
    double cachedZ_ = 0;
    WalkProfile profile_{};

public:
    bool collision = true, gravity = false;
    float walkSpeed = 96;
    double lift = 0, fallSpeed = 0, eyeOffset = 32, bodyHeight = 40, maxStep = 8, acceleration = 384,
           maxTick = .1;
    SlideSettings slide{8., .01, 6};
    Retry retry = Retry::lateral;
    Occupancy occupancy = Occupancy::swept;
    Overlap recovery = Overlap::escape;
    void bindMap(std::shared_ptr<const WalkMap> m) {
        map_ = std::move(m);
        space_.reset();
        revision_ = 0;
    }
    VerticalRange spaceAt(Point p) const { return map_ ? map_->spaceAt(p) : VerticalRange{0, 64}; }
    const std::vector<Segment>& barriers() const { return barriers_; }
    void refresh(Pose2D state, const Mechanisms& doors) {
        const auto& a = profile_.slide;
        const bool reset =
            !space_ || profile_.height != bodyHeight || profile_.step != maxStep ||
            a.radius != slide.radius || a.skin != slide.skin || a.maxContacts != slide.maxContacts ||
            a.initialOverlap != slide.initialOverlap || a.motionTolerance != slide.motionTolerance ||
            a.normalTolerance != slide.normalTolerance || a.approachTolerance != slide.approachTolerance;
        if (reset) {
            profile_ = {slide, bodyHeight, maxStep};
            if (map_)
                space_.emplace(profile_, map_->edges);
            else
                space_.emplace(profile_, std::vector<WalkBoundary>{});
        }
        const auto z = spaceAt({state.x, state.y}).floor;
        if (!reset && revision_ == doors.revision && z == cachedZ_) return;
        if (reset || revision_ != doors.revision) {
            poses_.clear();
            for (const auto& entry : doors.definitions)
                poses_.push_back(doors.pose(entry.first));
        }
        space_->barriers(barriers_, poses_, z, reset);
        revision_ = doors.revision;
        cachedZ_ = z;
    }
    double eye(Pose2D state, double offset = 0) const {
        const auto space = spaceAt({state.x, state.y});
        const auto gap = space.ceiling - space.floor;
        const auto margin = std::min(.01, gap / 2);
        return space.floor + std::clamp(eyeOffset + offset + lift, margin, gap - margin);
    }
    WalkBlock placement(Point p) const {
        return space_ ? space_->placement({p}, spaceAt(p), poses_, {}) : WalkBlock::invalid;
    }
    std::string rejection(Point p) const {
        const auto r = placement(p);
        if (r == WalkBlock::clearance)
            return "clearance " + std::to_string(spaceAt(p).clearance()) + " < height " +
                   std::to_string(bodyHeight);
        if (r == WalkBlock::door) return "moving leaf intersects body";
        if (r == WalkBlock::wall)
            for (auto line : space_->fixed()) {
                auto q = closestSegmentPoint(line.a, line.b, p);
                const auto d = std::hypot(q.x - p.x, q.y - p.y);
                if (d < slide.radius)
                    return "wall at (" + std::to_string(q.x) + ", " + std::to_string(q.y) + "), distance " +
                           std::to_string(d) + " < radius " + std::to_string(slide.radius);
            }
        return "invalid placement";
    }
    bool overlaps(Point p) const { return placement(p) != WalkBlock::none; }
    bool placeAt(Pose2D& state, Pose2D next, const Mechanisms& doors) {
        refresh(state, doors);
        if (!std::isfinite(next.x) || !std::isfinite(next.y) || !std::isfinite(next.angle) ||
            (collision && overlaps({next.x, next.y})))
            return false;
        lift = fallSpeed = 0;
        state = next;
        refresh(state, doors);
        return true;
    }
    void settle(double dt) {
        if (!gravity) return;
        auto next = WalkSpace::settle({{}, lift, fallSpeed}, std::min(dt, maxTick), acceleration);
        lift = next.lift;
        fallSpeed = next.downSpeed;
    }
    WalkResult step(Pose2D& state, const Mechanisms& doors, double forward, double right, double seconds,
                    const std::vector<Cylinder>& actors = {}) {
        refresh(state, doors);
        const auto x = std::cos(state.angle), y = std::sin(state.angle);
        const auto delta = [&](double f) {
            const auto length =
                walkSpeed * std::clamp(seconds, 0., maxTick) / std::max(1., std::hypot(f, right));
            return Point{length * (f * x + right * y), length * (f * y - right * x)};
        };
        auto motion = delta(forward);
        if (!collision) {
            state.x += motion.x;
            state.y += motion.y;
            return {{{state.x, state.y}, lift, fallSpeed}, WalkBlock::none, false};
        }
        auto result = space_->transform(
            {{state.x, state.y}, lift, fallSpeed}, motion, [&](Point p) { return spaceAt(p); }, barriers_,
            actors, retry, gravity, delta(0), occupancy, recovery);
        state.x = result.state.xy.x;
        state.y = result.state.xy.y;
        lift = result.state.lift;
        fallSpeed = result.state.downSpeed;
        return result;
    }
};

struct BodyProfile {
    WalkProfile walk{{8, .01, 6}, 40, 8};
    double eye = 32, acceleration = 384;
    float speed = 96, run = 144;
    double gain = 1, deadZone = 0, movingThreshold = 0, firstStride = 32, spacing = 32;
};
// Ready-to-use planar player. Rendering observes pose and eyeZ only.
struct Walker : Walking {
    Pose2D pose{};
    double forwardSpeed{}, rightSpeed{}, gait{};
    bool moving = false;

private:
    BodyProfile controls_;
    StrideCadence cadence_{controls_.firstStride, controls_.spacing};
    std::vector<Cylinder> occupants;
    template <class Actors, class Project> void collect(const Actors& actors, Project project) {
        occupants.clear();
        for (const auto& actor : actors)
            if (auto c = project(actor)) occupants.push_back(*c);
    }

public:
    // Configure before binding a map. Input gain and dead zone are per
    // fixed simulation tick. Stride thresholds use world units.
    void configure(const BodyProfile& p) {
        if (!(p.gain >= 0 && p.gain <= 1 && p.deadZone >= 0 && p.movingThreshold >= 0 && p.speed > 0 &&
              p.run > 0 && std::isfinite(p.speed) && std::isfinite(p.run) && p.eye > 0 &&
              p.eye <= p.walk.height && p.acceleration >= 0))
            throw std::invalid_argument("Invalid body controls");
        cadence_ = StrideCadence(p.firstStride, p.spacing);
        controls_ = p;
        forwardSpeed = rightSpeed = gait = 0;
        moving = false;
        slide = p.walk.slide;
        maxStep = p.walk.step;
        bodyHeight = p.walk.height;
        eyeOffset = p.eye;
        gravity = p.acceleration > 0;
        acceleration = p.acceleration;
        walkSpeed = p.speed;
    }
    Cylinder body() const {
        const auto z = spaceAt({pose.x, pose.y}).floor;
        return {{pose.x, pose.y}, slide.radius, z, z + bodyHeight};
    }
    bool blockedSpawn(Point p, double radius) const {
        return overlaps(p) || std::hypot(p.x - pose.x, p.y - pose.y) < radius + slide.radius;
    }
    Mechanisms doors;
    void bind(std::shared_ptr<const WalkMap> map, const std::map<DoorSystem::Id, Door>& definitions) {
        doors.bind(definitions);
        bindMap(std::move(map));
        refresh(pose, doors);
    }
    double eyeZ() const { return eye(pose); }
    bool place(Pose2D next) { return placeAt(pose, next, doors); }
    void synchronize() { refresh(pose, doors); }
    bool advanceDoors(double dt, const Cylinder& user, const std::vector<Cylinder>& actors) {
        if (!doors.advance(dt, user, actors)) return false;
        synchronize();
        return true;
    }
    // Project live entities to optional blocking cylinders. These queries
    // are synchronous. No entity references survive the call.
    template <class Actors, class Project>
    bool advanceOccupiedDoors(double dt, const Actors& actors, Project project) {
        collect(actors, project);
        return advanceDoors(dt, body(), occupants);
    }
    // Returns the number of footsteps. Gait is in radians, velocities
    // are filtered fractions of the configured walking or running speed.
    template <class Actors, class Project>
    std::uint64_t locomotion(double forward, double right, bool run, double dt, const Actors& actors,
                             Project project) {
        if (!(dt > 0 && std::isfinite(dt) && std::isfinite(forward) && std::isfinite(right))) return 0;
        const auto start = pose;
        forwardSpeed += (forward - forwardSpeed) * controls_.gain;
        rightSpeed += (right - rightSpeed) * controls_.gain;
        walkSpeed = run ? controls_.run : controls_.speed;
        if (std::hypot(forwardSpeed, rightSpeed) > controls_.deadZone) {
            collect(actors, project);
            step(pose, doors, forwardSpeed, rightSpeed, dt, occupants);
        }
        settle(dt);
        const auto d = std::hypot(start.x - pose.x, start.y - pose.y);
        gait += d * math::pi / controls_.spacing;
        moving = d > controls_.movingThreshold;
        return cadence_.advance(d);
    }
    template <class Actors, class Project>
    RegionActorStep advanceActor(RegionActorPose& body, Point target, double distance, SlideSettings settings,
                                 double height, double maxRise, double minimum, bool testLeaves,
                                 const Actors& actors, Project project) const {
        const auto start = body.position;
        const auto base = spaceAt(start).floor;
        const auto blocked = [&](Point p, const Cylinder& c) {
            return blocksPath(start, p, settings.radius, c, occupancy, recovery);
        };
        RegionActorMotion motion{barriers(), settings, 3600};
        return motion.advance(
            body, {distance, target}, [&](Point p, std::size_t) -> std::optional<ActorRegion> {
                const auto z = spaceAt(p);
                if (z.clearance() < height || z.floor < minimum || std::abs(z.floor - base) > maxRise ||
                    (testLeaves && doors.overlaps({p, settings.radius, z.floor, z.floor + height})) ||
                    blocked(p, {{pose.x, pose.y}, slide.radius, 0, 0}))
                    return {};
                for (const auto& other : actors)
                    if (auto c = project(other))
                        if (blocked(p, *c)) return {};
                return ActorRegion{};
            });
    }
};
}
