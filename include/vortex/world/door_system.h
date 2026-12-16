#pragma once

#include "vortex/world/mechanism.h"

#include <limits>
#include <map>
#include <optional>

namespace vortex::world {

// Caller-owned instance. Bind unique IDs to valid, immutable configurations,
// then serialize commands, simulation and queries. The first member of a
// nonzero group defines its clock. Any member can trigger or block a group.
// Rebind after changing a configuration. No allocation during advance().
// See docs/mechanisms.md and tests/vortex/mechanisms.cpp.
class DoorSystem {
public:
    using Id = std::uint64_t;
    bool add(Id id,const Door& door) {
        if (!door.valid() || entries_.count(id)) return false;
        auto index = groups_.size();
        if (door.drive.group) index = links_.emplace(door.drive.group,index).first->second;
        if (index == groups_.size()) {
            groups_.push_back({});
            groups_.back().clock.reset(door.drive);
        }
        auto& members = groups_[index].members;
        members.push_back({id,door});
        entries_.emplace(id,index);
        return true;
    }
    Id leader(Id id) const { return groups_.at(entries_.at(id)).members.front().id; }
    const Mechanism& drive(Id id) const { return groups_.at(entries_.at(id)).drive(); }
    const Playback& state(Id id) const { return groups_.at(entries_.at(id)).clock; }
    Playback& state(Id id) { return groups_.at(entries_.at(id)).clock; }

    bool request(Id id,Order command,Trigger trigger,bool granted = false) {
        return state(id).request(drive(id),command,trigger,granted);
    }
    static double distance(const Door& d,Point p) {
        const auto q = closestSegmentPoint(d.frame.a,d.frame.b,p);
        return std::hypot(q.x-p.x,q.y-p.y);
    }
    std::optional<Id> nearest(const Cylinder& actor) const {
        std::optional<Id> result;
        auto best = std::numeric_limits<double>::infinity();
        for (const auto& group : groups_) if (group.drive().manual) {
            for (const auto& member : group.members) {
                const auto dist = distance(member.door,actor.center);
                if (dist < best && reachable(member.door,actor,dist)) {
                    result = member.id;
                    best = dist;
                }
            }
        }
        return result;
    }

    bool advance(double seconds,const std::optional<Cylinder>& actor,const std::vector<Cylinder>& obstacles) {
        if (!(seconds > 0) || !std::isfinite(seconds)) return false;
        bool moved = false;
        for (auto& group : groups_) {
            auto& clock = group.clock;
            if (clock.paused) continue;
            const auto& m = group.drive();
            if (m.proximity && actor) {
                for (const auto& member : group.members) {
                    const auto& d = member.door;
                    if (reachable(d,*actor,distance(d,actor->center))) {
                        clock.request(m,Order::open,Trigger::proximity);
                        break;
                    }
                }
            }
            const double before = clock.fraction;
            clock.advance(m,seconds,[&](double from,double to) {
                for (const auto& member : group.members) {
                    if (actor && sweptContact(member.door,*actor,from,to)) return true;
                    for (const auto& body : obstacles)
                        if (sweptContact(member.door,body,from,to)) return true;
                }
                return false;
            });
            moved |= clock.fraction != before;
        }
        return moved;
    }
private:
    struct Member { Id id; Door door; };
    struct Group {
        std::vector<Member> members;
        Playback clock;
        const Mechanism& drive() const { return members.front().door.drive; }
    };
    static bool reachable(const Door& d,const Cylinder& actor,double dist) {
        return actor.bottom < d.top && actor.top > d.bottom && dist <= d.drive.radius;
    }
    std::map<Id,std::size_t> links_,entries_;
    std::vector<Group> groups_;
};
}
