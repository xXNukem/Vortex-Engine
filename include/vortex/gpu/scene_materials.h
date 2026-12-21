#pragma once
#include "vortex/gpu/scene_renderer.h"
#include "vortex/render/first_person/walls/wall_catalog.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

namespace vortex::gpu {
// Bind a standard CPU SceneStyle to the resident device renderer. Declare
// the flat wall colors at construction and the wall bank or extra texture
// at draw time. The same wall resolver receives each actual hit on both
// backends. A bank publishes its own generation/revisions. Plane and extra
// texture data stay immutable at a given address until invalidate().
// Use on the device thread. After failure the next draw can retry.
// See catalogPlayback in tests/vortex/scene_residency.cpp.
class SceneMaterials {
public:
    SceneMaterials(SDL_GPUDevice* device,std::initializer_list<Rgb> colors,bool fillMissingPlanes=false)
        : device_(device),colors_(colors),fillMissingPlanes_(fillMissingPlanes) {}
    void invalidate() { dirty_=true; }
    // Changes only after replacing the resident atlas. Editing texels or
    // selecting another resident slot does not change this counter.
    std::uint64_t atlasGeneration() const { return replacements_; }

    // Bind one catalog for this draw. Its flat fallback is automatic. Declare
    // colors emitted by a custom policy at construction. A preview of an
    // existing slot reuses that slot. An invalid override uses the fallback.
    bool renderCatalog(SceneRenderer& renderer,const first_person::View& view,first_person::SceneStyle style,
                       const first_person::WallCatalog& walls,FisheyeEffect::Settings post) {
        return catalog(renderer,view,style,walls,post,nullptr);
    }

    bool renderCatalogWithRegions(SceneRenderer& renderer,const first_person::View& view,
                                  first_person::SceneStyle style,const first_person::WallCatalog& walls,
                                  const planes::RegionLayer& regions,FisheyeEffect::Settings post) {
        return catalog(renderer,view,style,walls,post,&regions);
    }

    // Custom wall resolvers can declare borrowed sources, including spare
    // resident materials. Invalidate before changing or retiring their storage.
    bool renderWithRegions(SceneRenderer& renderer,const first_person::View& view,
                           const first_person::SceneStyle& style,const planes::RegionLayer& regions,
                           FisheyeEffect::Settings post,const std::vector<planes::Surface>& sources={}) {
        return draw(renderer,view,style,nullptr,nullptr,post,{},&regions,sources);
    }

    // Global variant with borrowed images, including a shared floor and ceiling.
    bool renderSurfaces(SceneRenderer& renderer,const first_person::View& view,
                        const first_person::SceneStyle& style,const planes::RegionMaterials& surfaces,
                        FisheyeEffect::Settings post,const std::vector<planes::Surface>& sources={}) {
        if (style.planes) return SDL_SetError("Conflicting global plane sources");
        return draw(renderer,view,style,nullptr,nullptr,post,{},nullptr,sources,&surfaces);
    }

    bool render(SceneRenderer& renderer,const first_person::View& view,const first_person::SceneStyle& style,
                const TextureBank* bank,const Texture* extra,FisheyeEffect::Settings post) {
        return draw(renderer,view,style,bank,extra,post,{});
    }
private:
    bool catalog(SceneRenderer& renderer,const first_person::View& view,first_person::SceneStyle& style,
                 const first_person::WallCatalog& walls,FisheyeEffect::Settings post,
                 const planes::RegionLayer* regions) {
        walls.bind(style);
        auto* extra=walls.overrideTexture;
        if (extra && (!validTexture(*extra) || (walls.bank &&
            std::any_of(walls.bank->textures.begin(),walls.bank->textures.end(),
                        [&](const auto& texture){return &texture==extra;})))) extra=nullptr;
        return draw(renderer,view,style,walls.bank,extra,post,walls.policy.color ? Rgb{} : walls.fallback,regions);
    }

    std::optional<std::size_t> slot(const planes::Surface& s) const {
        if (s.texture) {
            const auto it=textures_.find(s.texture);
            if (it!=textures_.end()) return it->second;
        } else {
            const auto c=s.fallback;
            const auto it=flats_.find(packOpaqueRgb(c.r,c.g,c.b));
            if (it!=flats_.end()) return it->second;
        }
        return {};
    }

    bool draw(SceneRenderer& renderer,const first_person::View& view,const first_person::SceneStyle& style,
              const TextureBank* bank,const Texture* extra,FisheyeEffect::Settings post,Rgb fallback,
              const planes::RegionLayer* regions=nullptr,const std::vector<planes::Surface>& sources={},
              const planes::RegionMaterials* global=nullptr) {
        if (regions && (style.planes || regions->geometry.size()!=regions->materials.size()))
            return SDL_SetError("Invalid regional material table or global planes");
        const auto missing=[&](const planes::Surface& s){return !slot(s);};
        const auto absent=[&](const planes::RegionMaterials& m){return missing(m.floor) || missing(m.ceiling);};
        const auto generation=bank ? bank->generation.value() : 0;
        const bool changed=dirty_ || bank!=bank_ || generation!=generation_ || extra!=extra_ ||
            std::any_of(sources.begin(),sources.end(),missing) || (global && absent(*global)) ||
            (regions && regions->backdrop.texture && missing({regions->backdrop.texture})) ||
            (regions && std::any_of(regions->materials.begin(),regions->materials.end(),absent)) ||
            !flats_.count(packOpaqueRgb(fallback.r,fallback.g,fallback.b)) ||
            style.planes!=planes_ || (fillMissingPlanes_ &&
            (style.floorColor!=floorColor_ || style.ceilingColor!=ceilingColor_));
        if (changed) {
            if (!replace(style,bank,extra,fallback,regions,sources,global)) return false;
            ++replacements_;
            bank_=bank;
            extra_=extra;
            planes_=style.planes;
            generation_=generation;
            floorColor_=style.floorColor;
            ceilingColor_=style.ceilingColor;
            dirty_=false;
        } else if (bank && revision_!=bank->revision && !atlas_->synchronize(*bank,bindings_)) return false;
        revision_=bank ? bank->revision : 0;
        struct Context { const SceneMaterials& self; const first_person::SceneStyle& style; } context{*this,style};
        const auto resolve=[](const void* ctx,const RayHit& hit)->WallTexels {
            const auto& c=*static_cast<const Context*>(ctx);
            const auto sample=c.style.wallMaterial ? c.style.wallMaterial(c.style.wallContext,hit) : first_person::WallSample{};
            if (sample.texture) {
                const auto it=c.self.textures_.find(sample.texture);
                if (it!=c.self.textures_.end()) return c.self.atlas_->wall(it->second,sample.textureX);
            } else {
                const auto it=c.self.flats_.find(packOpaqueRgb(sample.color.r,sample.color.g,sample.color.b));
                if (it!=c.self.flats_.end()) return c.self.atlas_->wall(it->second,0);
            }
            return {-1,0,0};
        };
        if (regions) {
            std::vector<SceneRenderer::RegionSlots> slots;
            slots.reserve(regions->materials.size());
            for (const auto& pair:regions->materials)
                slots.push_back({*slot(pair.floor),*slot(pair.ceiling)});
            PlaneTile background{};
            if (regions->backdrop.texture) background = atlas_->tile(*slot({regions->backdrop.texture}));
            return renderer.renderWithRegions(view,style,*atlas_,resolve,&context,*regions,slots,post,background);
        }
        if (global) return renderer.render(view,style,*atlas_,resolve,&context,
            atlas_->tile(*slot(global->floor)),atlas_->tile(*slot(global->ceiling)),post);
        // A flat fallback represents the unlit background. With ray lighting,
        // use the renderer's native background fill instead of treating these
        // synthetic texels as world-space receivers.
        if (view.radiance && !style.planes)
            return renderer.render(view,style,*atlas_,resolve,&context,{},{},post);
        return renderer.render(view,style,*atlas_,resolve,&context,floor_,ceiling_,post);
    }
    bool replace(const first_person::SceneStyle& style,const TextureBank* bank,const Texture* extra,Rgb fallback,
                 const planes::RegionLayer* regions,const std::vector<planes::Surface>& borrowed,
                 const planes::RegionMaterials* global) {
        std::vector<SurfaceMaterial> sources;
        decltype(textures_) textures;
        decltype(flats_) flats;
        decltype(bindings_) bindings;
        if (bank) for (std::size_t i=0;i<bank->textures.size();++i) {
            const auto& texture=bank->textures[i];
            if (!validTexture(texture)) continue;
            const auto id=sources.size();
            bindings.push_back({i,id});
            textures.emplace(&texture,id);
            sources.push_back({&texture,{},bank->stamp(i)});
        }
        const auto add=[&](const planes::Surface& s) {
            const auto c=s.fallback;
            if (s.texture ? textures.emplace(s.texture,sources.size()).second
                          : flats.emplace(packOpaqueRgb(c.r,c.g,c.b),sources.size()).second)
                sources.push_back({s.texture,c});
        };
        if (extra) add({extra});
        for (auto color:colors_) add({nullptr,color});
        for (const auto& s:borrowed) add(s);
        if (regions && regions->backdrop.texture) add({regions->backdrop.texture});
        if (regions) for (const auto& pair:regions->materials) {
            add(pair.floor);
            add(pair.ceiling);
        }
        if (global) {
            add(global->floor);
            add(global->ceiling);
        }
        auto plane=[&](const Texture* texture,std::uint32_t color)->std::optional<std::size_t> {
            if (texture && !validTexture(*texture)) texture=nullptr;
            if (!texture && !fillMissingPlanes_) return {};
            const auto id=sources.size();
            sources.push_back({texture,{std::uint8_t(color>>24),std::uint8_t(color>>16),std::uint8_t(color>>8)}});
            return id;
        };
        const auto floor=plane(style.planes ? &style.planes->floor : nullptr,style.floorColor);
        const auto ceiling=plane(style.planes ? &style.planes->ceiling : nullptr,style.ceilingColor);
        // SceneStyle's default wall material is opaque black.
        add({});
        add({nullptr,fallback});
        if (!Materials::replace(atlas_,device_,sources)) return false;
        floor_=floor ? atlas_->tile(*floor) : PlaneTile{};
        ceiling_=ceiling ? atlas_->tile(*ceiling) : PlaneTile{};
        textures_.swap(textures);
        flats_.swap(flats);
        bindings_.swap(bindings);
        return true;
    }
    SDL_GPUDevice* device_;
    std::vector<Rgb> colors_;
    bool fillMissingPlanes_,dirty_=true;
    std::unique_ptr<Materials> atlas_;
    std::unordered_map<const Texture*,std::size_t> textures_;
    std::unordered_map<std::uint32_t,std::size_t> flats_;
    std::vector<Materials::BankBinding> bindings_;
    const TextureBank* bank_{};
    const Texture* extra_{};
    const PlaneBank* planes_{};
    std::uint64_t generation_{},revision_{},replacements_{};
    std::uint32_t floorColor_{},ceilingColor_{};
    PlaneTile floor_{},ceiling_{};
};
}
