#pragma once

#include <vortex/core/frame_sequence.h>
#include <vortex/core/geometry/slide.h>
#include <vortex/effects/contact.h>
#include <vortex/effects/projectile_motion.h>
#include <vortex/render/first_person/sprites/billboard_query.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <stdexcept>
#include <vector>

namespace vortex::effects {

// Horizontal flight in world units. Angle is in radians from +X toward +Y.
// A life of zero allows unlimited flight. Impact frames begin on the contact
// step and have their own lifetime. Zero impact frames retires on contact.
// Offset is visual only, positive to the right and down at the first step.
struct RayLaunch {
    Vec3 origin;
    double angle{},distance=1;
    unsigned impactFrames=1,life{},style{};
    Point offset{};
};

enum class RaySurface { wall, leaf, target };
struct RayTarget { std::size_t id; double distance; };
// Closest point on a finite horizontal ray, with strict radial grazing.
// The caller chooses target, vertical eligibility and axial separation.
inline std::optional<RayTarget> closestRayTarget(std::size_t id,Point origin,Point ray,double range,
                                                 Point centre,double radius,double separation) {
    if (!(range>=0 && radius>0 && separation>=0)) return {};
    const auto t=closestSegmentFraction(origin,{origin.x+ray.x*range,origin.y+ray.y*range},centre)*range;
    if (std::hypot(centre.x-(origin.x+t*ray.x),centre.y-(origin.y+t*ray.y))<radius)
        return RayTarget{id,std::max(0.,t-separation)};
    return {};
}
struct RayContact {
    double distance; // Committed travel within this step, including separation.
    RaySurface surface;
    std::size_t target{}; // Valid for RaySurface::target.
};

struct RayProjectile : RayFlight {
    double z,angle,distance;
    unsigned impactFrames,life,style;
    Point offset;
    unsigned phase{}; // 0 in flight, then 1..impactFrames while stationary.
    std::optional<RayContact> contact;
    Point direction() const { return {std::cos(angle),std::sin(angle)}; }
};

// All geometry is optional and borrowed for the update. A viewpoint enables
// directed testing of moving leaves. Skin separates impacts from surfaces.
// A positive lookAhead converges a launch offset to the nearest contact.
// The optional window retires out-of-view shots before the impact callback.
struct RayScene {
    const std::vector<Segment>* walls{};
    const std::vector<Segment>* leaves{};
    std::optional<Point> leafView{};
    double skin{},lookAhead{};
    std::optional<sprites::BillboardWindow> window{};
};

struct ProjectileImage { std::size_t image; double height; };
enum class RayExit { outsideRange, outsideWidth, expired, impactComplete };

// Supply overrides by deriving a policy, with no virtual dispatch. target is a
// read-only query on [0,range) and may also run for visual convergence. impact
// runs once, after movement and visibility, before publishing the first image.
// The other notifications observe the committed step, published sprite and
// retirement, respectively. All borrowed references expire at callback return.
struct RayPolicy {
    std::optional<RayTarget> target(const RayProjectile&,Point,Point,double) const { return {}; }
    void impact(std::size_t,const RayProjectile&,const RayContact&) const {}
    ProjectileImage image(const RayProjectile& p) const { return {std::size_t(p.style)+p.phase,1}; }
    void sampled(std::size_t,const RayProjectile&,double /* forward if window supplied */) const {}
    void published(std::size_t,const RayProjectile&,const sprites::Instance&) const {}
    void retired(std::size_t,RayExit) const {}
};

// One simulation thread owns the pool and its clock. Keep the output vector
// to redraw the last published poses between steps. No simulation decision
// reads this output. Policies must not re-enter or mutate the pool or poses.
// See tests/vortex/flight_system.cpp and the installed room.
template<std::size_t Capacity>
class RayProjectiles {
public:
    std::size_t size() const { return slots_.size(); }
    bool full() const { return size()==Capacity; }

    // Reject invalid launches and full pools without changing the state.
    // The returned slot is stable until retirement and may then be reused.
    std::optional<std::size_t> launch(RayLaunch shot) {
        const auto slot=slots_.firstFree();
        if (!slot || !(shot.distance>0) || !std::isfinite(shot.distance) ||
            !std::isfinite(shot.origin.x) || !std::isfinite(shot.origin.y) ||
            !std::isfinite(shot.origin.z) || !std::isfinite(shot.angle) ||
            !std::isfinite(shot.offset.x) || !std::isfinite(shot.offset.y)) return {};
        slots_.admit(*slot,{{shot.origin.x,shot.origin.y,0},shot.origin.z,shot.angle,shot.distance,
                             shot.impactFrames,shot.life,shot.style,shot.offset,0,{}});
        return slot;
    }

    // One simulation step in ascending slot order. Equal-distance contacts
    // prefer a moving leaf, then a wall, then a target. Even the last image
    // occupies a full step after its slot is freed. Errors in scene parameters
    // throw before changing the pool or poses. A missing image suppresses
    // drawing only (select a nonpositive image height).
    template<class Policy=RayPolicy>
    void advance(const RayScene& scene,std::vector<sprites::Instance>& poses,const Policy& policy={}) {
        validate(scene);
        finalInterval_=false;
        poses.clear();
        slots_.advanceRays([](const RayProjectile& p)->std::optional<RayDisplacement> {
            if (p.contact) return {};
            return RayDisplacement{p.direction(),p.distance};
        },[&](const auto& p,Point origin,Point ray,double range) {
            return trace(scene,policy,p,origin,ray,range,false);
        },[&](std::size_t slot,RayProjectile& p,const std::optional<RayContact>& hit) {
            if (hit) p.contact=hit;
            if (p.contact) ++p.phase;
            const auto view=scene.window ? scene.window->project({p.x,p.y})
                : sprites::AnchorProjection{0,sprites::AnchorVisibility::visible};
            policy.sampled(slot,p,view.forward);
            const auto retire=[&](RayExit reason) { policy.retired(slot,reason); return false; };
            if (view.visibility==sprites::AnchorVisibility::outsideRange) return retire(RayExit::outsideRange);
            if (view.visibility==sprites::AnchorVisibility::outsideWidth) return retire(RayExit::outsideWidth);
            if (hit) {
                policy.impact(slot,p,*hit);
                if (!p.impactFrames) return retire(RayExit::impactComplete);
            }
            const auto image=policy.image(p);
            if (image.height>0) {
                poses.push_back(sprite(p,scene,policy,image));
                policy.published(slot,p,poses.back());
            }
            if (p.contact) {
                if (p.phase==p.impactFrames) {
                    finalInterval_=true;
                    return retire(RayExit::impactComplete);
                }
            } else if (p.life && !--p.life) {
                finalInterval_=true;
                return retire(RayExit::expired);
            }
            return true;
        });
    }

    // Optional elapsed-time route. Supply active seconds and a positive period
    // in seconds, tolerance in frames. Complete the due steps, then invoke
    // admit once (it may launch shots). An idle sequence steps immediately.
    // New shots in a running sequence wait for the next tick. Excess elapsed
    // time at the end of a sequence is discarded, as in FixedFrameClock::run.
    // While idle no elapsed time is consumed or validated. A running clock
    // rejects invalid intervals before admission or simulation.
    template<class Policy,class Admit>
    void update(double elapsed,double period,double tolerance,const RayScene& scene,
                std::vector<sprites::Instance>& poses,const Policy& policy,Admit admit) {
        validate(scene);
        const auto active=[&]{return size()!=0 || finalInterval_;};
        if (active()) {
            clock_.run(elapsed,period,tolerance,[&]{
                advance(scene,poses,policy);
                return active();
            });
        }
        const bool idle=!active();
        admit();
        if (idle && size()) advance(scene,poses,policy);
    }

private:
    static void validate(const RayScene& scene) {
        if ((scene.leafView && (!std::isfinite(scene.leafView->x) || !std::isfinite(scene.leafView->y))) ||
            !(scene.skin>=0 && scene.lookAhead>=0) ||
            !std::isfinite(scene.skin) || !std::isfinite(scene.lookAhead))
            throw std::invalid_argument("Invalid projectile scene");
        if (scene.window) {
            const auto& w=*scene.window;
            if (!std::isfinite(w.camera.x) || !std::isfinite(w.camera.y) || !std::isfinite(w.camera.angle) ||
                !(w.width>0 && w.focal>0 && w.limit>0 && w.depthBias>=0) ||
                !std::isfinite(w.width) || !std::isfinite(w.focal) || !std::isfinite(w.depthBias))
                throw std::invalid_argument("Invalid projectile window");
        }
    }

    template<class Policy>
    static std::optional<RayContact> trace(const RayScene& scene,const Policy& policy,
            const RayProjectile& p,Point origin,Point ray,double range,bool preview) {
        auto surface=RaySurface::wall;
        std::optional<double> distance;
        if (scene.walls) distance=nearestSegmentDistance(*scene.walls,origin,ray,range);
        if (scene.leaves) {
            if (auto leaf=nearestSegmentDistance(*scene.leaves,origin,ray,distance.value_or(range),scene.leafView)) {
                surface=RaySurface::leaf;
                distance=leaf;
            }
        }
        // Real steps include the far endpoint in the absence of a barrier.
        const auto bound=distance.value_or(preview ? range :
            std::nextafter(range,std::numeric_limits<double>::infinity()));
        if (const auto hit=policy.target(p,origin,ray,bound);
            hit && hit->distance>=0 && hit->distance<bound)
            return RayContact{hit->distance,RaySurface::target,hit->id};
        if (!distance) return {};
        return RayContact{std::max(0.,*distance-(preview ? 0 : scene.skin)),surface};
    }

    template<class Policy>
    static sprites::Instance sprite(const RayProjectile& p,const RayScene& scene,
                                    const Policy& policy,ProjectileImage image) {
        const bool target=p.contact && p.contact->surface==RaySurface::target;
        sprites::Instance pose{p.x,p.y,p.z,image.height,image.image,false,false,p.contact && !target,target};
        if (p.contact || (p.offset.x == 0 && p.offset.y == 0)) return pose;
        const auto ray=p.direction();
        double blend=1;
        if (scene.lookAhead>0) {
            if (const auto hit=trace(scene,policy,p,{p.x,p.y},ray,scene.lookAhead,true)) {
                const double extent=hit->distance+std::max(0.,p.traveled-p.distance);
                blend=extent>0 ? hit->distance/extent : 0;
            }
        }
        pose.x+=ray.y*p.offset.x*blend;
        pose.y-=ray.x*p.offset.x*blend;
        pose.z-=p.offset.y*blend;
        return pose;
    }

    ProjectileSlots<RayProjectile,Capacity> slots_;
    FixedFrameClock clock_;
    bool finalInterval_{};
};
}
