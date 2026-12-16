#pragma once

#include "vortex/core/graphics/texture.h"
#include "vortex/render/first_person/raycast/raycast_geometry.h"
#include "vortex/render/first_person/scene_renderer.h"
#include "vortex/render/first_person/walls/wall_raster.h"
#include "vortex/render/first_person/vertical_spans.h"

#include <algorithm>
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
    if (!layer || (layer->surfaces.empty() && (!layer->bands || layer->bands->empty()))) return true;
    if ((!layer->mask && !layer->surfaces.empty()) || !style.wallMaterial) return false;

    const auto& p = view.projection;
    struct Contact {
        RayHit hit;
        const first_person::VerticalBand* band;
        std::size_t order;
    };
    std::vector<Contact> hits;
    std::vector<first_person::VerticalSpan> runs;
    std::vector<std::uint8_t> covered(p.height);
    for (int x = first; x < past; ++x) {
        const Point ray = first_person::columnRay(p, x);
        hits.clear();
        const auto collect = [&](const PreparedRaySurface& surface, const first_person::VerticalBand* band) {
            const auto contact = intersectPreparedRay(surface, ray);
            if (!contact || !(contact->distance < opaque[x])) return;
            RayHit hit{std::numeric_limits<double>::infinity(), 0};
            bool facing = false;
            considerWallHit(hit, facing, surface, *contact);
            hit.textureSpan = surface.textureSpan;
            hits.push_back({hit,band,hits.size()});
        };
        for (const auto& surface : layer->surfaces) collect(surface,nullptr);
        if (layer->bands) {
            for (const auto& band : *layer->bands) collect(band.surface,&band);
        }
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
            const bool outside = !band && layer->outsideOpening;
            if (outside) {
                if (firstRow == 0 && pastRow == p.height) continue;
                projected = {0, float(p.height), projected.depth, 0, double(p.height)};
            }
            const int begin = outside ? 0 : firstRow;
            const int end = outside ? p.height : pastRow;
            if (begin >= end) continue;
            const auto sample = style.wallMaterial(style.wallContext, hit);
            const auto* texture = sample.texture;
            const bool masked = !band || band->masked;
            const auto* mask = masked && layer->mask ? layer->mask(layer->context,hit.type) : nullptr;
            if (texture && (!validTexture(*texture) || sample.textureX < 0 || sample.textureX >= texture->width))
                return false;
            if (masked && (!texture || !mask || mask->size() != texture->pixels.size())) return false;
            // Keep the RGB wall sampler's double-precision phase even when clipped.
            runs.clear();
            first_person::appendMaskedSpan(runs, {begin, end, 0, 0, 1, 1, 0}, begin, end, [&](int y) {
                if (covered[y] || (outside && y >= firstRow && y < pastRow)) return false;
                if (mask) {
                    const int v = projectedTextureRow(y, projected, texture->height);
                    if (!(*mask)[std::size_t(v) * texture->width + sample.textureX]) return false;
                }
                covered[y] = 1;
                return true;
            });
            if (!runs.empty() && !emit(x, hit, projected, sample, runs)) return false;
        }
    }
    return true;
}
} // namespace vortex::wall_detail
