#pragma once

#include "vortex/core/graphics/texture_bank.h"
#include "vortex/render/first_person/scene_renderer.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace vortex::first_person {
// A material ID normally selects a bank slot directly. Optional policies
// translate native IDs, set the active width from the left edge in texels,
// or choose the flat color to use when a texture is unavailable.
struct WallPolicy {
    std::optional<std::size_t> (*slot)(std::uint16_t,std::size_t){};
    int (*columns)(std::uint16_t,int){};
    Rgb (*color)(std::uint16_t){};
};

// Immutable during rendering. Borrow the catalog and its textures through
// every draw using a bound style. An explicit override replaces all slots.
// Missing slots, invalid images, widths or normalized coordinates fall back
// to flat color. Pass the same catalog to gpu::SceneMaterials::renderCatalog.
// The resident bank tracks TextureBank edits and lifetime. See scene_resources
// and scene_residency for CPU and GPU examples.
struct WallCatalog {
    const TextureBank* bank{};
    const Texture* overrideTexture{};
    WallPolicy policy{};
    Rgb fallback{};

    WallSample sample(const RayHit& hit) const {
        const auto color=policy.color ? policy.color(hit.type) : fallback;
        const auto* texture=overrideTexture;
        if (!texture && bank) {
            const auto count=bank->textures.size();
            const auto slot=policy.slot ? policy.slot(hit.type,count) : std::optional<std::size_t>{hit.type};
            if (slot && *slot<count) texture=&bank->textures[*slot];
        }
        if (!texture || !validTexture(*texture) || !(hit.segmentPosition>=0 && hit.segmentPosition<=1) ||
            !(hit.textureSpan>0 && hit.textureSpan<=1)) return {nullptr,0,color};
        const int width=policy.columns ? policy.columns(hit.type,texture->width) : texture->width;
        if (width<1 || width>texture->width) return {nullptr,0,color};
        // A retracted leaf samples the remaining prefix, not a rescaled full
        // image. At the endpoint select the last texel of that half-open span.
        const double extent=width*hit.textureSpan;
        const int x=std::min(int(std::ceil(extent))-1,int(hit.segmentPosition*extent));
        return {texture,x,color};
    }

    void bind(SceneStyle& style) const & {
        style.wallContext=this;
        style.wallMaterial=[](const void* ctx,const RayHit& hit) {
            return static_cast<const WallCatalog*>(ctx)->sample(hit);
        };
    }
    void bind(SceneStyle&) const && = delete;
};
}
