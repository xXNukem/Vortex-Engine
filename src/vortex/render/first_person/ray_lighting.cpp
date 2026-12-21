#include <vortex/render/first_person/ray_lighting.h>

#include <vortex/render/first_person/scene_renderer.h>
#include <vortex/render/first_person/sprites/sprite_types.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <stdexcept>
#include <tuple>

namespace vortex::first_person {
namespace {
using spatial::Vector;
void append(perspective::Batch& batch, Vector a, Vector b, Vector c, Vector d) {
    auto& q = batch.emplace_back();
    q.corners = {{{a}, {b}, {c}, {d}}};
    q.tile.start = 0xffffffffu;
}

void vertical(perspective::Batch& batch, Segment edge, double height, unsigned tag = 0) {
    const auto a = spatial::at(edge.a, 0), b = spatial::at(edge.b, 0);
    const auto c = spatial::at(edge.b, height), d = spatial::at(edge.a, height);
    append(batch, a, b, c, d);
    batch.back().tag = tag;
    append(batch, b, a, d, c);
    batch.back().tag = tag;
}

void walls(perspective::Batch& batch, const std::vector<PreparedRaySurface>& surfaces, double height) {
    for (const auto& s : surfaces) vertical(batch, {s.start, s.finish}, height);
}

bool matches(const perspective::Batch& batch, const std::vector<PreparedRaySurface>& surfaces) {
    if (batch.size() < surfaces.size() * 2) return false;
    for (std::size_t i = 0; i < surfaces.size(); ++i) {
        const auto& q = batch[i * 2].corners;
        const auto& s = surfaces[i];
        if (q[0].position.x != s.start.x || q[0].position.y != s.start.y ||
            q[1].position.x != s.finish.x || q[1].position.y != s.finish.y) return false;
    }
    return true;
}
}

RayLighting::RayLighting(const PreparedRayScene& scene, double height, double tileSize, double spacing)
    : RayLighting(scene, height, tileSize, spacing, {}) {}

RayLighting::RayLighting(const PreparedRayScene& scene, double height, double tileSize, double spacing,
                         const Options& options)
    : height_(height), exposure_(options.ambient.has_value()) {
    if (!(height > 0 && height <= 1e9 && tileSize > 0 && tileSize <= 1e9 &&
          spacing > 0 && std::isfinite(spacing)))
        throw std::invalid_argument("Invalid ray lighting dimensions");
    static std::atomic<std::uint64_t> next{};
    identity_ = ++next;
    settings_.ambient = options.ambient.value_or(lighting::Color{});
    settings_.spacing = spacing;
    settings_.stableLayout = true;
    settings_.fixedRevision = identity_;
    grid_.pitch = tileSize;
    if (scene.walls.empty()) return;
    auto lo = scene.walls.front().start, hi = lo;
    for (const auto& s : scene.walls) {
        for (auto p : {s.start, s.finish}) {
            if (!(std::abs(p.x) <= 1e9 && std::abs(p.y) <= 1e9))
                throw std::invalid_argument("Invalid ray lighting endpoint");
            lo.x = std::min(lo.x, p.x);
            lo.y = std::min(lo.y, p.y);
            hi.x = std::max(hi.x, p.x);
            hi.y = std::max(hi.y, p.y);
        }
    }
    const auto w = std::max(1., std::ceil((hi.x - lo.x) / tileSize));
    const auto h = std::max(1., std::ceil((hi.y - lo.y) / tileSize));
    if (w * h > 262144) throw std::length_error("Too many ray lighting tiles");
    grid_ = {lo, tileSize, unsigned(w), unsigned(h)};
    fixed_.reserve(2 * (std::size_t(w * h) + scene.walls.size() + options.occluders.size()));
    for (unsigned y = 0; y < grid_.height; ++y) {
        for (unsigned x = 0; x < grid_.width; ++x) {
            const Vector a{lo.x + tileSize * x, lo.y + tileSize * y, 0};
            const Vector b{a.x + tileSize, a.y, 0}, c{b.x, a.y + tileSize, 0}, d{a.x, c.y, 0};
            const Vector z{0, 0, height};
            append(fixed_, a, b, c, d);
            fixed_.back().tag = 1;
            append(fixed_, d + z, c + z, b + z, a + z);
            fixed_.back().tag = 1;
        }
    }
    walls(fixed_, scene.walls, height);
    for (const auto& edge : options.occluders) {
        const auto a = edge.a, b = edge.b;
        if (!(std::abs(a.x) <= 1e9 && std::abs(a.y) <= 1e9 &&
              std::abs(b.x) <= 1e9 && std::abs(b.y) <= 1e9) || (a.x == b.x && a.y == b.y))
            throw std::invalid_argument("Invalid ray lighting occluder");
        vertical(fixed_, edge, height, 2);
    }
}

void RayLighting::setAmbient(lighting::Color color) {
    if (!color.valid()) throw std::invalid_argument("Invalid ray lighting ambient");
    if (settings_.ambient == color) return;
    settings_.ambient = color;
    ready_ = false;
}

bool RayLighting::Caster::operator==(const Caster& b) const {
    const auto key=[](const Caster& a) {
        return std::tie(a.x,a.y,a.top,a.width,a.height,a.yaw,a.anchor,a.flipX,a.flipY,
                        a.tile.start,a.tile.width,a.tile.height);
    };
    return key(*this)==key(b);
}

void RayLighting::setCasters(const SpriteLayer* layers, std::size_t count) {
    if (count && !layers) throw std::invalid_argument("Missing caster layers");
    bool replace = banks_.size() != count;
    banks_.resize(count);
    for (std::size_t i=0;i<count;++i) {
        const auto id = layers[i].bank ? layers[i].bank->version.identity : 0;
        replace |= banks_[i] != id;
        banks_[i] = id;
    }
    const auto reset = [&] {
        masks_.clear();
        atlas_.rgba.clear();
        castersChanged_ = true;
    };
    if (replace) reset();
    next_.clear();
    for (std::size_t i=0;i<count;++i) {
        const auto& layer=layers[i];
        if (!layer.bank || !layer.objects) continue;
        const auto& bank=*layer.bank;
        for (const auto& o:*layer.objects) {
            if (o.image >= bank.images.size() || o.wallImpact || o.height <= 0) continue;
            const auto& im=bank.images[o.image];
            if (!sprites::validMaskedImage(im)) continue;
            const auto& t=im.texture;
            const auto& opacity=im.shadowMask.empty()?im.indices:im.shadowMask;
            if (opacity.size()!=im.indices.size()) throw std::invalid_argument("Invalid caster opacity");
            const double width=o.width ? o.width : o.height*t.width/t.height;
            if (!(width > 0) || !std::isfinite(o.x+o.y+o.z+width+o.height+o.shadowYaw))
                throw std::invalid_argument("Invalid sprite caster");
            auto& mask=masks_[{banks_[i],o.image}];
            const auto revision=bank.imageRevision(o.image);
            if (mask.revision!=revision) {
                if (mask.revision && (int(mask.tile.width)!=t.width || int(mask.tile.height)!=t.height)) {
                    // A repacked bank can change every subsequent tile address.
                    reset();
                    return setCasters(layers,count);
                }
                if (!mask.revision) mask.tile=atlas_.append(t,opacity);
                else {
                    for (std::size_t k=0;k<opacity.size();++k) {
                        auto& pixel=atlas_.rgba[mask.tile.start+k];
                        if (bool(pixel&255u)!=bool(opacity[k])) {
                            pixel=opacity[k]?0xffffffffu:0;
                            castersChanged_=true;
                        }
                    }
                }
                mask.revision=revision;
            }
            const double anchor=sprites::projection_detail::displayedAnchor(t.width,im.anchorX,o.flipX);
            const double top=o.z+o.height*sprites::projection_detail::displayedAnchor(t.height,im.anchorY,o.flipY)/t.height;
            next_.push_back({o.x,o.y,top,width,o.height,o.shadowYaw,anchor/t.width,o.flipX,o.flipY,mask.tile});
        }
    }
    if (casters_!=next_) {
        casters_.swap(next_);
        castersChanged_=true;
    }
}

void RayLighting::update(const PreparedRayScene& scene, const std::vector<lighting::Light>& lights,
                         double seconds, RenderWorkers* workers, bool sourcesUnchanged) {
    if (castersChanged_ || moving_.size()!=scene.dynamicSurfaces.size()*2+casters_.size()*4 ||
        !matches(moving_, scene.dynamicSurfaces)) {
        ready_ = false;
        moving_.clear();
        ++revision_;
        walls(moving_, scene.dynamicSurfaces, height_);
        for (const auto& c:casters_) {
            const double u0=c.flipX?1.:0., v0=c.flipY?1.:0.;
            const Vector top{c.x,c.y,c.top}, up{0,0,c.height};
            const double dx=std::cos(c.yaw)*c.width, dy=std::sin(c.yaw)*c.width;
            for (const auto axis:{Vector{dx,dy,0},Vector{-dy,dx,0}}) {
                const auto a=top-axis*c.anchor, b=a+axis;
                perspective::Quad q;
                q.corners={{{a-up,u0,1-v0},{b-up,1-u0,1-v0},{b,1-u0,v0},{a,u0,v0}}};
                q.tile=c.tile;
                q.tag=2;
                moving_.push_back(q);
                std::reverse(q.corners.begin(),q.corners.end());
                moving_.push_back(q);
            }
        }
        castersChanged_=false;
    }
    if (ready_ && sourcesUnchanged) return;
    ready_ = false;
    static const auto surfaces = [] {
        std::vector<lighting::Surface> policies(3);
        policies[2].response.receive = false;
        policies[1].guardXY = true;
        return policies;
    }();
    field_.update(fixed_, moving_, atlas_, surfaces, revision_, lights, seconds, settings_, workers);
    ready_ = true;
}

RayLighting::Wall RayLighting::wall(const PreparedRayScene& scene, const RayHit& hit) const {
    const auto i = hit.surfaceIndex;
    if (i >= scene.walls.size() + scene.dynamicSurfaces.size())
        throw std::out_of_range("Missing ray lighting segment");
    const auto& segment = i < scene.walls.size() ? scene.walls[i] : scene.dynamicSurfaces[i - scene.walls.size()];
    const unsigned face = i < scene.walls.size() ? 2 * (grid_.width * grid_.height + i)
                                                 : unsigned(fixed_.size() + 2 * (i - scene.walls.size()));
    return segment.facesCamera ? Wall{face, hit.segmentPosition} : Wall{face + 1, 1 - hit.segmentPosition};
}

std::uint32_t RayLighting::plane(double x, double y, bool ceiling) const {
    const auto u = (x - grid_.origin.x) / grid_.pitch, v = (y - grid_.origin.y) / grid_.pitch;
    if (!(u >= 0 && v >= 0 && u < grid_.width && v < grid_.height)) return 0;
    const unsigned i = unsigned(u), j = unsigned(v);
    return map().radiance(2 * (j * grid_.width + i) + ceiling, u - i, ceiling ? 1 - (v - j) : v - j);
}

std::uint32_t RayLighting::point(double x, double y, double z) const {
    return field_.sample({x, y, std::clamp(z, 0., height_)}, atlas_).rgb();
}
}
