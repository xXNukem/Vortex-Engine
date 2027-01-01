#include <vortex/render/first_person/decals/perspective_paint.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <utility>

namespace vortex::perspective {
namespace {
constexpr int side = effects::StainLayer::resolution;
constexpr std::size_t area = side * side;
}

void PaintAtlas::reset(Catalog& atlas, std::size_t count, std::vector<decals::Material> materials) {
    if (atlas.rgba.size() > UINT32_MAX || count > (UINT32_MAX - atlas.rgba.size()) / area)
        throw std::length_error("Paint exceeds catalog range");
    first_ = atlas.rgba.size();
    atlas.overlayStart = std::uint32_t(first_);
    slots_.assign(count, {});
    materials_ = std::move(materials);
    atlas.rgba.resize(first_ + count * area);
    atlas.patches.clear();
    ++atlas.patchRevision;
}

void PaintAtlas::append(Catalog& atlas, Batch& batch, const std::vector<effects::Decal>& marks,
                        const Camera& cam, PaintClip clip, const void* context, PaintCrop crop) {
    appendWindows(atlas, batch, marks, cam, {{crop, context}}, clip, context);
}

void PaintAtlas::appendWindows(Catalog& atlas, Batch& batch, const std::vector<effects::Decal>& marks,
                               const Camera& cam, std::initializer_list<Window> windows, PaintClip clip,
                               const void* clipContext) {
    if (marks.size() > slots_.size() || atlas.rgba.size() < first_ + slots_.size() * area)
        throw std::length_error("Paint slots do not match simulation budget");
    bool changed = false;
    for (const auto& window : windows) {
        for (std::size_t i = 0; i < marks.size(); ++i) {
            const auto& d = marks[i];
            if (!d.stain || !d.visible) continue;
            const Vector centre{d.point.x, d.point.y, d.point.z};
            const Vector normal{d.normal.x, d.normal.y, d.normal.z};
            const auto delta = centre - cam.eye;
            const double depth = dot(delta, cam.forward);
            const double radius = std::hypot(d.width, d.height) * .5;
            if (depth < -radius || dot(delta, normal) >= 0 ||
                std::abs(dot(delta, cam.right)) > radius + (depth + radius) * cam.width / (2 * cam.focal) ||
                std::abs(dot(delta, cam.up)) > radius + (depth + radius) * cam.height / (2 * cam.focal))
                continue;
            const auto bounds = window.crop ? window.crop(window.context,d) : PaintWindow{};
            const double x0 = std::max(0.,bounds.u0), x1 = std::min(1.,bounds.u1);
            const double y0 = std::max(0.,bounds.v0), y1 = std::min(1.,bounds.v1);
            if (!(x0 < x1 && y0 < y1)) continue;
            const bool plane = d.surface != effects::Surface::Wall;
            const Vector u = (plane ? Vector{1,0,0} : Vector{-normal.y,normal.x,0}) * d.width;
            const Vector v = (plane ? Vector{0,1,0} : Vector{0,0,1}) * d.height;
            auto& slot = slots_[i];
            const auto start = first_ + i * area;
            if (slot.revision != d.stain->revision || slot.source.lock() != d.stain) {
                if (!changed) {
                    atlas.patches.clear();
                    ++atlas.patchRevision;
                    changed = true;
                }
                if (!atlas.patches.empty() && atlas.patches.back().end == start)
                    atlas.patches.back().end += area;
                else atlas.patches.push_back({start, start + area});
                auto* pixels = atlas.rgba.data() + start;
                std::fill_n(pixels, area, 0u);
                slot.empty = true;
                const auto& layer = *d.stain;
                for (int y = layer.top; y < layer.bottom; ++y) {
                    for (int x = layer.left; x < layer.right; ++x) {
                        const auto& t = layer.texels[y * side + x];
                        if (!t.coverage || t.material >= materials_.size()) continue;
                        const auto& m = materials_[t.material];
                        const unsigned alpha = (unsigned(t.coverage) * m.opacity + 127) / 255;
                        if (!alpha) continue;
                        const double a = (x + .5) / side - .5, b = (y + .5) / side - .5;
                        if (clip && !clip(clipContext, d, centre + u*a + v*b, a*d.width, b*d.height)) continue;
                        const auto ink = m.shade(t.shade);
                        pixels[y * side + x] = (packOpaqueRgb(ink.r, ink.g, ink.b) & 0xffffff00u) | alpha;
                        slot.empty = false;
                    }
                }
                slot.source = d.stain;
                slot.revision = layer.revision;
            }
            if (slot.empty) continue;
            const auto p = centre + normal * .018 - (u + v) * .5;
            const Tile tile{std::uint32_t(start),side,side};
            const auto corner = [&](double x,double y) { return Vertex{p+u*x+v*y,x,y}; };
            Quad quad{{corner(x0,y0),corner(x1,y0),corner(x1,y1),corner(x0,y1)},tile};
            if (normal.z < 0) std::swap(quad.corners[1],quad.corners[3]);
            batch.push_back(quad);
        }
    }
    if (changed && windows.size() > 1)
        std::sort(atlas.patches.begin(), atlas.patches.end(),
                  [](const auto& a, const auto& b) { return a.start < b.start; });
}
} // namespace vortex::perspective
