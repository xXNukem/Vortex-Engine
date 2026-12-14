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
    if (!layer || layer->surfaces.empty()) return true;
    if (!layer->mask || !style.wallMaterial) return false;

    const auto& p = view.projection;
    std::vector<RayHit> hits;
    std::vector<first_person::VerticalSpan> runs;
    std::vector<std::uint8_t> covered(p.height);
    for (int x = first; x < past; ++x) {
        const Point ray = first_person::columnRay(p, x);
        hits.clear();
        for (const auto& surface : layer->surfaces) {
            const auto contact = intersectPreparedRay(surface, ray);
            if (!contact || !(contact->distance < opaque[x])) continue;
            RayHit hit{std::numeric_limits<double>::infinity(), 0};
            bool facing = false;
            considerWallHit(hit, facing, surface, *contact);
            hit.textureSpan = surface.textureSpan;
            hits.push_back(hit);
        }
        if (hits.empty()) continue;
        // Exact ties retain submission order. Opaque walls already won their ties.
        std::stable_sort(hits.begin(), hits.end(), [](const RayHit& a, const RayHit& b) {
            return a.distance < b.distance;
        });
        std::fill(covered.begin(), covered.end(), 0);
        for (const auto& hit : hits) {
            const auto projected = projectWall(p.height, p.focal, p.eyeHeight, view.wallHeight, hit.distance);
            const int begin = int(coverageEdge(projected.unclippedTop, p.height));
            const int end = int(coverageEdge(projected.unclippedBottom, p.height));
            if (begin >= end) continue;
            const auto sample = style.wallMaterial(style.wallContext, hit);
            const auto* texture = sample.texture;
            const auto* mask = layer->mask(layer->context, hit.type);
            if (!texture || !validTexture(*texture) || sample.textureX < 0 || sample.textureX >= texture->width ||
                !mask || mask->size() != texture->pixels.size()) return false;
            const double height = projected.unclippedBottom - projected.unclippedTop;
            // Keep the RGB wall sampler's double-precision phase even when clipped.
            runs.clear();
            first_person::appendMaskedSpan(runs, {begin, end, 0, 0, 1, 1, 0}, begin, end, [&](int y) {
                if (covered[y]) return false;
                const int v = wallTextureRow(y, projected.unclippedTop, height, texture->height);
                if (!(*mask)[std::size_t(v) * texture->width + sample.textureX]) return false;
                covered[y] = 1;
                return true;
            });
            if (!runs.empty() && !emit(x, hit, projected, sample, runs)) return false;
        }
    }
    return true;
}
} // namespace vortex::wall_detail
