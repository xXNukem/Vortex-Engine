#pragma once
#include "vortex/render/first_person/sprites/sprite_types.h"
#include "vortex/render/first_person/perspective.h"
namespace vortex::perspective {
// Synchronous row-major sheet extraction. Optional bank takes owned images.
inline void appendSheet(Catalog& atlas, const sprites::Image& image, int n, int columns, int rows,
                        std::vector<Tile>& target, sprites::Bank* bank = nullptr) {
    const auto& tex = image.texture;
    if (n <= 0 || columns <= 0 || rows <= 0 || std::int64_t(columns) * n != tex.width ||
        std::int64_t(rows) * n != tex.height || !sprites::validMaskedImage(image))
        throw std::invalid_argument("Invalid sprite sheet");
    Texture frame{n, n, std::vector<Rgb>(std::size_t(n) * n)};
    std::vector<std::uint8_t> mask(frame.pixels.size());
    for (int row = 0; row < rows; ++row)
        for (int col = 0; col < columns; ++col) {
            for (int y = 0; y < n; ++y) {
                const auto first = std::size_t(row * n + y) * tex.width + col * n;
                std::copy_n(tex.pixels.begin() + first, n, frame.pixels.begin() + std::size_t(n) * y);
                std::copy_n(image.indices.begin() + first, n, mask.begin() + std::size_t(n) * y);
            }
            target.push_back(atlas.append(frame, mask));
            if (bank) bank->images.push_back({frame, 0, 0, mask});
        }
}
inline void quad(Batch& b, Vector a, Vector axis, Vector up, Tile t) {
    b.push_back(
        {{Vertex{a, 0, 1}, Vertex{a + axis, 1, 1}, Vertex{a + axis + up, 1, 0}, Vertex{a + up, 0, 0}}, t, 0});
}
inline void billboard(Batch& batch, const Camera& view, Vector base, double h, Tile tile, bool cull = true) {
    if (!cull || dot(base - view.eye, view.forward) > -h)
        quad(batch, base - view.right * (h * .5), view.right * h, {0, 0, h}, tile);
}
// Size in world units, optional cap in pixels at reference canvas height.
inline void particle(Batch& batch, const Camera& view, Vector centre, double size, Tile tile, double pixels,
                     double reference) {
    if (pixels > 0 && reference > 0) {
        const double depth = dot(centre - view.eye, view.forward);
        if (depth <= 0) return;
        size = std::min(size, pixels * (view.height / reference) * depth / view.focal);
    }
    billboard(batch, view, centre - Vector{0, 0, size / 2}, size, tile, false);
}
struct PixelProfile {
    double nearDepth;
    int maxPixels, elongateAt;
};
// Texture selection receives the projected width and clamped remaining life.
template <class Material>
void pixelParticle(Batch& batch, const Camera& view, Vector centre, double size, double age, double lifetime,
                   PixelProfile profile, Material material) {
    const double depth = dot(centre - view.eye, view.forward);
    if (depth < profile.nearDepth || depth <= 0 || lifetime <= 0 || profile.maxPixels < 1) return;
    const auto scale = depth / view.focal;
    const auto pixels = int(std::clamp(size / scale, 1., double(profile.maxPixels)));
    const double life = std::clamp(1. - age / lifetime, 0., 1.);
    const auto side = view.right * (pixels * scale),
               up = view.up * ((pixels + (pixels >= profile.elongateAt)) * scale);
    quad(batch, centre - (side + up) * .5, side, up, material(pixels, life));
}
}
