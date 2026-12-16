#pragma once

#include "vortex/core/graphics/texture.h"
#include "vortex/render/first_person/raycast/raycast_geometry.h"
#include "vortex/render/first_person/scene_renderer.h"
#include "vortex/render/first_person/walls/wall_raster.h"
#include "vortex/render/first_person/vertical_spans.h"

#include "moving_caps.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace vortex::wall_detail {
// Both backends consume the same disjoint runs. The opaque hit limits the ray,
// but a cutout hides only the rows where it actually supplies a texel.
template<class Emit>
bool visitMasked(const first_person::View& view, const first_person::SceneStyle& style,
                 const std::vector<double>& opaque, int first, int past, Emit emit) {
    const auto* layer = style.maskedWalls;
    if (!layer || (!layer->moving && layer->surfaces.empty() && (!layer->bands || layer->bands->empty()))) return true;
    if ((!layer->mask && !layer->surfaces.empty()) || !style.wallMaterial) return false;

    const auto& p = view.projection;
    struct Contact {
        RayHit hit;
        const first_person::VerticalBand* band;
        std::size_t order;
        int capRow = -1;
        double v = 0;
        bool masked = false;
    };
    std::vector<Contact> hits;
    std::vector<first_person::VerticalSpan> runs;
    std::vector<std::uint8_t> covered(p.height);
    // Reject only segments entirely outside the two outer rays of this
    // block. Keep source order for depth ties and leave near contacts to
    // the exact ray test (including its endpoint extension).
    struct Candidate {
        const PreparedRaySurface* surface;
        const first_person::VerticalBand* band;
    };
    std::vector<Candidate> candidates;
    const auto* moving = layer->moving;
    const bool dense = (moving ? moving->faces.size() : 0) + layer->surfaces.size() + (layer->bands ? layer->bands->size() : 0) >= 128 &&
                       p.plane > 0;
    constexpr int block = 32;
    for (int x = first; x < past; ++x) {
        if (dense && (x-first)%block == 0) {
            candidates.clear();
            const auto left = first_person::columnRay(p,x);
            const auto right = first_person::columnRay(p,x+std::min(block,past-x)-1);
            const auto add = [&](const PreparedRaySurface& s, const first_person::VerticalBand* band) {
                const auto a = s.delta;
                const Point b{a.x+s.edge.x,a.y+s.edge.y};
                const auto guard = 4*rayEndpointTolerance*(1+std::abs(p.plane))*
                    (1+std::abs(a.x)+std::abs(a.y)+std::abs(s.edge.x)+std::abs(s.edge.y));
                if (cross(left,a)>guard && cross(left,b)>guard) return;
                if (cross(right,a)<-guard && cross(right,b)<-guard) return;
                candidates.push_back({&s,band});
            };
            if (moving) for (const auto& b : moving->faces) add(b.surface,&b);
            for (const auto& s : layer->surfaces) add(s,nullptr);
            if (layer->bands) for (const auto& b : *layer->bands) add(b.surface,&b);
        }
        const Point ray = first_person::columnRay(p, x);
        hits.clear();
        const auto collect = [&](const PreparedRaySurface& surface, const first_person::VerticalBand* band) {
            const auto contact = intersectPreparedRay(surface, ray);
            if (!contact || !(contact->distance < opaque[x])) return;
            RayHit hit{std::numeric_limits<double>::infinity(), 0};
            bool facing = false;
            considerWallHit(hit, facing, surface, *contact);
            hit.textureSpan = surface.textureSpan;
            if (band && (band->u != 0 || band->du != 1))
                hit.segmentPosition = wrap(band->u+hit.segmentPosition*band->du);
            hits.push_back({hit,band,hits.size()});
        };
        if (dense) {
            for (const auto& candidate : candidates) collect(*candidate.surface,candidate.band);
        } else {
            if (moving) for (const auto& b : moving->faces) collect(b.surface,&b);
            for (const auto& surface : layer->surfaces) collect(surface,nullptr);
            if (layer->bands) for (const auto& band : *layer->bands) collect(band.surface,&band);
        }
        if (moving) capContacts(*moving,p,ray,opaque[x],[&](int row,double depth,
                first_person::FaceMaterial finish,double u,double v) {
            hits.push_back({{depth,finish.material,u},nullptr,hits.size(),row,v,finish.masked});
        });
        if (hits.empty()) continue;
        // Exact ties retain submission order. Opaque walls already won their ties.
        std::sort(hits.begin(), hits.end(), [](const Contact& a, const Contact& b) {
            return a.hit.distance == b.hit.distance ? a.order < b.order : a.hit.distance < b.hit.distance;
        });
        std::fill(covered.begin(), covered.end(), 0);
        for (const auto& contact : hits) {
            const auto& hit = contact.hit;
            const auto* band = contact.band;
            const double bottom = band ? band->bottom : 0;
            const double top = band ? band->top : view.wallHeight;
            auto projected = band
                ? projectWall(p.height, p.focal, p.eyeHeight - bottom, top - bottom, hit.distance)
                : view.project(hit);
            const int firstRow = int(coverageEdge(projected.unclippedTop, p.height));
            const int pastRow = int(coverageEdge(projected.unclippedBottom, p.height));
            const bool cap = contact.capRow >= 0;
            const bool outside = !band && !cap && layer->outsideOpening;
            if (outside) {
                if (firstRow == 0 && pastRow == p.height) continue;
                projected = {0, float(p.height), projected.depth, 0, double(p.height)};
            }
            const int begin = cap ? contact.capRow : outside ? 0 : firstRow;
            const int end = cap ? begin+1 : outside ? p.height : pastRow;
            if (cap) {
                if (covered[begin]) continue;
                projected.unclippedTop = begin+.5-contact.v;
                projected.unclippedBottom = projected.unclippedTop+1;
            }
            if (begin >= end) continue;
            const auto sample = style.wallMaterial(style.wallContext, hit);
            const auto* texture = sample.texture;
            const bool masked = cap ? contact.masked : !band || band->masked;
            const auto* mask = masked && layer->mask ? layer->mask(layer->context,hit.type) : nullptr;
            if (texture && (!validTexture(*texture) || sample.textureX < 0 || sample.textureX >= texture->width))
                return false;
            if (masked && (!texture || !mask || mask->size() != texture->pixels.size())) return false;
            // Keep the RGB wall sampler's double-precision phase even when clipped.
            const auto render = [&](int low,int high) {
                runs.clear();
                first_person::appendMaskedSpan(runs, {low, high, 0, 0, 1, 1, 0}, low, high, [&](int y) {
                    if (covered[y] || (outside && y >= firstRow && y < pastRow)) return false;
                    if (mask) {
                        const int v = projectedTextureRow(y, projected, texture->height);
                        if (!(*mask)[std::size_t(v) * texture->width + sample.textureX]) return false;
                    }
                    covered[y] = 1;
                    return true;
                });
                return runs.empty() || emit(x,hit,projected,sample,runs);
            };
            if (band && (band->v != 0 || band->dv != 1)) {
                if (!(band->dv > 0 && band->dv <= 64 && std::isfinite(band->v))) return false;
                const double pitch = (projected.unclippedBottom-projected.unclippedTop)/band->dv;
                const double start = projected.unclippedTop-wrap(band->v)*pitch;
                int low = begin;
                for (int i = 0; low < end && i <= 65; ++i) {
                    projected.unclippedTop = start+i*pitch;
                    projected.unclippedBottom = start+(i+1)*pitch;
                    const int high = std::min(end,int(coverageEdge(projected.unclippedBottom,p.height)));
                    if (high > low && !render(low,high)) return false;
                    low = std::max(low,high);
                }
            } else if (!render(begin,end)) return false;
        }
    }
    return true;
}
} // namespace vortex::wall_detail
