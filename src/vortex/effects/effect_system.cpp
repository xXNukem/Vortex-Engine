#include <vortex/core/math/random.h>
#include "vortex/effects/effect_system.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace vortex::effects {
namespace {
constexpr double pi = 3.14159265358979323846;
Vec3 add(Vec3 a, Vec3 b) { return {a.x+b.x,a.y+b.y,a.z+b.z}; }
Vec3 scale(Vec3 a, double s) { return {a.x*s,a.y*s,a.z*s}; }
double dot(Vec3 a, Vec3 b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
Vec3 cross(Vec3 a, Vec3 b)
{
    return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};
}
Vec3 unit(Vec3 p)
{
    const double length=std::sqrt(dot(p,p));
    return std::isfinite(length) && length>1e-12 ? scale(p,1.0/length) : Vec3{1,0,0};
}
using math::random01;
using math::xorShift32;
bool finite(Vec3 p) { return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z); }
}

System::System(Limits limits):limits_(limits)
{
    particles_.reserve(std::min(limits_.maxParticles,std::size_t(4096)));
    decals_.reserve(std::min(limits_.maxDecals,std::size_t(4096)));
}

void System::clear()
{
    particles_.clear();decals_.clear();stainIndex_.clear();sequence_=1;
}

unsigned System::emit(const Burst& burst)
{
    if (!finite(burst.origin) || !finite(burst.direction) || dot(burst.direction,burst.direction)<1e-20 ||
        !std::isfinite(burst.coneRadians) || burst.coneRadians<0 || burst.coneRadians>pi ||
        !std::isfinite(burst.speedMin) || !std::isfinite(burst.speedMax) ||
        burst.speedMin<0 || burst.speedMax<burst.speedMin ||
        !std::isfinite(burst.lifetime) || burst.lifetime<=0 ||
        !std::isfinite(burst.gravity) || !std::isfinite(burst.markSizeMin) ||
        !std::isfinite(burst.markSizeMax) || burst.markSizeMin<=0 ||
        burst.markSizeMax<burst.markSizeMin ||
        !std::isfinite(burst.decalChance) || burst.decalChance<0 || burst.decalChance>1 ||
        !std::isfinite(burst.horizontalDamping) || burst.horizontalDamping<0 ||
        !std::isfinite(burst.visualScale) || burst.visualScale<=0 || burst.visualScale>4 ||
        !std::isfinite(burst.originJitter) || burst.originJitter<0 || burst.originJitter>10000 ||
        !burst.materialVariants || burst.material>
        std::numeric_limits<std::uint32_t>::max()-(burst.materialVariants-1)) return 0;
    const auto available=limits_.maxParticles-particles_.size();
    const unsigned count=static_cast<unsigned>(std::min<std::size_t>(burst.count,available));
    if (!count) return 0;
    // Uniform solid-angle cone with a stable orthonormal basis; no radial stamp ring.
    const Vec3 axis=unit(burst.direction),reference=std::abs(axis.z)<0.9 ? Vec3{0,0,1} : Vec3{0,1,0};
    const Vec3 side=unit(cross(reference,axis)),up=cross(axis,side);
    std::uint32_t seed=burst.seed ? burst.seed : sequence_++;
    const double minCos=std::cos(burst.coneRadians);
    for (unsigned i=0;i<count;++i) {
        const double azimuth=2*pi*random01(seed),cosAngle=1-(1-minCos)*random01(seed);
        const double sine=std::sqrt(std::max(0.0,1-cosAngle*cosAngle));
        const Vec3 direction=add(scale(axis,cosAngle),add(scale(side,sine*std::cos(azimuth)),
                                                          scale(up,sine*std::sin(azimuth))));
        const double speed=burst.speedMin+(burst.speedMax-burst.speedMin)*random01(seed);
        // Spatially distributed emission prevents a flat green spot at the exact bullet location.
        // Random positions are generated once, never during rendering.
        const double az=2*pi*random01(seed), h=2*random01(seed)-1;
        const double radius=burst.originJitter*std::cbrt(random01(seed));
        const double sideLength=std::sqrt(std::max(0.0,1-h*h))*radius;
        const Vec3 origin=add(burst.origin,{sideLength*std::cos(az),sideLength*std::sin(az),h*radius});
        particles_.push_back({origin,scale(direction,speed),burst.lifetime,burst.gravity,
            burst.markSizeMin,burst.markSizeMax,burst.decalChance,burst.material,xorShift32(seed)});
        auto& particle=particles_.back();
        particle.material=burst.material+xorShift32(seed)%burst.materialVariants;
        particle.horizontalDamping=burst.horizontalDamping;
        particle.visualScale=burst.visualScale;
        particle.maxProjectedPixels=burst.maxProjectedPixels;
    }
    return count;
}

std::size_t System::emitJets(Vec3 origin,Point axis,double fallbackAngle,double tolerance,
                             const Burst* jets,std::size_t count)
{
    const double length=std::hypot(axis.x,axis.y);
    if (!jets || !(tolerance>=0) || !std::isfinite(length)) return 0;
    if (length>tolerance) { axis.x/=length; axis.y/=length; }
    else axis={std::cos(fallbackAngle),std::sin(fallbackAngle)};
    std::size_t emitted=0;
    for (std::size_t i=0;i<count && particles_.size()<limits_.maxParticles;++i) {
        auto jet=jets[i];
        const auto local=jet.direction;
        jet.origin=origin;
        jet.direction={axis.x*local.x-axis.y*local.y,axis.y*local.x+axis.x*local.y,local.z};
        emitted+=emit(jet);
    }
    return emitted;
}

void System::deposit(const Particle& particle, const Impact& impact)
{
    if ((!limits_.accumulateStains && !limits_.maxDecals) ||
        (limits_.accumulateStains && !limits_.maxDecals && !limits_.maxPaintTiles) ||
        !finite(impact.point) || !finite(impact.normal)) return;
    auto state=particle.randomState;
    if (random01(state)>=particle.decalChance) return;
    const double size=particle.markSizeMin+(particle.markSizeMax-particle.markSizeMin)*random01(state);
    // A grazing collision smears the fluid; frontal impacts rupture into
    // branched splashes. A small subset are compact drops. The mask itself
    // supplies irregular edges and detached satellite droplets.
    const double incidence=std::clamp(-dot(unit(particle.velocity),unit(impact.normal)),0.0,1.0);
    const double choice=random01(state);
    const auto shape=incidence<0.30 ? MarkShape::Streak :
        (choice<0.85 ? MarkShape::Splash : MarkShape::Drop);
    const double stretch=shape==MarkShape::Streak ? 1.55+random01(state)*1.10 :
                         .78+random01(state)*.56;
    const double width=size*stretch;
    const double height=size/(shape==MarkShape::Streak ? (1.1+random01(state)*.45) : stretch);
    Decal mark{impact.point,unit(impact.normal),impact.surfaceId,particle.material,xorShift32(state),
               impact.surface,shape,width,height,2*pi*random01(state),
               false,true,{},nullptr,0,0};
    if (impact.attached) { mark.attached=true; mark.restPoint=impact.restPoint; }
    if (limits_.accumulateStains) { stamp(mark); return; }
    if (decals_.size()==limits_.maxDecals) decals_.erase(decals_.begin());
    decals_.push_back(mark);
}

void System::update(double seconds, CollisionQuery collision)
{
    if (!std::isfinite(seconds) || seconds<=0) return;
    // No collision and no work if there are no live particles, even if marks persist.
    for (std::size_t i=0;i<particles_.size();) {
        auto& particle=particles_[i];
        const double dt=std::min(seconds,particle.lifetime);
        Vec3 next=add(particle.point,add(scale(particle.velocity,dt),{0,0,-0.5*particle.gravity*dt*dt}));
        bool done=false;
        if (collision.trace) {
            auto hit=collision.trace(collision.context,particle.point,next);
            if (hit && finite(hit->point)) { deposit(particle,*hit);done=true; }
        }
        particle.point=next;
        particle.velocity.z-=particle.gravity*dt;
        if (particle.horizontalDamping>0) {
            const double factor=std::exp(-particle.horizontalDamping*dt);
            particle.velocity.x*=factor;particle.velocity.y*=factor;
        }
        particle.lifetime-=dt;
        particle.age+=dt;
        if (done || particle.lifetime<=0) {
            particles_[i]=particles_.back();particles_.pop_back();
        } else ++i;
    }
}

void System::updateSurfaces(SurfaceQuery surfaces)
{
    if (!surfaces.resolve) return;
    for (auto& mark:decals_) {
        if (!mark.attached) continue;
        const auto pose=surfaces.resolve(surfaces.context,mark.surfaceId,mark.restPoint);
        if (!pose || !finite(pose->point) || !finite(pose->normal)) {
            mark.visible=false;
            continue;
        }
        mark.point=pose->point;
        mark.normal=pose->normal;
        mark.visible=pose->visible;
    }
}

} // namespace vortex::effects
