#pragma once
#include "vortex/gpu/scene_renderer.h"
#include <unordered_map>

namespace vortex::gpu {
// Bind a standard CPU SceneStyle to the resident device renderer. Declare
// the flat wall colors at construction and the wall bank or extra texture
// at draw time. The same wall resolver receives each actual hit on both
// backends. A bank publishes its own generation/revisions. Plane and extra
// texture data stay immutable at a given address until invalidate().
// Use on the device thread. After failure the next draw can retry.
class SceneMaterials {
public:
    SceneMaterials(SDL_GPUDevice* device,std::initializer_list<Rgb> colors,bool fillMissingPlanes=false)
        : device_(device),colors_(colors),fillMissingPlanes_(fillMissingPlanes) {}
    void invalidate() { dirty_=true; }
    bool render(SceneRenderer& renderer,const first_person::View& view,const first_person::SceneStyle& style,
                const TextureBank* bank,const Texture* extra,FisheyeEffect::Settings post) {
        const auto generation=bank ? bank->generation.value() : 0;
        const bool changed=dirty_ || bank!=bank_ || generation!=generation_ || extra!=extra_ ||
            style.planes!=planes_ || (fillMissingPlanes_ &&
            (style.floorColor!=floorColor_ || style.ceilingColor!=ceilingColor_));
        if (changed) {
            if (!replace(style,bank,extra)) return false;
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
        return renderer.render(view,style,*atlas_,resolve,&context,floor_,ceiling_,post);
    }
private:
    bool replace(const first_person::SceneStyle& style,const TextureBank* bank,const Texture* extra) {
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
        if (extra && !textures.count(extra)) {
            textures.emplace(extra,sources.size());
            sources.push_back({extra,{}});
        }
        for (auto color:colors_) {
            flats.emplace(packOpaqueRgb(color.r,color.g,color.b),sources.size());
            sources.push_back({nullptr,color});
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
        if (flats.emplace(packOpaqueRgb(0,0,0),sources.size()).second) sources.push_back({nullptr,{}});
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
    std::uint64_t generation_{},revision_{};
    std::uint32_t floorColor_{},ceilingColor_{};
    PlaneTile floor_{},ceiling_{};
};
}
