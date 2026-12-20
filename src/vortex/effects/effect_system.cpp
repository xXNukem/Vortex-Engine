#include "vortex/effects/effect_system.h"
#include "emission_checks.h"

#include <vortex/core/math/constants.h>
#include <vortex/core/math/random.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace vortex::effects {
namespace {
using math::pi;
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
using emission::finite;

bool validPattern(const Burst& burst)
{
    return burst.coneRadians>=0 && burst.coneRadians<=pi &&
           burst.visualScale>0 && burst.visualScale<=4 &&
           emission::validRanges(burst,burst.material);
}

bool validStep(const System& source,double seconds,const ContactProfile& profile)
{
    const auto fraction=[](double x) { return x>=0 && x<=1; };
    const auto nonnegative=[](double x) { return x>=0 && std::isfinite(x); };
    if (!std::isfinite(seconds) || seconds<=0 || profile.secondary==&source ||
        profile.mode<ContactMode::stop || profile.mode>ContactMode::bounce ||
        !fraction(profile.restitution) || !fraction(profile.tangentRetention) ||
        !nonnegative(profile.restSpeed) || !nonnegative(profile.separation) ||
        !profile.contactLimit || profile.contactLimit>32 ||
        (profile.markShape && *profile.markShape>MarkShape::Streak)) return false;
    return !profile.secondary || validPattern(profile.onContact);
}

void advanceVelocity(Particle& p,double seconds)
{
    p.velocity.z-=p.gravity*seconds;
    if (p.horizontalDamping>0) {
        const double factor=std::exp(-p.horizontalDamping*seconds);
        p.velocity.x*=factor;
        p.velocity.y*=factor;
    }
}

void emitSecondary(const ContactProfile& profile,const Particle& p,Vec3 normal,
                   unsigned contact,StepReport& report)
{
    auto burst=profile.onContact;
    burst.origin=p.point;
    burst.direction=normal;
    if (!burst.seed) {
        burst.seed=math::hash32(p.randomState^math::hash32(contact));
        if (!burst.seed) burst.seed=1;
    }
    const auto requested=burst.count;
    burst.count=static_cast<unsigned>(std::min<std::size_t>(
        requested,profile.maxSecondaryPerStep-report.emitted));
    const auto admitted=burst.count ? profile.secondary->emit(burst) : 0;
    report.emitted+=admitted;
    report.rejected+=requested-admitted;
}

// Return whether the particle survives. The query sweeps the chord of
// the ballistic arc, so its projected contact fraction sets the elapsed time.
bool resolveContact(Particle& p,const Impact& hit,Vec3 displacement,double& remaining,
                    unsigned contact,const ContactProfile& profile,StepReport& report)
{
    const double n2=dot(hit.normal,hit.normal);
    if (!(n2>1e-24) || !std::isfinite(n2)) return false;
    const double span=dot(displacement,displacement);
    const auto offset=add(hit.point,scale(p.point,-1));
    const double along=span>0 ? dot(offset,displacement)/span : 0;
    if (!std::isfinite(along)) return false;
    const double spent=remaining*std::clamp(along,0.,1.);
    advanceVelocity(p,spent);
    remaining-=spent;
    auto normal=unit(hit.normal);
    if (dot(normal,displacement)>0) normal=scale(normal,-1.);
    p.point=add(hit.point,scale(normal,profile.separation));
    if (!finite(p.point)) return false;
    if (profile.secondary) emitSecondary(profile,p,normal,contact,report);
    if (profile.mode==ContactMode::stop) return false;

    const auto perpendicular=scale(normal,dot(p.velocity,normal));
    const auto tangent=add(p.velocity,scale(perpendicular,-1.));
    p.velocity=add(scale(tangent,profile.tangentRetention),scale(perpendicular,-profile.restitution));
    if (profile.mode==ContactMode::rest || std::hypot(p.velocity.x,p.velocity.y,p.velocity.z)<=profile.restSpeed) {
        p.velocity={};
        p.gravity=0;
        remaining=0;
        ++report.resting;
    } else ++report.bounces;
    return true;
}
}

System::System(Limits limits):limits_(limits)
{
    limits_.maxParticles=std::min(limits.maxParticles,limits.maxPayloadBytes/sizeof(Particle));
    const auto remaining=limits.maxPayloadBytes-limits_.maxParticles*sizeof(Particle);
    const auto unit=sizeof(Decal)+(limits.accumulateStains ? sizeof(StainLayer) : 0);
    const auto count=limits.accumulateStains && limits.maxPaintTiles ? limits.maxPaintTiles : limits.maxDecals;
    const auto capacity=std::min(count,remaining/unit);
    if (limits.accumulateStains) limits_.maxPaintTiles=std::min(capacity,limits.atlasTiles);
    else limits_.maxDecals=capacity;
    particles_.reserve(std::min(limits_.maxParticles,std::size_t(4096)));
    const auto initial=std::min(limits.maxDecals,std::size_t(4096));
    decals_.reserve(std::min(initial,limits.accumulateStains ? limits_.maxPaintTiles : capacity));
}

Statistics System::statistics() const
{
    auto result=stats_;
    result.current={particles_.size(),decals_.size(),stainIndex_.size(),
        particles_.size()*sizeof(Particle)+decals_.size()*sizeof(Decal)+stainIndex_.size()*sizeof(StainLayer)};
    return result;
}

void System::recordUsage()
{
    const auto current=statistics().current;
    auto& peak=stats_.peak;
    peak.particles=std::max(peak.particles,current.particles);
    peak.marks=std::max(peak.marks,current.marks);
    peak.tiles=std::max(peak.tiles,current.tiles);
    peak.bytes=std::max(peak.bytes,current.bytes);
}

void System::clear()
{
    particles_.clear();
    decals_.clear();
    stainIndex_.clear();
    sequence_ = 1;
    stats_={};
}

unsigned System::emit(const Burst& burst)
{
    if (!finite(burst.origin) || !finite(burst.direction) || dot(burst.direction, burst.direction) < 1e-20 ||
        !validPattern(burst)) return 0;

    const auto available=limits_.maxParticles-particles_.size();
    const unsigned count=static_cast<unsigned>(std::min<std::size_t>(burst.count,available));
    stats_.rejectedParticles+=burst.count-count;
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
        // Consume the same three samples even when the jitter radius is zero.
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
    recordUsage();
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

unsigned EmissionClock::emit(System& system,const Burst& source,double rate,double seconds)
{
    if (!std::isfinite(rate) || rate<=0 || !std::isfinite(seconds) || seconds<=0) return 0;
    const double volume=carry_+rate*seconds;
    if (!std::isfinite(volume)) return 0;
    // Stabilize repeated fractional steps at a whole-particle boundary.
    const double down=std::floor(volume);
    const double nearest=std::ceil(volume);
    const double whole=nearest-volume<=32*std::numeric_limits<double>::epsilon() ? nearest : down;
    carry_=std::max(0.,volume-whole);
    if (whole<1) return 0;
    auto burst=source;
    burst.count=static_cast<unsigned>(std::min(whole,double(std::numeric_limits<unsigned>::max())));
    burst.seed=math::hash32(source.seed+ordinal_++);
    if (!burst.seed) burst.seed=1;
    return system.emit(burst);
}

void System::deposit(const Particle& particle, const Impact& impact, std::optional<MarkShape> overrideShape)
{
    if (!finite(impact.point) || !finite(impact.normal)) return;
    auto state=particle.randomState;
    if (random01(state)>=particle.decalChance) return;
    const double size=particle.markSizeMin+(particle.markSizeMax-particle.markSizeMin)*random01(state);
    // A grazing collision smears the fluid; frontal impacts rupture into
    // branched splashes. A small subset are compact drops. The mask itself
    // supplies irregular edges and detached satellite droplets.
    const double incidence=std::clamp(-dot(unit(particle.velocity),unit(impact.normal)),0.0,1.0);
    const double choice=random01(state);
    const auto shape=overrideShape.value_or(incidence<0.30 ? MarkShape::Streak :
        (choice<0.85 ? MarkShape::Splash : MarkShape::Drop));
    const double stretch=shape==MarkShape::Streak ? 1.55+random01(state)*1.10 :
                         .78+random01(state)*.56;
    const double width=size*stretch;
    const double height=size/(shape==MarkShape::Streak ? (1.1+random01(state)*.45) : stretch);
    Decal mark{impact.point,unit(impact.normal),impact.surfaceId,particle.material,xorShift32(state),
               impact.surface,shape,width,height,2*pi*random01(state),
               false,true,{},nullptr,0,0};
    if (impact.attached) { mark.attached=true; mark.restPoint=impact.restPoint; }
    if (limits_.accumulateStains) {
        if (impact.attached && finite(impact.restNormal) && dot(impact.restNormal,impact.restNormal)>1e-12)
            mark.normal=unit(impact.restNormal);
        if (!limits_.maxPaintTiles) { ++stats_.rejectedMarks; return; }
        stamp(mark);
        return;
    }
    if (decals_.size()==limits_.maxDecals) {
        if (!limits_.maxDecals || limits_.overflow==DecalOverflow::reject) {
            ++stats_.rejectedMarks;
            return;
        }
        decals_.erase(decals_.begin());
        ++stats_.retiredMarks;
    }
    decals_.push_back(mark);
    recordUsage();
}

void System::update(double seconds, CollisionQuery collision)
{
    if (particles_.empty() || !std::isfinite(seconds) || seconds<=0) return;
    integrate<false>(seconds,collision,{});
}

StepReport System::step(double seconds,CollisionQuery collision,const ContactProfile& profile)
{
    if (!validStep(*this,seconds,profile)) return {};
    return integrate<true>(seconds,collision,profile);
}

// The standard update always stops on first contact. Specialize that hot
// path without maintaining a second implementation of motion or retirement.
template<bool profiled>
StepReport System::integrate(double seconds,CollisionQuery collision,const ContactProfile& profile)
{
    StepReport report;
    report.accepted=true;
    for (std::size_t i=0;i<particles_.size();) {
        auto& p=particles_[i];
        const double dt=std::min(seconds,p.lifetime);
        double remaining=dt;
        bool remove=false;
        unsigned contacts=0;
        while (remaining>0) {
            if (profiled && profile.mode!=ContactMode::stop && p.gravity==0 &&
                p.velocity.x==0 && p.velocity.y==0 && p.velocity.z==0) break;
            const auto displacement=add(scale(p.velocity,remaining),{0,0,-.5*p.gravity*remaining*remaining});
            const auto next=add(p.point,displacement);
            if (!finite(next)) { remove=true; break; }
            const auto hit=collision.trace ? collision.trace(collision.context,p.point,next) : std::nullopt;
            if (!hit || !finite(hit->point)) {
                p.point=next;
                advanceVelocity(p,remaining);
                break;
            }
            ++report.contacts;
            ++contacts;
            if ((!profiled || profile.paint) && (!hit->attached || finite(hit->restPoint)))
                deposit(p,*hit,profile.markShape);
            if (!profiled || (profile.mode==ContactMode::stop && !profile.secondary)) { remove=true; break; }
            if (!resolveContact(p,*hit,displacement,remaining,contacts,profile,report)) {
                remove=true;
                break;
            }
            if (remaining>0 && contacts==profile.contactLimit) {
                ++report.saturated;
                break; // Discard untested residual motion, but age the full tick.
            }
        }
        p.lifetime-=dt;
        p.age+=dt;
        if (remove || p.lifetime<=0 || !finite(p.velocity)) {
            p=particles_.back();
            particles_.pop_back();
        } else ++i;
    }
    stats_.secondaryEmitted+=report.emitted;
    stats_.secondaryRejected+=report.rejected;
    return report;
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
