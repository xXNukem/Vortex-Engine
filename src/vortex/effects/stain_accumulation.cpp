#include "vortex/effects/effect_system.h"

#include <vortex/core/math/constants.h>
#include <vortex/core/math/random.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <utility>

namespace vortex::effects {
namespace {
using math::pi;
constexpr int resolution=StainLayer::resolution;

using math::random01;
using math::xorShift32;
struct UV { double u=0,v=0; };
UV coords(Vec3 p, Vec3 normal, Surface surface)
{
    // The local basis matches the decal renderer's unrotated axes.
    if (surface!=Surface::Wall) return {p.x,p.y};
    const double n=std::hypot(normal.x,normal.y);
    if (!(n>1e-10)) return {};
    return {(-normal.y*p.x+normal.x*p.y)/n,p.z};
}
// Paint in the tile's local UV space, never at render time. The perimeter
// includes small gaps and protrusions; an oval mask is deliberately avoided.
void paintBrush(StainLayer& layer, std::int64_t tileU, std::int64_t tileV,
                double x, double y, double radiusX, double radiusY, double rotation,
                std::uint32_t material, unsigned intensity, std::uint8_t shade,
                std::uint32_t seed, double edgeRoughness, double tileWorld)
{
    if (!(radiusX>0) || !(radiusY>0)) return;
    const double cx=(x-tileU*tileWorld)/tileWorld*resolution;
    const double cy=(y-tileV*tileWorld)/tileWorld*resolution;
    const double rx=radiusX/tileWorld*resolution,ry=radiusY/tileWorld*resolution;
    const double extent=std::max(rx,ry)*1.5+1;
    if (!std::isfinite(cx) || !std::isfinite(cy) || !std::isfinite(extent) ||
        !std::isfinite(edgeRoughness)) return;
    const auto bound=[](double t) { return int(std::clamp(t,0.,double(resolution))); };
    const int left=bound(std::floor(cx-extent));
    const int right=bound(std::ceil(cx+extent+1));
    const int top=bound(std::floor(cy-extent));
    const int bottom=bound(std::ceil(cy+extent+1));
    const double c=std::cos(rotation),s=std::sin(rotation);
    for(int iy=top;iy<bottom;++iy)for(int ix=left;ix<right;++ix) {
        const double xx=ix+.5-cx,yy=iy+.5-cy;
        const double dx=(xx*c+yy*s)/rx,dy=(-xx*s+yy*c)/ry;
        const double squared=dx*dx+dy*dy;
        // Deterministic contour disorder, not fresh per-frame noise. Branches
        // are composed from separate lobes; holes survive between droplets.
        const std::uint32_t hash=std::uint32_t(ix)*0x9e3779b9u ^
            std::uint32_t(iy)*0x85ebca6bu ^ seed*0xc2b2ae35u;
        const double roughness=1-edgeRoughness*.5+
            double((hash^(hash>>13))&255u)*(edgeRoughness/255.0);
        if(squared>=roughness*roughness)continue;
        const double falloff=1-std::sqrt(squared)/roughness;
        const unsigned coverage=std::min(255u,unsigned(intensity*std::clamp(falloff*1.9,0.0,1.0)));
        if(!coverage)continue;
        auto& current=layer.texels[std::size_t(iy)*resolution+ix];
        const unsigned previous=current.coverage;
        // As in the source game, stronger paint wins in an already painted
        // pixel. Equal hits remain saturated and never fade with wall-clock.
        if(coverage>=previous) {
            current.coverage=std::uint8_t(coverage);
            current.material=material;
            current.shade=shade;
        }
        layer.left=std::min(layer.left,ix);layer.top=std::min(layer.top,iy);
        layer.right=std::max(layer.right,ix+1);layer.bottom=std::max(layer.bottom,iy+1);
    }
}
std::int16_t orientation(double n) {
    return std::int16_t(std::clamp(std::lround(n*64.0),-64l,64l));
}
} // namespace

std::size_t System::TileHash::operator()(const TileKey& key) const noexcept {
    std::size_t value=std::hash<std::uint32_t>{}(key.id);
    const auto mix=[&](std::size_t v){value^=v+std::size_t(0x9e3779b9u)+(value<<6)+(value>>2);};
    mix(std::hash<std::int64_t>{}(key.u));mix(std::hash<std::int64_t>{}(key.v));
    mix(key.surface);mix(key.attached);mix(std::uint16_t(key.nx));mix(std::uint16_t(key.ny));
    return value;
}

void System::stamp(const Decal& mark)
{
    const double tileWorld=limits_.paint.tileWorld;
    if(mark.surface==Surface::Other || !(tileWorld>0) || !std::isfinite(tileWorld)) return;
    const Vec3 origin=mark.attached?mark.restPoint:mark.point;
    const UV hit=coords(origin,mark.normal,mark.surface);
    const double radius=std::max(mark.width,mark.height)*.68;
    if(!std::isfinite(hit.u)||!std::isfinite(hit.v)||!std::isfinite(radius)||
       !(radius>0)||radius>10000)return;
    // Check both ends of each footprint before converting to tile coordinates.
    const auto tileRange = [radius,tileWorld](double position, std::int64_t& first, std::int64_t& last) {
        constexpr double limit = std::numeric_limits<std::int32_t>::max();
        const double low = (position - 2.2 * radius) / tileWorld;
        const double high = (position + 2.2 * radius) / tileWorld;
        if (low < -limit || high > limit) return false;
        first = std::int64_t(std::floor(low));
        last = std::int64_t(std::floor(high));
        return last - first <= 16;
    };
    std::int64_t u0, u1, v0, v1;
    if (!tileRange(hit.u, u0, u1) || !tileRange(hit.v, v0, v1)) return;

    // One deterministic pattern per impact across ALL touched tiles. This
    // avoids visible seams and preserves the shared seed across cells.
    struct Stroke {double u,v,rx,ry,angle; unsigned strength; std::uint8_t shade;std::uint32_t seed;};
    const auto& profile=limits_.paint;
    constexpr unsigned maxGroup=64;
    const unsigned lobeCount=std::min(profile.lobeCount,maxGroup);
    const unsigned dropletCount=std::min(profile.satelliteCount,maxGroup);
    // One bounded scratch buffer per impact, with only the active prefix filled.
    const unsigned strokeCount=1u+lobeCount+dropletCount;
    std::array<Stroke,1+2*maxGroup> strokes;
    std::uint32_t rng=mark.variation;
    const double a=mark.rotation;
    const double sx=std::clamp(mark.width/std::max(mark.width,mark.height),.32,1.0);
    const double sy=std::clamp(mark.height/std::max(mark.width,mark.height),.32,1.0);
    const double c=std::cos(a),s=std::sin(a);
    const auto place=[&](unsigned slot,double x,double y,double rx,double ry,unsigned strength) {
        const double shade=double(xorShift32(rng)%8);
        strokes[slot]={hit.u+x*c-y*s,hit.v+x*s+y*c,rx*sx,ry*sy,a+pi*(random01(rng)-.5)*.24,
            strength,std::uint8_t(shade),xorShift32(rng)};
    };
    // One center, eight displaced lobes and twelve satellites.
    // Smaller center / stronger asymmetry prevents a dominant oval silhouette.
    const double core=std::clamp(profile.centerRadius,.05,1.0);
    place(0,0,0,radius*core,radius*core*.78,235);
    // Both groups sample angle, distance and radius in the same order. Keep
    // the two final draws in their original argument positions in place().
    const auto scatter = [&](unsigned first, unsigned count, double minDistance, double maxDistance,
                             double small, double large, double aspect, unsigned baseStrength) {
        for (unsigned i = first; i < first + count; ++i) {
            const double theta = 2 * pi * random01(rng);
            const double distance = radius * (std::max(0.0, minDistance) +
                                              std::max(0.0, maxDistance - minDistance) * random01(rng));
            const double size = radius * (std::max(.01, small) + std::max(0.0, large - small) * random01(rng));
            place(i, std::cos(theta) * distance, std::sin(theta) * distance, size,
                  size * (aspect + .70 * random01(rng)), baseStrength + unsigned(random01(rng) * (255 - baseStrength)));
        }
    };
    scatter(1, lobeCount, profile.lobeDistanceMin, profile.lobeDistanceMax,
            profile.lobeRadiusMin, profile.lobeRadiusMax, .45, 150);
    scatter(1 + lobeCount, dropletCount, profile.dropletDistanceMin, profile.dropletDistanceMax,
            profile.dropletRadiusMin, profile.dropletRadiusMax, .60, 165);
    for(std::int64_t v=v0;v<=v1;++v)for(std::int64_t u=u0;u<=u1;++u){
        // Skip empty tiles: only allocate if some stroke intersects this tile.
        bool intersects=false;
        for(unsigned i=0;i<strokeCount;++i) {
            const auto& stroke=strokes[i];
            const double rr=std::max(stroke.rx,stroke.ry)*1.6;
            if(stroke.u+rr>=u*tileWorld && stroke.u-rr<=(u+1)*tileWorld &&
               stroke.v+rr>=v*tileWorld && stroke.v-rr<=(v+1)*tileWorld) {
                intersects=true;break;
            }
        }
        if(!intersects)continue;
        const TileKey key{mark.surfaceId,u,v,std::uint8_t(mark.surface),mark.attached,
                          std::int16_t(mark.surface==Surface::Wall?orientation(mark.normal.x):0),
                          std::int16_t(mark.surface==Surface::Wall?orientation(mark.normal.y):0)};
        const auto found=stainIndex_.find(key);
        std::size_t slot;
        if(found!=stainIndex_.end()) {
            slot=found->second;
            ++stats_.repaints;
        } else {
            if(stainIndex_.size()>=limits_.maxPaintTiles) {
                ++stats_.rejectedMarks;
                continue;
            }
            Decal tile=mark;
            tile.tileU=u;tile.tileV=v;
            tile.stain=std::make_shared<StainLayer>();
            tile.width=tile.height=tileWorld;tile.rotation=0;
            const Vec3 h=mark.surface==Surface::Wall?
                Vec3{-mark.normal.y,mark.normal.x,0}:Vec3{1,0,0};
            const Vec3 w=mark.surface==Surface::Wall?Vec3{0,0,1}:Vec3{0,1,0};
            const double n=std::hypot(h.x,h.y);
            if(n<1e-10)continue;
            const double du=(u+.5)*tileWorld-hit.u,dv=(v+.5)*tileWorld-hit.v;
            const Vec3 at{origin.x+h.x/n*du+w.x*dv,
                          origin.y+h.y/n*du+w.y*dv,
                          origin.z+h.z*du+w.z*dv};
            tile.restPoint=at;tile.point=at;
            if(mark.attached)tile.visible=true;
            decals_.push_back(std::move(tile));
            slot=decals_.size()-1;
            try {
                stainIndex_.emplace(key,slot);
            } catch (...) {
                decals_.pop_back();
                throw;
            }
            recordUsage();
        }
        auto& layer=*decals_[slot].stain;
        for(unsigned i=0;i<strokeCount;++i) {
            const auto& stroke=strokes[i];
            paintBrush(layer,u,v,stroke.u,stroke.v,stroke.rx,stroke.ry,stroke.angle,
                       mark.material,stroke.strength,stroke.shade,stroke.seed,
                       std::clamp(profile.edgeRoughness,0.0,.95),tileWorld);
        }
        ++layer.revision;
    }
}
} // namespace vortex::effects
