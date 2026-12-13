#pragma once
#include "vortex/render/first_person/camera_pose.h"
#include "vortex/render/first_person/sprites/sprite_types.h"
#include "vortex/core/geometry/point.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace vortex::sprites {
struct BillboardHit {
    double distance,u,v;
    // Scale a valid displayed hit to a mask's half-open column and row.
    // As with intersectBillboard, reflection of the mask itself is optional.
    std::pair<unsigned,unsigned> maskCell(const Image& image,unsigned columns,unsigned rows) const {
        if (!columns || !rows || !(u>=0 && u<image.texture.width && v>=0 && v<image.texture.height))
            throw std::invalid_argument("Invalid billboard mask extent");
        return {std::min(columns-1,unsigned(u*columns/image.texture.width)),
                std::min(rows-1,unsigned(v*rows/image.texture.height))};
    }
};
// Horizontal ray against a camera-facing image at eyeZ. Forward is a unit
// vector. The hit point is origin + direction * distance. Normalize direction
// for distance and range in world units; otherwise both are ray parameters.
// Range is [0,range). u,v are displayed image coordinates in half-open texel
// bounds. Flipping reflects the anchor about the image extent. To address
// source texels, reflect the integer coordinate (size-1-floor(coord)) on each
// flipped axis. The host can instead use the displayed coordinates for masks.
inline std::optional<BillboardHit> intersectBillboard(const Instance& object,const Image& image,
        Point origin,Point direction,Point forward,double eyeZ,double range) {
    const double denominator=direction.x*forward.x+direction.y*forward.y;
    if(denominator<=1e-9 || image.texture.height<=0 || object.height<=0) return {};
    const double distance=((object.x-origin.x)*forward.x+(object.y-origin.y)*forward.y)/denominator;
    if (!(distance >= 0 && distance < range)) return {};
    const double scale=object.height/image.texture.height;
    const double side=(origin.x+direction.x*distance-object.x)*forward.y-
                      (origin.y+direction.y*distance-object.y)*forward.x;
    const double anchorX = projection_detail::displayedAnchor(image.texture.width, image.anchorX, object.flipX);
    const double anchorY = projection_detail::displayedAnchor(image.texture.height, image.anchorY, object.flipY);
    const double u = anchorX + side / scale;
    const double v = anchorY + (object.z - eyeZ) / scale;
    if (!(u >= 0 && u < image.texture.width && v >= 0 && v < image.texture.height)) return {};
    return BillboardHit{distance,u,v};
}

struct BillboardContact { std::size_t instance; BillboardHit hit; };

// Nearest accepted intersection, with the same half-open interval and displayed
// coordinates as intersectBillboard. First instance wins a tie. Invalid image
// indices throw std::out_of_range. The mask and scene are borrowed for this
// synchronous query only. See tests/vortex/flight_system.cpp.
template<class Accept>
std::optional<BillboardContact> nearestBillboard(const std::vector<Instance>& objects,const Bank& bank,
        Point origin,Point direction,Point forward,double eyeZ,double range,Accept accept) {
    std::optional<BillboardContact> best;
    for (std::size_t i=0;i<objects.size();++i) {
        const auto& object=objects[i];
        const auto& image=bank.images.at(object.image);
        const auto hit=intersectBillboard(object,image,origin,direction,forward,eyeZ,range);
        if (hit && accept(object,image,*hit)) {
            best=BillboardContact{i,*hit};
            range=hit->distance;
        }
    }
    return best;
}

// Point-anchor visibility is distinct from clipping the full sprite. Width
// and focal length use the same screen units. Bias and the exclusive square
// coordinate limit are in world units. Facing is checked before the bias.
enum class AnchorVisibility { visible, outsideRange, outsideWidth };
struct AnchorProjection { double forward; AnchorVisibility visibility; };
struct BillboardWindow {
    CameraPose camera;
    double width,focal,depthBias=0;
    double limit=std::numeric_limits<double>::infinity();

    AnchorProjection project(Point point) const {
        const double dx=point.x-camera.x,dy=point.y-camera.y;
        const double c=std::cos(camera.angle),s=std::sin(camera.angle);
        const double forward=dx*c+dy*s;
        if (forward<=0 || std::abs(dx)>=limit || std::abs(dy)>=limit)
            return {forward,AnchorVisibility::outsideRange};
        const double screenX=width*.5+(dx*s-dy*c)*focal/(forward+depthBias);
        return {forward,screenX>=0 && screenX<width ? AnchorVisibility::visible
                                                     : AnchorVisibility::outsideWidth};
    }
};

// Offset from a reticle in screen coordinates to lateral and downward world
// offsets at a specified positive depth. Positive focal length is in pixels.
inline Point unprojectOffset(Point pixel,Point reticle,double depth,double focal) {
    if (!(depth>0 && focal>0) || !std::isfinite(depth) || !std::isfinite(focal))
        throw std::invalid_argument("Invalid billboard projection");
    return {(pixel.x-reticle.x)*depth/focal,(pixel.y-reticle.y)*depth/focal};
}
}
