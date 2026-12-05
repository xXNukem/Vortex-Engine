#include "vortex/effects/effect_system.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <functional>

namespace vortex::effects {
namespace {
constexpr double tileWorld = 96.0;
constexpr double pi = 3.14159265358979323846;
constexpr int resolution=StainLayer::resolution;

std::uint32_t randomWord(std::uint32_t& s)
{
    if (!s) s=0x9e3779b9u;
    s^=s<<13;s^=s>>17;s^=s<<5;return s;
}
double random01(std::uint32_t& s) { return (randomWord(s)>>8)*(1.0/16777216.0); }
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
                std::uint32_t seed, double edgeRoughness)
{
    if (!(radiusX>0) || !(radiusY>0)) return;
    const double cx=(x-tileU*tileWorld)/tileWorld*resolution;
    const double cy=(y-tileV*tileWorld)/tileWorld*resolution;
    const double rx=radiusX/tileWorld*resolution,ry=radiusY/tileWorld*resolution;
    const double extent=std::max(rx,ry)*1.5+1;
    const int left=std::max(0,int(std::floor(cx-extent)));
    const int right=std::min(resolution,int(std::ceil(cx+extent+1)));
    const int top=std::max(0,int(std::floor(cy-extent)));
    const int bottom=std::min(resolution,int(std::ceil(cy+extent+1)));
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
    if(mark.surface==Surface::Other) return;
    const Vec3 origin=mark.attached?mark.restPoint:mark.point;
    const UV hit=coords(origin,mark.normal,mark.surface);
    const double radius=std::max(mark.width,mark.height)*.68;
    if(!std::isfinite(hit.u)||!std::isfinite(hit.v)||!std::isfinite(radius)||
       !(radius>0)||radius>10000)return;
    const auto index=[](double n)->std::int64_t{
        if(!std::isfinite(n)||std::abs(n)>double(std::numeric_limits<std::int32_t>::max()))
            return std::numeric_limits<std::int64_t>::min();
        return std::int64_t(std::floor(n));
    };
    // The full brush and satellite reach extends out to 2.2 radii.
    const auto u0=index((hit.u-2.2*radius)/tileWorld),u1=index((hit.u+2.2*radius)/tileWorld);
    const auto v0=index((hit.v-2.2*radius)/tileWorld),v1=index((hit.v+2.2*radius)/tileWorld);
    if(u0==std::numeric_limits<std::int64_t>::min() ||
       v0==std::numeric_limits<std::int64_t>::min() ||u1-u0>16||v1-v0>16)return;

    // One deterministic pattern per impact across ALL touched tiles. This
    // avoids visible seams and reproduces Outpost 33's shared seed behavior.
    struct Stroke {double u,v,rx,ry,angle; unsigned strength; std::uint8_t shade;std::uint32_t seed;};
    const auto& profile=limits_.paint;
    const unsigned lobeCount=std::min(profile.lobeCount,64u);
    const unsigned dropletCount=std::min(profile.satelliteCount,64u);
    std::vector<Stroke> strokes(1u+lobeCount+dropletCount);
    std::uint32_t rng=mark.variation;
    const double a=mark.rotation;
    const double sx=std::clamp(mark.width/std::max(mark.width,mark.height),.32,1.0);
    const double sy=std::clamp(mark.height/std::max(mark.width,mark.height),.32,1.0);
    const double c=std::cos(a),s=std::sin(a);
    const auto place=[&](unsigned slot,double x,double y,double rx,double ry,unsigned strength) {
        const double shade=double(randomWord(rng)%8);
        strokes[slot]={hit.u+x*c-y*s,hit.v+x*s+y*c,rx*sx,ry*sy,a+pi*(random01(rng)-.5)*.24,
            strength,std::uint8_t(shade),randomWord(rng)};
    };
    // Outpost 33's one center, eight displaced lobes and twelve satellites.
    // Smaller center / stronger asymmetry prevents a dominant oval silhouette.
    const double core=std::clamp(profile.centerRadius,.05,1.0);
    place(0,0,0,radius*core,radius*core*.78,235);
    for(unsigned i=1;i<=lobeCount;++i){
        const double theta=2*pi*random01(rng);
        const double distance=radius*(std::max(0.0,profile.lobeDistanceMin)+
            std::max(0.0,profile.lobeDistanceMax-profile.lobeDistanceMin)*random01(rng));
        const double lr=radius*(std::max(.01,profile.lobeRadiusMin)+
            std::max(0.0,profile.lobeRadiusMax-profile.lobeRadiusMin)*random01(rng));
        place(i,std::cos(theta)*distance,std::sin(theta)*distance,lr,
              lr*(.45+.70*random01(rng)),150+unsigned(random01(rng)*105));
    }
    for(unsigned i=1+lobeCount;i<strokes.size();++i){
        const double theta=2*pi*random01(rng);
        const double distance=radius*(std::max(0.0,profile.dropletDistanceMin)+
            std::max(0.0,profile.dropletDistanceMax-profile.dropletDistanceMin)*random01(rng));
        const double sr=radius*(std::max(.01,profile.dropletRadiusMin)+
            std::max(0.0,profile.dropletRadiusMax-profile.dropletRadiusMin)*random01(rng));
        place(i,std::cos(theta)*distance,std::sin(theta)*distance,sr,
              sr*(.60+.70*random01(rng)),165+unsigned(random01(rng)*90));
    }
    for(std::int64_t v=v0;v<=v1;++v)for(std::int64_t u=u0;u<=u1;++u){
        // Skip empty tiles: only allocate if some stroke intersects this tile.
        bool intersects=false;
        for(const auto& stroke:strokes) {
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
        if(found!=stainIndex_.end())slot=found->second;
        else {
            const auto maxTiles=limits_.maxPaintTiles ? limits_.maxPaintTiles : limits_.maxDecals;
            if(stainIndex_.size()>=maxTiles)continue;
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
            stainIndex_.emplace(key,slot);
        }
        auto& layer=*decals_[slot].stain;
        for(const auto& stroke:strokes)
            paintBrush(layer,u,v,stroke.u,stroke.v,stroke.rx,stroke.ry,stroke.angle,
                       mark.material,stroke.strength,stroke.shade,stroke.seed,
                       std::clamp(profile.edgeRoughness,0.0,.95));
        ++layer.revision;
    }
}
} // namespace vortex::effects
