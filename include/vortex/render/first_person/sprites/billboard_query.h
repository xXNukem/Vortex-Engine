#pragma once
#include "vortex/render/first_person/sprites/sprite_types.h"
#include "vortex/core/geometry/point.h"
#include <optional>
namespace vortex::sprites {
struct BillboardHit { double distance,u,v; };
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
    if(distance<0 || distance>=range) return {};
    const double scale=object.height/image.texture.height;
    const double side=(origin.x+direction.x*distance-object.x)*forward.y-
                      (origin.y+direction.y*distance-object.y)*forward.x;
    const double u=(object.flipX?image.texture.width-image.anchorX:image.anchorX)+side/scale;
    const double v=(object.flipY?image.texture.height-image.anchorY:image.anchorY)+(object.z-eyeZ)/scale;
    if(u<0 || v<0 || u>=image.texture.width || v>=image.texture.height) return {};
    return BillboardHit{distance,u,v};
}
}
