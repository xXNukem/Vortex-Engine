#include <vortex/render/first_person/perspective.h>
#include <vortex/render/first_person/render_workers.h>
#include "vortex/render/lighting.h"
#include "../worker_pool.h"
#include <stdexcept>
#include <limits>

namespace vortex::perspective {
Camera::Camera(Vector position,double yaw,double pitch,double w,double h,double f)
    : eye(position),forward{std::cos(yaw)*std::cos(pitch),std::sin(yaw)*std::cos(pitch),std::sin(pitch)},
      right{std::sin(yaw),-std::cos(yaw),0},up(cross(right,forward)),width(w),height(h),focal(f) {}
Vector Camera::project(Vector p) const {
    const auto r=p-eye;
    const auto d=dot(r,forward);
    const auto k=focal/std::max(d,nearDepth);
    return {width*.5+dot(r,right)*k,height*.5-dot(r,up)*k,d};
}
spatial::Ray Camera::ray(Point p) const {
    return {eye,forward+right*((p.x-width*.5)/focal)+up*((height*.5-p.y)/focal)};
}
Tile Catalog::append(const Texture& t,const std::vector<std::uint8_t>& mask) {
    return appendSelection(t,mask,nullptr);
}
Tile Catalog::appendSelection(const Texture& t, const std::vector<std::uint8_t>& mask,
                              const std::vector<std::uint8_t>* selected) {
    if (selected && !selected->empty() && selected->size()!=t.pixels.size())
        throw std::invalid_argument("Invalid RGB selection");
    if (t.width<=0 || t.height<=0 || std::size_t(t.width)*t.height!=t.pixels.size() ||
        (!mask.empty() && mask.size()!=t.pixels.size()) || t.pixels.size()>UINT32_MAX-rgba.size())
        throw std::invalid_argument("Invalid perspective texture");
    const Tile tile{std::uint32_t(rgba.size()),std::uint32_t(t.width),std::uint32_t(t.height)};
    for (std::size_t i=0;i<t.pixels.size();++i) {
        const auto c=!selected || (!selected->empty() && (*selected)[i]) ? t.pixels[i] : Rgb{};
        rgba.push_back(!mask.empty() && !mask[i] ? 0 : packOpaqueRgb(c.r,c.g,c.b));
    }
    return tile;
}
std::uint32_t Catalog::sample(Tile t,double u,double v) const {
    if (!t.width) return t.start;
    const auto texel=[this](double x,std::uint32_t n){
        const auto local=(x-std::floor(x))*n;
        if (!fixedTexel12) return std::min(n-1,std::uint32_t(local));
        const double fixed=std::floor(local*4096.+.5)/4096.;
        return fixed>=n ? 0u : std::uint32_t(fixed);
    };
    return rgba[t.start+texel(v,t.height)*t.width+texel(u,t.width)];
}
void ParallelLayers::assign(Batch& batch,std::size_t first,Vector normal) {
    scratch_.clear();
    double magnitude=1;
    for (auto i=first;i<batch.size();++i) {
        const auto p=batch[i].corners.front().position;
        magnitude=std::max({magnitude,std::abs(p.x),std::abs(p.y),std::abs(p.z)});
        scratch_.push_back({dot(p,normal),i});
    }
    const double tolerance=16*std::numeric_limits<double>::epsilon()*magnitude;
    std::sort(scratch_.begin(),scratch_.end(),[](Entry a,Entry b){return a.plane<b.plane;});
    for (std::size_t i=0;i<scratch_.size();) {
        auto end=i+1;
        while (end<scratch_.size() && scratch_[end].plane-scratch_[i].plane<=tolerance) ++end;
        if (end>i+1) std::sort(scratch_.begin()+i,scratch_.begin()+end,
                               [](Entry a,Entry b){return a.index<b.index;});
        for (auto j=i;j<end;++j)
            batch[scratch_[j].index].layer=std::uint16_t(std::min<std::size_t>(j-i,255));
        i=end;
    }
}
void trace(const Batch& batch,const Catalog& catalog,spatial::Ray ray,std::vector<Hit>& hits) {
    for (std::size_t i=0;i<batch.size();++i) {
        const auto& q=batch[i];
        const auto& a=q.corners[0];
        for (int j=1;j<=2;++j) {
            const auto& b=q.corners[j];
            const auto& c=q.corners[j+1];
            const auto h=intersect(ray,a.position,b.position,c.position);
            if (!h || h->t<Camera::nearDepth) continue;
            const auto u=a.u+(b.u-a.u)*h->u+(c.u-a.u)*h->v;
            const auto v=a.v+(b.v-a.v)*h->u+(c.v-a.v)*h->v;
            const auto rgba=catalog.sample(q.tile,u,v);
            if (rgba&255) hits.push_back({h->t,ray.point(h->t),i,h->t/q.depthScale(),rgba});
            break;
        }
    }
}
namespace {
std::uint32_t tintColor(std::uint32_t rgba,std::uint32_t tag,Tint tint) {
    if (!tag || (tag!=tint.hover && tag!=tint.selected)) return rgba;
    const auto color=tag==tint.selected ? 0x40ff8cffu : 0xffc64affu;
    return (((rgba>>2)&0x3f3f3f3fu)*3+((color>>2)&0x3f3f3f3fu))|255u;
}
void raster(Frame& frame,const Camera& camera,const Catalog& catalog,Tile tile,std::uint32_t tag,Tint tint,
            const Vertex& a,const Vertex& b,const Vertex& c,float depthScale,std::size_t index,int first,int last) {
    const auto p=a.position,q=b.position,r=c.position;
    if (std::min({p.y,q.y,r.y})>=last || std::max({p.y,q.y,r.y})<first) return;
    const double area=(q.x-p.x)*(r.y-p.y)-(q.y-p.y)*(r.x-p.x);
    if (!(area<0)) return;
    const int left=int(std::clamp(std::min({p.x,q.x,r.x}),0.,camera.width));
    const int right=int(std::clamp(std::max({p.x,q.x,r.x})+1,0.,camera.width));
    const int top=int(std::clamp(std::min({p.y,q.y,r.y}),0.,camera.height));
    const int bottom=int(std::clamp(std::max({p.y,q.y,r.y})+1,0.,camera.height));
    // A clipped edge near the eye can span the whole screen while its
    // triangle covers only a thin wedge. Intersect the three clockwise
    // half-spaces per row before the unchanged barycentric coverage test.
    // Keep an extra pixel and include the coverage epsilon and roundoff in
    // each determinant. Small boxes are cheaper to visit directly.
    const double extent=std::max({camera.width,camera.height,std::abs(p.x),std::abs(p.y),
                                  std::abs(q.x),std::abs(q.y),std::abs(r.x),std::abs(r.y)});
    const double slack=-area*1.00001e-10+64*std::numeric_limits<double>::epsilon()*extent*extent;
    for (int y=std::max(top,first);y<std::min(last,bottom);++y) {
        int begin=left,end=right;
        if (right-left>=64 && std::isfinite(slack)) {
            const auto trim=[&](Vector from,Vector to) {
                const double dy=to.y-from.y;
                if (dy==0.) return;
                const double limit=from.x+((to.x-from.x)*(y+.5-from.y)-slack)/dy;
                if (dy>0 && limit>begin+1) begin=int(std::min(camera.width,limit-1));
                if (dy<0 && limit<end-2) end=int(std::max(0.,limit+2));
            };
            trim(p,q);
            trim(q,r);
            trim(r,p);
        }
        auto i=std::size_t(y)*int(camera.width)+begin;
        for (int x=begin;x<end;++x,++i) {
            const double s=((x+.5-p.x)*(r.y-p.y)-(y+.5-p.y)*(r.x-p.x))/area;
            const double t=((y+.5-p.y)*(q.x-p.x)-(x+.5-p.x)*(q.y-p.y))/area;
            if (s< -1e-10 || t< -1e-10 || s+t>1.0000000001) continue;
            const auto l=(1-s-t)*p.z,m=s*q.z,n=t*r.z;
            const auto d=l+m+n;
            const auto test=d*depthScale;
            if (test<=frame.depth[i]) continue;
            auto rgba=catalog.sample(tile,(l*a.u+m*b.u+n*c.u)/d,(l*a.v+m*b.v+n*c.v)/d);
            const unsigned alpha=rgba&255;
            if (!alpha) continue;
            if (tint.lighting) rgba=tint.lighting->shade(index,(l*a.s+m*b.s+n*c.s)/d,
                                                        (l*a.t+m*b.t+n*c.t)/d,rgba);
            frame.depth[i]=test;
            rgba=tintColor(rgba,tag,tint);
            if (alpha!=255 && tile.width && tile.start>=catalog.overlayStart) {
                const auto channel=[&](unsigned shift) {
                    return (((rgba>>shift)&255)*alpha+((frame.rgba[i]>>shift)&255)*(255-alpha)+127)/255;
                };
                rgba=packOpaqueRgb(channel(24),channel(16),channel(8));
            }
            frame.rgba[i]=rgba;
        }
    }
}
}
bool Frame::render(const Camera& camera,const Catalog& atlas,const Batch& fixed,const Batch& moving,Tint tint,first_person::RenderWorkers* workers) {
    const auto valid=[](double n){return n>=1 && n<=16384 && n==std::floor(n);};
    if (!valid(camera.width) || !valid(camera.height) || !(camera.focal>0)) return false;
    const auto count=std::size_t(camera.width*camera.height);
    rgba.resize(count);
    depth.resize(count);
    triangles_.clear();
    std::size_t index=0;
    if (tint.lighting && tint.lighting->words.size()<(fixed.size()+moving.size())*2) return false;
    for (auto batch:{&fixed,&moving}) for (const auto& face:*batch) {
        const auto faceIndex=index++;
        constexpr auto nearZ=Camera::nearDepth;
        // A trapezoid's light coordinates are piecewise affine. Preserve
        // the hardware diagonal across clipping at the eye plane.
        const auto emit=[&](int first,int last) {
            Vertex clipped[6];
            int n=0;
            const auto vertex=[&](int i) {
                auto p=face.corners[i];
                p.s=i==1 || i==2;
                p.t=i>=2;
                return p;
            };
            auto prev=vertex(last);
            auto z=dot(prev.position-camera.eye,camera.forward);
            for (int i=first-1;i<=last;++i) {
                const auto cur=vertex(i<first?0:i);
                const auto d=dot(cur.position-camera.eye,camera.forward);
                if ((z<nearZ)!=(d<nearZ)) {
                    const auto k=(nearZ-z)/(d-z);
                    clipped[n++]={prev.position+(cur.position-prev.position)*k,
                                  prev.u+(cur.u-prev.u)*k,prev.v+(cur.v-prev.v)*k,
                                  prev.s+(cur.s-prev.s)*k,prev.t+(cur.t-prev.t)*k};
                }
                if (d>=nearZ) clipped[n++]=cur;
                prev=cur;
                z=d;
            }
            for (int j=0;j<n;++j) {
                auto& p=clipped[j].position;
                p=camera.project(p);
                p.z=1/std::max(p.z,nearZ);
            }
            for (int j=2;j<n;++j) {
                const auto a=clipped[0].position,b=clipped[j-1].position,c=clipped[j].position;
                if (std::max({a.x,b.x,c.x})<0 || std::min({a.x,b.x,c.x})>=camera.width ||
                    std::max({a.y,b.y,c.y})<0 || std::min({a.y,b.y,c.y})>=camera.height ||
                    (b.x-a.x)*(c.y-a.y)>=(b.y-a.y)*(c.x-a.x)) continue;
                triangles_.push_back({clipped[0],clipped[j-1],clipped[j],face.tile,face.tag,face.depthScale(),faceIndex});
            }
        };
        if (tint.lighting && std::any_of(face.corners.begin(),face.corners.end(),[&](const Vertex& v) {
                return dot(v.position-camera.eye,camera.forward)<nearZ;
            })) {
            emit(1,2);
            emit(2,3);
        } else emit(1,3);
    }
    detail::forRanges(workers?workers->pool_.get():nullptr,std::size_t(camera.height),48,
        [&](std::size_t first,std::size_t last) {
            const auto w=std::size_t(camera.width);
            std::fill(rgba.begin()+w*first,rgba.begin()+w*last,0x1b2533ffu);
            std::fill(depth.begin()+w*first,depth.begin()+w*last,0.);
            for (const auto& t:triangles_)
                raster(*this,camera,atlas,t.tile,t.tag,tint,t.a,t.b,t.c,t.depthScale,t.index,int(first),int(last));
        });
    return true;
}
}
