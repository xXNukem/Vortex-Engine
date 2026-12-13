#pragma once
#include "vortex/core/geometry/opening_geometry.h"
#include "vortex/core/geometry/segment.h"
#include "vortex/effects/contact.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace vortex::effects {
// Segment parameter is inclusive at both endpoints. For equal times the
// accumulator retains the first submitted contact. Inputs are borrowed by value.
struct SurfaceHit { double time; Vec3 point, normal; };
struct NearestImpact {
    double time=std::numeric_limits<double>::infinity();
    Impact impact{};
    void consider(double t,Impact next) {
        if(t>=0 && t<=1 && t<time) {time=t;impact=next;}
    }
};
inline std::optional<SurfaceHit> horizontalContact(Vec3 from,Vec3 to,double z,double normalZ) {
    const double dz=to.z-from.z;
    if(std::abs(dz)<1e-12) return {};
    const double t=(z-from.z)/dz;
    if(t<0 || t>1) return {};
    return SurfaceHit{t,{from.x+(to.x-from.x)*t,from.y+(to.y-from.y)*t,z},{0,0,normalZ}};
}
// One-sided faces accept the negative side of the directed edge. Two-sided
// normals oppose travel. Heights are inclusive.
inline std::optional<SurfaceHit> verticalContact(Vec3 from,Vec3 to,Point a,Point b,
        double low,double high,bool oneSided,double sideTolerance=1e-8) {
    const Point d{to.x-from.x,to.y-from.y}, edge{b.x-a.x,b.y-a.y};
    const double length=std::hypot(edge.x,edge.y);
    if(length<1e-9 || (oneSided && cross(edge,{from.x-a.x,from.y-a.y})>=-sideTolerance)) return {};
    const auto t=raySegmentDistance(a,b,{from.x,from.y},d,1);
    if(!t) return {};
    const double z=from.z+(to.z-from.z)*(*t);
    if(z<low || z>high) return {};
    Vec3 n{-edge.y/length,edge.x/length,0};
    if(oneSided || n.x*d.x+n.y*d.y>0) {n.x=-n.x;n.y=-n.y;}
    return SurfaceHit{*t,{from.x+d.x*(*t),from.y+d.y*(*t),z},n};
}
// Translate a rest point along an edge. Negate fraction for the inverse.
inline Vec3 translateAlong(Vec3 point,Point a,Point b,double fraction) {
    return {point.x+(b.x-a.x)*fraction,point.y+(b.y-a.y)*fraction,point.z};
}
struct LeafTravel { double coverage,displacement; };
// Query the first impact in floor, ceiling, fixed-wall, moving-leaf order.
// Heights and displacement are world units and fractions of the closed edge,
// respectively. Coverage and attachment IDs come from the same borrowed
// snapshot as rendering. The containment query applies only to plane hits.
template<class Groups,class Contains,class Travel,class Id>
std::optional<Impact> traceOpeningWorld(Vec3 from,Vec3 to,double floor,double ceiling,
        const std::vector<Segment>& walls,const Groups* groups,Contains contains,Travel travel,Id id) {
    NearestImpact best;
    const auto plane=[&](double z,Surface kind,double normal) {
        const auto h=horizontalContact(from,to,z,normal);
        if (h && contains(Point{h->point.x,h->point.y}))
            best.consider(h->time,{h->point,h->normal,0,kind});
    };
    if (from.z>floor && to.z<=floor) plane(floor,Surface::Floor,1);
    if (from.z<ceiling && to.z>=ceiling) plane(ceiling,Surface::Ceiling,-1);
    const double dx=to.x-from.x,dy=to.y-from.y;
    if (dx*dx+dy*dy>1e-16) {
        for (std::size_t i=0;i<walls.size();++i) {
            const auto h=verticalContact(from,to,walls[i].a,walls[i].b,floor,ceiling,false);
            if (h) best.consider(h->time,{h->point,h->normal,static_cast<std::uint32_t>(i),Surface::Wall});
        }
        if (groups) for (std::size_t i=0;i<groups->size();++i) {
            const auto& group=(*groups)[i];
            const auto pose=travel(group);
            if (!pose) continue;
            std::size_t leaf=0;
            visitOpeningLeaves(group,pose->coverage,[&](const auto& closed,Segment edge,double) {
                const auto key=id(i,leaf++);
                if (!key) return;
                const auto h=verticalContact(from,to,edge.a,edge.b,floor,ceiling,true);
                if (h) best.consider(h->time,{h->point,h->normal,*key,Surface::Wall,true,
                    translateAlong(h->point,closed.a,closed.b,-pose->displacement)});
            });
        }
    }
    return best.time<=1 ? std::optional{best.impact} : std::nullopt;
}
// A mark is stored in the closed edge's rest frame. It reappears when the
// moving leaf brings it out from behind the jamb. The face normal is directed.
inline std::optional<SurfacePose> openingMarkPose(Vec3 rest,Segment edge,LeafTravel travel) {
    const double ex=edge.b.x-edge.a.x,ey=edge.b.y-edge.a.y;
    const double squared=ex*ex+ey*ey;
    if (squared<1e-12) return {};
    const auto point=translateAlong(rest,edge.a,edge.b,travel.displacement);
    const double along=((point.x-edge.a.x)*ex+(point.y-edge.a.y)*ey)/squared;
    const bool visible=travel.coverage>0 && along>=travel.displacement-1e-6 && along<=1.+1e-6;
    const double length=std::sqrt(squared);
    return SurfacePose{point,{ey/length,-ex/length,0},visible};
}

// Bind moving faces once for both the contact and attachment queries. Group
// and face order and the key stride must stay stable until a level is cleared.
// The groups are borrowed. Travel is stored by value and returns an optional
// LeafTravel for the current group, read on each query. A null group pointer,
// absent pose or unrepresentable key omits the corresponding moving surface.
// See tests/vortex/flight_system.cpp.
template<class Groups,class Travel>
class OpeningSurfaces {
public:
    OpeningSurfaces(const Groups* groups,std::uint32_t facesPerGroup,Travel travel)
        : groups_(groups),stride_(facesPerGroup),travel_(std::move(travel)) {
        if (!stride_) throw std::invalid_argument("Invalid opening face count");
    }

    template<class Contains>
    std::optional<Impact> trace(Vec3 from,Vec3 to,double floor,double ceiling,
            const std::vector<Segment>& walls,Contains contains) const {
        return traceOpeningWorld(from,to,floor,ceiling,walls,groups_,contains,travel_,
            [&](std::size_t group,std::size_t face)->std::optional<std::uint32_t> {
                constexpr auto max=std::numeric_limits<std::uint32_t>::max();
                if (face>=stride_ || group>(max-face)/stride_) return {};
                return static_cast<std::uint32_t>(group*stride_+face);
            });
    }

    std::optional<SurfacePose> resolve(std::uint32_t key,Vec3 rest) const {
        const auto group=key/stride_,face=key%stride_;
        if (!groups_ || group>=groups_->size()) return {};
        const auto& opening=(*groups_)[group];
        if (face>=opening.faces.size()) return {};
        const auto travel=travel_(opening);
        if (!travel) return {};
        const auto& edge=opening.faces[face];
        return openingMarkPose(rest,{edge.a,edge.b},*travel);
    }
private:
    const Groups* groups_;
    std::uint32_t stride_;
    Travel travel_;
};

// Fixed floor, ceiling, walls and phased moving faces in one world. Contains
// selects the footprint of plane contacts (world XY). Each moving group has
// stateIndex and ordered faces. A null groups pointer omits moving contacts.
// Keep the walls, groups and state vector alive, with stable group/face order.
// Capture any additional policy data by value or borrow for that lifetime.
// The returned callbacks borrow this object. Use synchronously, with updates
// serialized between queries. See tests/vortex/flight_system.cpp.
template<class Groups,class Contains>
class ParticleWorld {
    struct Travel {
        OpeningStateView states;
        template<class Group>
        std::optional<LeafTravel> operator()(const Group& group) const {
            const auto pose=states.sample(group.stateIndex);
            if (!pose) return {};
            return LeafTravel{pose->coverage.visibleFraction,pose->displacement};
        }
    };
public:
    ParticleWorld(const std::vector<Segment>& walls,double floor,double ceiling,Contains contains,
                  const Groups* groups,std::uint32_t facesPerGroup,OpeningStateView states)
        : walls_(walls),floor_(floor),ceiling_(ceiling),contains_(std::move(contains)),
          surfaces_(groups,facesPerGroup,{states}) {
        if (!std::isfinite(floor) || !std::isfinite(ceiling) || !(floor<ceiling))
            throw std::invalid_argument("Invalid particle world heights");
    }
    std::optional<Impact> trace(Vec3 from,Vec3 to) const {
        return surfaces_.trace(from,to,floor_,ceiling_,walls_,std::cref(contains_));
    }
    std::optional<SurfacePose> resolve(std::uint32_t key,Vec3 rest) const {
        return surfaces_.resolve(key,rest);
    }
    CollisionQuery collision() & {
        return {[](void* context,Vec3 a,Vec3 b) {
            return static_cast<ParticleWorld*>(context)->trace(a,b);
        },this};
    }
    SurfaceQuery attachments() const & {
        return {[](const void* context,std::uint32_t key,Vec3 rest) {
            return static_cast<const ParticleWorld*>(context)->resolve(key,rest);
        },this};
    }
    SurfaceQuery attachments() const &&=delete;
private:
    const std::vector<Segment>& walls_;
    double floor_,ceiling_;
    Contains contains_;
    OpeningSurfaces<Groups,Travel> surfaces_;
};
}
