#include "vortex/effects/impact_response.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace vortex::effects {
namespace {
constexpr double pi=3.14159265358979323846;
double clamp01(double x) { return std::clamp(x,0.0,1.0); }
double lerp(double a,double b,double t) { return a+(b-a)*t; }
std::uint32_t next(std::uint32_t& s)
{
    if (!s) s=0x9e3779b9u;
    s^=s<<13;s^=s>>17;s^=s<<5;return s;
}
double random01(std::uint32_t& s) { return (next(s)>>8)*(1.0/16777216.0); }
bool finite(Vec3 v) { return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z); }
Vec3 normalized(Vec3 v)
{
    const double length=std::sqrt(v.x*v.x+v.y*v.y+v.z*v.z);
    if (!(length>1e-10)||!std::isfinite(length)) return {1,0,0};
    return {v.x/length,v.y/length,v.z/length};
}
}

ImpactResponse emitImpact(System& system,const DamageEvent& e,const ImpactPreset& p)
{
    ImpactResponse result;
    if (!finite(e.point)||!finite(e.direction)||
        !std::isfinite(e.damage)||!std::isfinite(e.healthBefore)||
        !std::isfinite(e.maximumHealth)||!std::isfinite(e.impulse)||
        !std::isfinite(e.explosionRadius)||!std::isfinite(e.radiality)||
        !std::isfinite(e.intensity)||e.intensity<=0||
        p.minParticles>p.maxParticles||!p.hardCap||
        !std::isfinite(p.speedMin)||!std::isfinite(p.speedMax)||p.speedMin<0||p.speedMax<p.speedMin||
        !std::isfinite(p.lifetime)||p.lifetime<=0||
        !std::isfinite(p.gravity)||!std::isfinite(p.horizontalDamping)||p.horizontalDamping<0||
        !std::isfinite(p.markSizeMin)||!std::isfinite(p.markSizeMax)||p.markSizeMin<=0||p.markSizeMax<p.markSizeMin||
        !std::isfinite(p.decalChance)||p.decalChance<0||p.decalChance>1||
        !std::isfinite(p.coneMin)||!std::isfinite(p.coneMax)||p.coneMin<0||p.coneMax>pi||p.coneMax<p.coneMin||
        !std::isfinite(p.referenceImpulse)||p.referenceImpulse<=0||
        !std::isfinite(p.referenceExplosionRadius)||p.referenceExplosionRadius<=0||
        !p.materialVariants||p.firstMaterial>std::numeric_limits<std::uint32_t>::max()-(p.materialVariants-1)||
        !std::isfinite(p.backSprayFraction)||p.backSprayFraction<0||p.backSprayFraction>1||
        !std::isfinite(p.originJitter)||p.originJitter<0||p.originJitter>10000) return result;

    const double maximum=std::max(1.0,e.maximumHealth),damage=std::max(0.0,e.damage);
    const double relative=clamp01(damage/maximum);
    const double overkill=clamp01(std::max(0.0,damage-std::max(0.0,e.healthBefore))/maximum);
    const double impulse=clamp01(std::max(0.0,e.impulse)/p.referenceImpulse);
    const double explosion=clamp01(std::max(0.0,e.explosionRadius)/p.referenceExplosionRadius);
    const double hits=clamp01(double(std::max(1u,e.hitCount))/10.0);
    // Port of Outpost 33's weighted response calculation (0.40/0.20/0.15/0.15/0.10).
    result.severity=clamp01(relative*.40+overkill*.20+impulse*.15+explosion*.15+hits*.10);
    result.radiality=clamp01(std::max(e.radiality,explosion));
    const double total=lerp(double(p.minParticles),double(p.maxParticles),result.severity)*std::clamp(e.intensity,0.0,3.0);
    result.requested=std::min(p.hardCap,unsigned(std::clamp(std::lround(total),0l,long(p.hardCap))));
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
        burst.seed=next(seed);
        result.emitted+=system.emit(burst);
    }
    return result;
}
} // namespace vortex::effects
