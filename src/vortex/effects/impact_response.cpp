#include "vortex/effects/impact_response.h"
#include "emission_checks.h"

#include <vortex/core/math/constants.h>
#include <vortex/core/math/random.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <cstdint>

namespace vortex::effects {
namespace {
using math::pi;
double clamp01(double x) { return std::clamp(x,0.0,1.0); }
double lerp(double a,double b,double t) { return a+(b-a)*t; }
using math::random01;
using math::xorShift32;
bool validEvent(const DamageEvent& event) {
    return emission::finite(event.point) && emission::finite(event.direction) &&
           std::isfinite(event.damage) && std::isfinite(event.healthBefore) &&
           std::isfinite(event.maximumHealth) && std::isfinite(event.impulse) &&
           std::isfinite(event.explosionRadius) && std::isfinite(event.radiality) &&
           std::isfinite(event.intensity) && event.intensity > 0;
}

bool validPreset(const ImpactPreset& preset) {
    return preset.minParticles <= preset.maxParticles && preset.hardCap &&
           preset.coneMin >= 0 && preset.coneMax >= preset.coneMin && preset.coneMax <= pi &&
           preset.backSprayFraction >= 0 && preset.backSprayFraction <= 1 &&
           emission::validRanges(preset, preset.firstMaterial);
}

Vec3 normalized(Vec3 v)
{
    const double length=std::sqrt(v.x*v.x+v.y*v.y+v.z*v.z);
    if (!(length>1e-10)||!std::isfinite(length)) return {1,0,0};
    return {v.x/length,v.y/length,v.z/length};
}
}

ImpactResponse emitImpact(System& system,const DamageEvent& e,const ImpactPreset& p)
{
    if (!validEvent(e) || !std::isfinite(p.referenceImpulse) || p.referenceImpulse<=0 ||
        !std::isfinite(p.referenceExplosionRadius) || p.referenceExplosionRadius<=0) return {};

    const double maximum=std::max(1.0,e.maximumHealth),damage=std::max(0.0,e.damage);
    const double relative=clamp01(damage/maximum);
    const double overkill=clamp01(std::max(0.0,damage-std::max(0.0,e.healthBefore))/maximum);
    const double impulse=clamp01(std::max(0.0,e.impulse)/p.referenceImpulse);
    const double explosion=clamp01(std::max(0.0,e.explosionRadius)/p.referenceExplosionRadius);
    const double hits=clamp01(double(std::max(1u,e.hitCount))/10.0);
    const auto weight=clamp01(relative*.40+overkill*.20+impulse*.15+explosion*.15+hits*.10);
    return emitSpray(system,{e.point,e.direction,weight,clamp01(std::max(e.radiality,explosion)),
                             e.intensity,e.seed},p);
}

ImpactResponse emitSpray(System& system,const Spray& e,const ImpactPreset& p)
{
    ImpactResponse result;
    if (!emission::finite(e.point) || !emission::finite(e.direction) ||
        !(e.strength>=0 && e.strength<=1) || !(e.radiality>=0 && e.radiality<=1) ||
        !std::isfinite(e.gain) || e.gain<=0 || !validPreset(p)) return result;
    result.severity=e.strength;
    result.radiality=e.radiality;
    const double total = lerp(double(p.minParticles), double(p.maxParticles), result.severity) *
                         std::clamp(e.gain, 0.0, 3.0);
    // A 32-bit long cannot represent the full unsigned particle budget.
    result.requested = static_cast<unsigned>(std::llround(std::min(total, double(p.hardCap))));
    if (!result.requested) return result;

    const Vec3 forward=normalized(e.direction);
    const Vec3 side=normalized({-forward.y,forward.x,0});
    std::uint32_t seed=e.seed ? e.seed : 1;
    // Split a hit into several related but nonidentical jets; only one origin.
    // Radial particles are optional; no circular wall stamping takes place.
    const unsigned jets=std::min(5u,result.requested);
    const double spread=clamp01(result.severity*.70+result.radiality*.30);
    const double speedScale=lerp(.8,2.4,result.severity);
    const double sizeScale=lerp(.9,1.5,result.severity);
    for (unsigned j=0;j<jets;++j) {
        const unsigned count=result.requested/jets+(j<result.requested%jets);
        const bool radial=j==jets-1 && result.radiality>.06;
        const double jitter=(random01(seed)-.5)*.8;
        const double vertical=.10+(.25+.55*spread)*random01(seed);
        Burst burst;
        burst.origin=e.point;
        // A fraction of the jets travel back toward the firing direction,
        // remaining visible rather than disappearing behind the target sprite.
        const bool backSpray=double(j)/double(jets)<p.backSprayFraction;
        const double direction=backSpray ? -1.0 : 1.0;
        burst.direction=radial ? Vec3{0,0,1} :
            Vec3{forward.x*direction+side.x*jitter,forward.y*direction+side.y*jitter,
                 forward.z*direction+vertical};
        burst.count=count;
        burst.coneRadians=radial ? pi :
            std::clamp(lerp(p.coneMin,p.coneMax,random01(seed))*(.8+spread*.65),0.0,pi);
        const double velocityScale=speedScale*(.7+random01(seed)*.75);
        burst.speedMin=p.speedMin*velocityScale;
        burst.speedMax=p.speedMax*velocityScale;
        burst.lifetime=p.lifetime*lerp(.85,1.6,result.severity)*(.85+.35*random01(seed));
        burst.gravity=p.gravity;
        burst.horizontalDamping=p.horizontalDamping;
        burst.visualScale=sizeScale*(.80+.45*random01(seed));
        burst.markSizeMin=p.markSizeMin*sizeScale;
        burst.markSizeMax=p.markSizeMax*sizeScale;
        burst.decalChance=p.decalChance;
        burst.originJitter=p.originJitter;
        burst.maxProjectedPixels=p.maxProjectedPixels;
        burst.material=p.firstMaterial;
        burst.materialVariants=p.materialVariants;
        burst.seed=xorShift32(seed);
        result.emitted+=system.emit(burst);
    }
    return result;
}


SplashProfile directedSplash(double scale, std::uint32_t firstMaterial, unsigned variants) {
    if (!(scale>0) || !std::isfinite(scale) || !variants || firstMaterial>UINT32_MAX-(variants-1))
        throw std::invalid_argument("Invalid splash scale or material range");
    SplashProfile result;
    result.axisTolerance*=scale;
    auto& p=result.contact;
    p.minParticles=22; p.maxParticles=48; p.hardCap=56;
    p.backSprayFraction=.45; p.originJitter=8*scale; p.maxProjectedPixels=5;
    p.speedMin=170*scale; p.speedMax=420*scale;
    p.lifetime=.62; p.gravity=260*scale; p.horizontalDamping=2.3;
    p.markSizeMin=10*scale; p.markSizeMax=29*scale; p.decalChance=.92;
    p.coneMin=.08; p.coneMax=.60;
    p.firstMaterial=firstMaterial; p.materialVariants=variants;
    const auto jet=[&](Vec3 axis, unsigned count, double cone, double slow, double fast,
                       double lifetime, double gravity, double small, double large,
                       double chance, std::uint32_t salt) {
        Burst b;
        b.direction=axis; b.count=count; b.coneRadians=cone;
        b.speedMin=slow*scale; b.speedMax=fast*scale;
        b.lifetime=lifetime; b.gravity=gravity*scale;
        b.markSizeMin=small*scale; b.markSizeMax=large*scale;
        b.decalChance=chance; b.material=firstMaterial; b.materialVariants=variants;
        b.seed=salt;
        return b;
    };
    result.release={{
        jet({-1,0,.35},46,1.05,520,930,1.10,230,28,78,.94,0),
        jet({.32,.95,.34},18,.82,720,1260,.86,240,12,41,.92,0x6a09e667u),
        jet({.78,-.40,.48},12,1.05,650,1130,.94,210,13,49,.87,0xbb67ae85u)
    }};
    return result;
}

ImpactResponse SplashProfile::hit(System& system, Vec3 point, double heading, double damage,
                                  double before, double maximum, std::uint32_t seed) const {
    DamageEvent event;
    event.point=point;
    event.direction={std::cos(heading),std::sin(heading),directionZ};
    event.damage=damage;
    event.healthBefore=before;
    event.maximumHealth=maximum;
    event.impulse=damage*impulsePerUnit;
    event.radiality=radiality;
    event.intensity=damage>=before ? fatalIntensity : 1.;
    event.seed=seed;
    return emitImpact(system,event,contact);
}

std::size_t SplashProfile::burst(System& system, Vec3 point, Point axis, double fallback,
                                 std::uint32_t seed) const {
    auto jets=release;
    for (auto& jet:jets) jet.seed=(seed^jet.seed)|1u;
    return system.emitJets(point,axis,fallback,axisTolerance,jets.data(),jets.size());
}
} // namespace vortex::effects
